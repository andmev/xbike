// Integration test: start each device as a child process, commission it over IP with a matter.js
// controller (same machine / container), write values and check the CSV log.
// Needs a network with mDNS on loopback-capable interfaces; run it in the node:22-slim container.
import { test } from "node:test";
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { mkdtempSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { Environment, Logger, LogLevel, ServerNode } from "@matter/main";

const here = dirname(fileURLToPath(import.meta.url));
const PROFILES = {
  light: { passcode: 20202021, discriminator: 3841, port: 5611 },
  fan: { passcode: 20202022, discriminator: 3842, port: 5612 },
  thermostat: { passcode: 20202023, discriminator: 3843, port: 5613 },
};
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

async function until(fn, what, timeoutMs = 8000) {
  const end = Date.now() + timeoutMs;
  for (;;) {
    try {
      if (fn()) return;
    } catch {
      // not ready yet
    }
    if (Date.now() > end) assert.fail(`timeout waiting for ${what}`);
    await sleep(100);
  }
}

async function startDevice(type, extraArgs = []) {
  const dir = mkdtempSync(join(tmpdir(), `x1-${type}-`));
  const { port } = PROFILES[type];
  const child = spawn(
    "node",
    [join(here, "device.mjs"), "--type", type, "--port", String(port), ...extraArgs],
    {
      env: { ...process.env, X1_STORAGE_DIR: join(dir, "storage"), X1_LOG_DIR: join(dir, "logs") },
      stdio: ["ignore", "pipe", "pipe"],
    },
  );
  let out = "";
  child.stdout.on("data", (d) => (out += d));
  child.stderr.on("data", (d) => (out += d));
  await until(() => out.includes("State: waiting for commissioning"), "device start-up", 20000);
  return {
    dir,
    output: () => out,
    rows() {
      const logs = join(dir, "logs");
      const file = readdirSync(logs).find((f) => f.startsWith(`${type}-`));
      return readFileSync(join(logs, file), "utf8").trim().split("\n").slice(1).map((l) => l.split(","));
    },
    async stop() {
      child.kill("SIGTERM");
      await new Promise((r) => (child.exitCode !== null ? r() : child.once("exit", r)));
      rmSync(dir, { recursive: true, force: true });
    },
  };
}

async function startController(type) {
  const dir = mkdtempSync(join(tmpdir(), `x1-ctl-${type}-`));
  Logger.level = LogLevel.WARN;
  Environment.default.vars.set("storage.path", dir);
  const ctl = await ServerNode.create({ id: `ctl-${type}`, network: { port: PROFILES[type].port + 100 } });
  await ctl.start();
  const { passcode, discriminator } = PROFILES[type];
  const peer = await ctl.peers.commission({ passcode, discriminator });
  const ep = [...peer.endpoints].find((e) => e.number === 1);
  return {
    ep,
    async stop() {
      await ctl.close();
      rmSync(dir, { recursive: true, force: true });
    },
  };
}

async function withDevice(type, extraArgs, body) {
  const dev = await startDevice(type, extraArgs);
  let ctl;
  try {
    ctl = await startController(type);
    await body(dev, ctl.ep);
  } finally {
    await ctl?.stop();
    await dev.stop();
  }
}

test("light: level 30 and Off are logged, report-on is not", { timeout: 40000 }, async () => {
  await withDevice("light", [], async (dev, ep) => {
    // The light starts Off and LevelControl ignores plain moves while Off, as Home's slider does.
    await ep.commandsOf("levelControl").moveToLevelWithOnOff({
      level: 30,
      transitionTime: 0,
      optionsMask: {},
      optionsOverride: {},
    });
    await until(() => ep.state.levelControl.currentLevel === 30, "controller sees level 30");
    await ep.commandsOf("onOff").off();
    await sleep(1500);
    await until(() => ep.state.onOff.onOff === true, "OnOff reported On again");
    const rows = dev.rows().map((r) => r.slice(1).join(",")).sort();
    assert.deepEqual(rows, [
      "LevelControl,CurrentLevel,30,12",
      "OnOff,OnOff,false,",
      "OnOff,OnOff,true,",
    ]);
    // Exactly one "true": the controller's own On; the device's report-on after the Off is not logged.
    assert.match(dev.output(), /reported On again after 1 s/);
  });
});

test("light: off-policy keep leaves the light Off", { timeout: 40000 }, async () => {
  await withDevice("light", ["--off-policy", "keep"], async (dev, ep) => {
    await ep.commandsOf("onOff").on();
    await ep.commandsOf("onOff").off();
    await sleep(1800);
    assert.equal(ep.state.onOff.onOff, false);
    assert.doesNotMatch(dev.output(), /reported On again/);
  });
});

test("fan: percent 75 and speed 3 are logged, the sync is not", { timeout: 40000 }, async () => {
  await withDevice("fan", [], async (dev, ep) => {
    await ep.set({ fanControl: { percentSetting: 75 } });
    await until(() => ep.state.fanControl.speedSetting === 12, "speed synced to 12");
    await ep.set({ fanControl: { speedSetting: 3 } });
    await until(() => ep.state.fanControl.percentSetting === 19, "percent synced to 19");
    await sleep(300);
    const rows = dev.rows().map((r) => r.slice(1));
    assert.deepEqual(rows, [
      ["FanControl", "PercentSetting", "75", "16"],
      ["FanControl", "SpeedSetting", "3", "3"],
    ]);
  });
});

test("thermostat: setpoint 1200 is logged as level 12", { timeout: 40000 }, async () => {
  await withDevice("thermostat", [], async (dev, ep) => {
    await ep.set({ thermostat: { occupiedHeatingSetpoint: 1200 } });
    await until(() => ep.state.thermostat.localTemperature === 1200, "local temperature mirrors setpoint");
    await sleep(300);
    const rows = dev.rows().map((r) => r.slice(1));
    assert.deepEqual(rows, [["Thermostat", "OccupiedHeatingSetpoint", "1200", "12"]]);
  });
});

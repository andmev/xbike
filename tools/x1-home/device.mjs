// Virtual Matter device for experiment X1: how do Apple Home / Watch / Siri present
// a "resistance level 1-16" carried by a light, a fan or a thermostat?
import { parseArgs } from "node:util";
import { appendFileSync, mkdirSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { Endpoint, Environment, Logger, LogLevel, ServerNode, VendorId } from "@matter/main";
import { DimmableLightDevice } from "@matter/main/devices/dimmable-light";
import { FanDevice } from "@matter/main/devices/fan";
import { ThermostatDevice } from "@matter/main/devices/thermostat";
import { FanControlServer } from "@matter/main/behaviors/fan-control";
import { ThermostatServer } from "@matter/main/behaviors/thermostat";
import { FanControl } from "@matter/main/clusters/fan-control";
import { Thermostat } from "@matter/main/clusters/thermostat";
import {
  levelFromFanPercent,
  levelFromFanSpeed,
  levelFromLightRaw,
  levelFromThermostat,
} from "./mapping.mjs";

Logger.level = LogLevel.INFO;
const here =dirname(fileURLToPath(import.meta.url));

const { values: opts } = parseArgs({
  options: {
    type: { type: "string" },
    port: { type: "string", default: "5540" },
    name: { type: "string", default: "Bike" },
    "off-policy": { type: "string", default: "report-on" },
  },
});

// Distinct passcode/discriminator per type, so the variants can be paired one after another.
const PROFILES = {
  light: { passcode: 20202021, discriminator: 3841 },
  fan: { passcode: 20202022, discriminator: 3842 },
  thermostat: { passcode: 20202023, discriminator: 3843 },
};
const type = opts.type;
if (!PROFILES[type]) {
  console.error("Usage: node device.mjs --type light|fan|thermostat [--port 5540] [--name Bike] [--off-policy keep|report-on]");
  process.exit(2);
}
if (!["keep", "report-on"].includes(opts["off-policy"])) {
  console.error("--off-policy must be keep or report-on");
  process.exit(2);
}
const { passcode, discriminator } = PROFILES[type];

// ---- CSV + stdout logging -------------------------------------------------------------
const logDir = process.env.X1_LOG_DIR || join(here, "logs");
mkdirSync(logDir, { recursive: true });
const stamp = new Date().toISOString().replace(/[:.]/g, "-");
const csvPath = join(logDir, `${type}-${stamp}.csv`);
appendFileSync(csvPath, "iso_time,cluster,attribute,raw_value,decoded_level\n");

function record(cluster, attribute, raw, decoded) {
  const line = [new Date().toISOString(), cluster, attribute, raw, decoded ?? ""].join(",");
  appendFileSync(csvPath, line + "\n");
  console.log(`[change] ${line}`);
}

// ---- Node -----------------------------------------------------------------------------
const environment = Environment.default;
environment.vars.set("storage.path", join(process.env.X1_STORAGE_DIR || join(here, ".storage"), type));

const node = await ServerNode.create({
  id: `x1-${type}`,
  network: { port: Number(opts.port) },
  commissioning: { passcode, discriminator },
  basicInformation: {
    vendorId: VendorId(0xfff1),
    vendorName: "Xbike X1",
    productId: 0x8000,
    productName: `X1 ${type}`,
    productLabel: `X1 ${type}`,
    nodeLabel: opts.name,
    serialNumber: `x1-${type}-0001`,
    uniqueId: `x1-${type}-0001`,
    hardwareVersion: 1,
    softwareVersion: 1,
  },
});

// Changes made by the device itself (not by a controller) must not be logged as controller input.
let selfChange = 0;
const fromController = (context) => selfChange === 0 && !context?.offline;

/** @type {Endpoint} */
let endpoint;

if (type === "light") {
  endpoint = new Endpoint(DimmableLightDevice, { id: "bike" });
  await node.add(endpoint);
  endpoint.events.levelControl.currentLevel$Changed.on((value, _old, context) => {
    if (!fromController(context)) return;
    if (value === null) return;
    record("LevelControl", "CurrentLevel", value, levelFromLightRaw(value).level);
  });
  endpoint.events.onOff.onOff$Changed.on(async (value, _old, context) => {
    if (!fromController(context)) return;
    record("OnOff", "OnOff", value, "");
    if (!value) {
      console.log(`[off] controller turned the light Off; off-policy=${opts["off-policy"]}`);
      if (opts["off-policy"] === "report-on") {
        setTimeout(async () => {
          selfChange++;
          try {
            await endpoint.set({ onOff: { onOff: true } });
            console.log("[off] reported On again after 1 s");
          } finally {
            selfChange--;
          }
        }, 1000);
      }
    }
  });
} else if (type === "fan") {
  const FanServer = FanControlServer.with(FanControl.Feature.MultiSpeed);
  const FanWithSpeed = FanDevice.with(FanServer);
  endpoint = new Endpoint(FanWithSpeed, {
    id: "bike",
    fanControl: {
      fanMode: FanControl.FanMode.Off,
      fanModeSequence: FanControl.FanModeSequence.OffLowMedHigh,
      percentSetting: 0,
      percentCurrent: 0,
      speedMax: 16,
      speedSetting: 0,
      speedCurrent: 0,
    },
  });
  await node.add(endpoint);

  const sync = async (patch) => {
    selfChange++;
    try {
      await endpoint.set({ fanControl: patch });
    } finally {
      selfChange--;
    }
  };
  const ev = endpoint.events.fanControl;
  ev.percentSetting$Changed.on(async (value, _old, context) => {
    if (!fromController(context) || value === null) return;
    record("FanControl", "PercentSetting", value, levelFromFanPercent(value).level);
    const speed = Math.round((value * 16) / 100);
    await sync({ percentCurrent: value, speedSetting: speed, speedCurrent: speed });
  });
  ev.speedSetting$Changed.on(async (value, _old, context) => {
    if (!fromController(context) || value === null) return;
    record("FanControl", "SpeedSetting", value, levelFromFanSpeed(value).level);
    const percent = Math.min(100, Math.ceil((value * 100) / 16));
    await sync({ percentSetting: percent, percentCurrent: percent, speedCurrent: value });
  });
  ev.fanMode$Changed.on((value, _old, context) => {
    if (!fromController(context)) return;
    record("FanControl", "FanMode", value, "");
  });
} else {
  const HeatOnly = ThermostatServer.with(Thermostat.Feature.Heating);
  endpoint = new Endpoint(ThermostatDevice.with(HeatOnly), {
    id: "bike",
    thermostat: {
      localTemperature: 100,
      systemMode: Thermostat.SystemMode.Heat,
      controlSequenceOfOperation: Thermostat.ControlSequenceOfOperation.HeatingOnly,
      absMinHeatSetpointLimit: 100,
      absMaxHeatSetpointLimit: 1600,
      minHeatSetpointLimit: 100,
      maxHeatSetpointLimit: 1600,
      occupiedHeatingSetpoint: 100,
    },
  });
  await node.add(endpoint);
  endpoint.events.thermostat.occupiedHeatingSetpoint$Changed.on(async (value, _old, context) => {
    if (!fromController(context)) return;
    record("Thermostat", "OccupiedHeatingSetpoint", value, levelFromThermostat(value).level);
    selfChange++;
    try {
      await endpoint.set({ thermostat: { localTemperature: value } });
    } finally {
      selfChange--;
    }
  });
  endpoint.events.thermostat.systemMode$Changed.on((value, _old, context) => {
    if (!fromController(context)) return;
    record("Thermostat", "SystemMode", value, "");
  });
}

await node.start();

const { manualPairingCode, qrPairingCode } = node.state.commissioning.pairingCodes;
console.log("=".repeat(60));
console.log(`X1 device type=${type} name=${opts.name} port=${opts.port}`);
console.log(`Manual pairing code: ${manualPairingCode}`);
console.log(`QR payload:          ${qrPairingCode}`);
console.log(`QR URL:              https://project-chip.github.io/connectedhomeip/qrcode.html?data=${encodeURIComponent(qrPairingCode)}`);
console.log(`CSV log:             ${csvPath}`);
console.log(node.state.commissioning.commissioned ? "State: already commissioned" : "State: waiting for commissioning");
console.log("=".repeat(60));

for (const sig of ["SIGINT", "SIGTERM"]) {
  process.on(sig, async () => {
    await node.close();
    process.exit(0);
  });
}

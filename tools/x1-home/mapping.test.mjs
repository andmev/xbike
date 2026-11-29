import { test } from "node:test";
import assert from "node:assert/strict";
import {
  levelFromLightRaw,
  lightRawFromLevel,
  levelFromFanPercent,
  levelFromFanSpeed,
  levelFromThermostat,
} from "./mapping.mjs";

test("light: round trip for levels 1..16", () => {
  for (let n = 1; n <= 16; n++) {
    const r = levelFromLightRaw(lightRawFromLevel(n));
    assert.equal(r.level, n);
    assert.equal(r.inRange, true);
  }
});

test("light: raw examples and clamping", () => {
  assert.equal(lightRawFromLevel(1), 3);
  assert.equal(lightRawFromLevel(16), 41);
  assert.deepEqual(levelFromLightRaw(254), { percent: 100, level: 16, inRange: false });
  assert.deepEqual(levelFromLightRaw(1), { percent: 0, level: 1, inRange: false });
  assert.equal(levelFromLightRaw(128).inRange, false);
  assert.equal(levelFromLightRaw(43).inRange, false); // 17 %
});

test("fan percent and speed", () => {
  assert.deepEqual(levelFromFanPercent(12), { percent: 12, level: 12, inRange: true });
  assert.deepEqual(levelFromFanPercent(50), { percent: 50, level: 16, inRange: false });
  assert.deepEqual(levelFromFanPercent(0), { percent: 0, level: 1, inRange: false });
  assert.deepEqual(levelFromFanSpeed(16), { level: 16, inRange: true });
  assert.deepEqual(levelFromFanSpeed(0), { level: 1, inRange: false });
});

test("thermostat centi-degrees", () => {
  assert.deepEqual(levelFromThermostat(1200), { level: 12, inRange: true });
  assert.deepEqual(levelFromThermostat(100), { level: 1, inRange: true });
  assert.deepEqual(levelFromThermostat(2100), { level: 16, inRange: false });
  assert.deepEqual(levelFromThermostat(0), { level: 1, inRange: false });
});

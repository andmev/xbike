// Pure helpers: map raw Matter values to the bike's resistance level 1..16.
export const MIN_LEVEL = 1;
export const MAX_LEVEL = 16;

const clamp = (n) => Math.min(MAX_LEVEL, Math.max(MIN_LEVEL, n));
const result = (raw) => ({ level: clamp(raw), inRange: raw >= MIN_LEVEL && raw <= MAX_LEVEL });

/** LevelControl CurrentLevel 1..254 -> percent -> level. */
export function levelFromLightRaw(v) {
  const percent = Math.round((v * 100) / 254);
  return { percent, ...result(percent) };
}

/** Level 1..16 -> smallest raw CurrentLevel whose percent maps back to the level. */
export function lightRawFromLevel(n) {
  return Math.ceil(n * 2.54);
}

/** FanControl PercentSetting 0..100 -> level (percent == level for 1..16). */
export function levelFromFanPercent(p) {
  return { percent: p, ...result(p) };
}

/** FanControl SpeedSetting 0..16 -> level. */
export function levelFromFanSpeed(s) {
  return result(s);
}

/** Thermostat setpoint in 0.01 degC (100..1600) -> level (1 degC == 1 level). */
export function levelFromThermostat(centiDegrees) {
  return result(Math.round(centiDegrees / 100));
}

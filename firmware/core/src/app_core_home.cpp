// AppCore, the optional Apple Home track (docs/firmware-architecture.md appendix A). Every entry
// point here does nothing unless home_available(): the product build (matter_enabled = false)
// never emits a Home command.
#include "xbike/app_core.h"
#include "xbike/home_level_map.h"

namespace xbike {

void AppCore::home_boot(CommandQueue& out) {
  if (!home_available()) return;
  out.push(Command::of(StartMatter{}));
  if (trust_.level() != 0) {  // M4: the stored level is what Home shows after a reboot
    report_level(out);
    out.push(Command::of(ReportHomeMode{kHomeModeHeat}));
  }
}

void AppCore::on_setpoint(const HomeSetpointWritten& s, std::uint64_t now, CommandQueue& out) {
  if (!home_available()) return;
  // Our own write-back echoing from Home (5.3, M11): not a rider decision, nothing to answer.
  if (s.source == LevelSource::Device) return;
  const SetpointResult r = level_from_setpoint(s.centi_degrees);
  const TrustChange c = trust_.on_level_set(r.level, LevelSource::Home, now);
  if (r.write_back) out.push(Command::of(ReportHomeSetpoint{r.report_setpoint}));
  if (c.level_changed) {
    out.push(Command::of(ReportHomeLocalTemperature{local_temperature_for_level(r.level)}));
    schedule_level_persist(r.level, now + cfg_.level_persist_delay_ticks);
  }
  log(JournalType::LevelSet, r.level, static_cast<std::uint16_t>(LevelSetOrigin::Home), now, out);
  trust_changed(c, now, out);
}

void AppCore::on_mode(const HomeModeWritten& m, CommandQueue& out) {
  if (!home_available()) return;
  const SystemModeResult r = on_system_mode_write(m.mode);
  if (r.write_back) out.push(Command::of(ReportHomeMode{r.report_mode}));
}

void AppCore::report_level(CommandQueue& out) {
  out.push(Command::of(ReportHomeSetpoint{setpoint_from_level(trust_.level())}));
  out.push(Command::of(ReportHomeLocalTemperature{local_temperature_for_level(trust_.level())}));
}

void AppCore::on_matter(const MatterState& m, std::uint64_t now, CommandQueue& out) {
  log(JournalType::MatterState, static_cast<std::uint8_t>(m.phase), 0, now, out);
  if (!home_available()) return;  // Matter is not ours to follow in ble_only / safe mode
  if (m.phase == MatterPhase::InitFailed) {
    matter_failed_ = true;  // M12: run as ble_only
  } else if (m.phase == MatterPhase::FactoryReset) {
    // 7.3 M7 + 5.3: after a Matter reset the state is NO_LEVEL. The stored level is erased at
    // once (no 10 s wait): the stack reboots right after a factory reset.
    trust_changed(trust_.on_boot(0), now, out);
    schedule_level_persist(0, now);
    service_flash(now, out);
  }
}

}  // namespace xbike

// Null stub of the `store` adapter: every boot is a first boot and nothing is written, until FW2.7
// replaces this file (swap it in firmware/app/CMakeLists.txt).
#include "store.h"

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

class NullStore final : public Store {
 public:
	StoredState load() override { return StoredState{}; }
	void persist_level(const PersistLevel &c) override { LOG_DBG("PersistLevel %u", c.level); }
	void persist_crash_loop(const PersistCrashLoop &c) override
	{
		LOG_DBG("PersistCrashLoop %u", c.count);
	}
	void journal_persist(const JournalPersist &) override { LOG_DBG("JournalPersist"); }
};

} // namespace

Store &store_adapter()
{
	static NullStore adapter;
	return adapter;
}

} // namespace xbike::app

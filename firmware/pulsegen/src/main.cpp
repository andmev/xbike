// Xbike pulse generator: reads the line protocol from USB CDC ACM, plays reed-switch pulses on D1 (P0.03).
// The pin is open-drain: it is only ever pulled LOW or released (high impedance), never driven HIGH.
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/ring_buffer.h>

#include "pg_protocol.h"
#include "pg_schedule.h"

namespace {

// D1 on the XIAO nRF52840 = P0.03 (seeed_xiao_connector.dtsi: D1 -> &gpio0 3).
constexpr gpio_pin_t kOutPin = 3;
// Tick 0 of a scenario is this long after the RUN command is handled, so the first pulse is never late.
constexpr int64_t kLeadTicks = pg::kTicksPerSec / 10;

const struct device* const kGpio = DEVICE_DT_GET(DT_NODELABEL(gpio0));
const struct device* const kUart = DEVICE_DT_GET(DT_NODELABEL(board_cdc_acm_uart));

pg::Schedule g_sched;

// ---- pulse engine: one k_timer, re-armed on the absolute tick of the next edge (no accumulated drift) ----
struct k_timer g_timer;
volatile bool g_running = false;
volatile uint32_t g_emitted = 0;
pg::Edge g_cur;
int64_t g_start_tick = 0;

// Open-drain output: raw 0 = pulled low, raw 1 = released.
inline void line_set(bool low) { gpio_pin_set_raw(kGpio, kOutPin, low ? 0 : 1); }

void arm(const pg::Edge& e) {
  k_timer_start(&g_timer, K_TIMEOUT_ABS_TICKS(g_start_tick + static_cast<int64_t>(e.tick)), K_NO_WAIT);
}

void on_expire(struct k_timer*) {  // interrupt context
  line_set(g_cur.low);
  if (g_cur.first_of_pulse) g_emitted = g_emitted + 1;
  if (g_sched.next(g_cur)) {
    arm(g_cur);
  } else {
    g_running = false;
  }
}

class BoardHost : public pg::Host {
 public:
  bool running() override { return g_running; }
  bool start() override {
    k_timer_stop(&g_timer);
    g_sched.rewind();
    if (!g_sched.next(g_cur)) return false;
    line_set(false);  // make sure it starts released
    g_emitted = 0;
    g_start_tick = k_uptime_ticks() + kLeadTicks;
    g_running = true;
    arm(g_cur);
    return true;
  }
  void stop() override {
    k_timer_stop(&g_timer);
    g_running = false;
    line_set(false);
  }
  std::uint32_t emitted() override { return g_emitted; }
};

BoardHost g_host;
pg::Protocol g_proto(g_sched, g_host);

// ---- USB serial: interrupt-driven, ring buffers; a full RX ring stops reading so USB NAKs the host ----
constexpr size_t kRxSize = 4096;
constexpr size_t kTxSize = 512;
uint8_t g_rx_mem[kRxSize];
uint8_t g_tx_mem[kTxSize];
struct ring_buf g_rx;
struct ring_buf g_tx;
K_SEM_DEFINE(g_rx_sem, 0, 1);

void uart_isr(const struct device* dev, void*) {
  while (uart_irq_update(dev) && uart_irq_is_pending(dev)) {
    if (uart_irq_rx_ready(dev)) {
      uint8_t* p;
      uint32_t room = ring_buf_put_claim(&g_rx, &p, kRxSize);
      if (room == 0) {
        uart_irq_rx_disable(dev);  // consumer re-enables after draining
      } else {
        int n = uart_fifo_read(dev, p, static_cast<int>(room));
        ring_buf_put_finish(&g_rx, n > 0 ? static_cast<uint32_t>(n) : 0U);
        k_sem_give(&g_rx_sem);
      }
    }
    if (uart_irq_tx_ready(dev)) {
      uint8_t* p;
      uint32_t avail = ring_buf_get_claim(&g_tx, &p, kTxSize);
      if (avail == 0) {
        uart_irq_tx_disable(dev);
      } else {
        int n = uart_fifo_fill(dev, p, static_cast<int>(avail));
        ring_buf_get_finish(&g_tx, n > 0 ? static_cast<uint32_t>(n) : 0U);
      }
    }
  }
}

void reply(const char* s, size_t n) {
  ring_buf_put(&g_tx, reinterpret_cast<const uint8_t*>(s), static_cast<uint32_t>(n));  // drops if full
  uart_irq_tx_enable(kUart);
}

}  // namespace

int main(void) {
  if (!device_is_ready(kGpio) || !device_is_ready(kUart)) return 0;
  // Open drain: output low when set to 0, high impedance when set to 1. Initial level = released.
  gpio_pin_configure(kGpio, kOutPin, GPIO_OUTPUT_HIGH | GPIO_OPEN_DRAIN);
  k_timer_init(&g_timer, on_expire, nullptr);
  ring_buf_init(&g_rx, kRxSize, g_rx_mem);
  ring_buf_init(&g_tx, kTxSize, g_tx_mem);
  uart_irq_callback_user_data_set(kUart, uart_isr, nullptr);
  uart_irq_rx_enable(kUart);

  char out[pg::kReplyMax];
  uint8_t chunk[64];
  while (true) {
    k_sem_take(&g_rx_sem, K_MSEC(50));
    uint32_t n;
    while ((n = ring_buf_get(&g_rx, chunk, sizeof chunk)) > 0) {
      uart_irq_rx_enable(kUart);  // room again (no-op when already enabled)
      for (uint32_t i = 0; i < n; ++i) {
        size_t r = g_proto.feed(chunk[i], out, sizeof out);
        if (r) reply(out, r);
      }
    }
    uart_irq_rx_enable(kUart);
  }
  return 0;
}

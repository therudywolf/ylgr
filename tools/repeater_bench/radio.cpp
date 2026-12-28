#include "bench.h"
#include <helpers/radiolib/RadioLibWrappers.h>
#include "YlgrRepeater.h"

namespace {
struct Board : mesh::MainBoard {
  bool tx = false;
  uint16_t getBattMilliVolts() override { return 3800; }
  const char* getManufacturerName() const override { return "test"; }
  void onBeforeTransmit() override { tx = true; }
  void onAfterTransmit() override { tx = false; }
  void reboot() override { CHECK(false); }
  uint8_t getStartupReason() const override { return BD_STARTUP_NORMAL; }
};
struct Radio : RadioLibWrapper {
  bool inPacket = false;
  Radio(PhysicalLayer& h, Board& b) : RadioLibWrapper(h, b) { begin(); }
  void setParams(float, float, uint8_t, uint8_t) override {}
  bool isReceivingPacket() override { return inPacket; }
  float getCurrentRSSI() override { return -100; }
};

#if defined(LORA_RF_KILL) && LORA_RF_KILL
TEST(radio_disabled_never_arms_front_end) {
  Board b;
  PhysicalLayer hw;
  Radio radio(hw, b);
  radio.setCADEnabled(true);
  uint8_t frame[4]{};
  CHECK(!radio.startSendRaw(frame, sizeof(frame)));
  CHECK(!radio.isReceiving());
  CHECK(radio.recvRaw(frame, sizeof(frame)) == 0);
  CHECK(!b.tx && hw.transmissions == 0 && hw.scans == 0 && hw.starts == 0);
}
#else
TEST(radio_last_tx_is_not_an_empty_channel) {
  Board b;
  PhysicalLayer hw;
  Radio radio(hw, b);
  radio.setCADEnabled(true);
  uint8_t frame[4]{};
  CHECK(radio.startSendRaw(frame, sizeof(frame)));
  const bool busy = radio.isReceiving();
  CHECK(hw.scans == 0 && hw.starts == 0);
  CHECK(busy && b.tx);
  hw.irq();
  CHECK(radio.isReceiving());
  CHECK(hw.scans == 0 && hw.starts == 0);
  CHECK(radio.isSendComplete());
  radio.onSendFinished();
  CHECK(!b.tx && hw.finishes == 1);
  CHECK(!radio.isReceiving() && hw.scans == 1 && hw.starts == 1);
}

TEST(radio_fast_completion_irq_is_preserved) {
  Board b;
  PhysicalLayer hw;
  Radio radio(hw, b);
  hw.instant = true;
  uint8_t frame[2]{};
  CHECK(radio.startSendRaw(frame, sizeof(frame)));
  CHECK(radio.isSendComplete());
  radio.onSendFinished();
  CHECK(!b.tx);
}

TEST(radio_unread_rx_irq_is_not_consumed_by_cad) {
  Board b;
  PhysicalLayer hw;
  Radio radio(hw, b);
  uint8_t frame[10]{};
  radio.setCADEnabled(true);
  CHECK(radio.recvRaw(frame, sizeof(frame)) == 0);
  hw.irq();
  CHECK(radio.isReceiving() && hw.scans == 0);
  CHECK(!radio.startSendRaw(frame, sizeof(frame)) && radio.sendWasDeferred());
  CHECK(!b.tx && hw.transmissions == 0);
  CHECK(radio.recvRaw(frame, sizeof(frame)) == 4 && frame[0] == 0x42);
}

TEST(radio_deferred_agc_survives_queue_tx_and_unread_irq) {
  Board b;
  PhysicalLayer hw;
  Radio radio(hw, b);
  radio.setCADEnabled(true);
  ylgr::RadioTasks maintenance;
  maintenance.agcPending = true;
  uint8_t frame[4]{};
  auto poll = [&](bool tx, bool queued) {
    return maintenance.poll(radio, 1000, 0, tx, queued, false);
  };
  CHECK(poll(false, true) == ylgr::RadioTasks::None);
  CHECK(radio.startSendRaw(frame, sizeof(frame)));
  CHECK(poll(true, false) == ylgr::RadioTasks::None);
  CHECK(poll(false, false) == ylgr::RadioTasks::None); // hardware interlock
  hw.irq();
  CHECK(radio.isSendComplete());
  radio.onSendFinished();
  radio.recvRaw(frame, sizeof(frame));
  radio.inPacket = true;
  CHECK(poll(false, false) == ylgr::RadioTasks::None);
  radio.inPacket = false;
  hw.irq();
  CHECK(poll(false, false) == ylgr::RadioTasks::None);
  CHECK(maintenance.agcPending && hw.scans == 0 && hw.sleeps == 0);
  CHECK(radio.recvRaw(frame, sizeof(frame)) == 4);
  CHECK(poll(false, false) == ylgr::RadioTasks::Reset);
  CHECK(!maintenance.agcPending && hw.sleeps == 1 && hw.scans == 0);
  CHECK(poll(false, false) == ylgr::RadioTasks::None);
}

TEST(radio_send_error_restores_receive_and_no_phantom_tx) {
  Board b;
  PhysicalLayer hw;
  Radio radio(hw, b);
  uint8_t frame[8]{};
  hw.txError = -1;
  CHECK(!radio.startSendRaw(frame, sizeof(frame)));
  CHECK(!b.tx);
  CHECK(radio.recvRaw(frame, sizeof(frame)) == 0);
  hw.irq();
  CHECK(!radio.isSendComplete());
  CHECK(radio.recvRaw(frame, sizeof(frame)) == 4);
  CHECK(radio.getPacketsSent() == 0);
}
#endif

TEST(radio_power_status_propagates_driver_errors) {
  Board b;
  PhysicalLayer hw;
  Radio radio(hw, b);
  hw.powerError = -13;
  CHECK(radio.setTxPower(21) == -13);
#if defined(LORA_RF_KILL) && LORA_RF_KILL
  CHECK(hw.power == -9);
#else
  CHECK(hw.power == 21);
#endif
  hw.powerError = 0;
  CHECK(radio.setTxPower(21) == 0);
  CHECK(!b.tx && hw.transmissions == 0);
}

TEST(radio_preamble_longer_than_estimated_packet) {
  Board b;
  PhysicalLayer hw;
  Radio radio(hw, b);
  const auto limits = radio.calcMaxPacketMillis(12, 62.5f, 8, 16);
  CHECK(limits.preambleMillis > 80 && limits.payloadMillis == 4);
}
}

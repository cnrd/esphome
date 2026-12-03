#include <gtest/gtest.h>
#include <chrono>
#include <thread>
#include <vector>

#include "esphome/components/opentherm/hub.h"

namespace esphome::opentherm::testing {

struct Exchange {
  OpenthermData request, response;
  unsigned sends = 0;
  bool answer_status = false;
};

static Exchange exchange;

static OpenthermData frame(MessageType type, MessageId id, uint8_t high) {
  OpenthermData data;
  data.type = type;
  data.id = id;
  data.valueHB = high;
  return data;
}

class AcknowledgmentTest : public ::testing::TestWithParam<bool> {
 protected:
  void SetUp() override {
    exchange = {};
    hub_.set_sync_mode(GetParam());
    hub_.set_t_ret(&return_sensor_);
    hub_.set_t_dhw_set_sensor(&dhw_sensor_);
    return_sensor_.add_on_state_callback([this](float value) { temperatures_.push_back(value); });
    dhw_sensor_.add_on_state_callback([this](float value) { echoes_.push_back(value); });
    hub_.add_initial_message(RETURN_WATER_TEMP, 0);
    hub_.add_initial_message(DHW_SETPOINT, 1);
    hub_.add_on_before_send_callback([this](OpenthermData &data) {
      if (this->translate_ && data.id == RETURN_WATER_TEMP)
        data.id = FEED_TEMP;
    });
    hub_.add_on_before_process_response_callback([this](OpenthermData &data) {
      replies_.push_back(data.type);
      if (this->translate_ && data.id == FEED_TEMP) {
        data.id = RETURN_WATER_TEMP;
        data.type = READ_ACK;
        data.valueHB = 25;
      }
    });
    hub_.setup();
  }

  void transact(const OpenthermData &reply, MessageType sent_type, MessageId sent_id) {
    exchange.response = reply;
    if (exchange.sends != 0)
      wait_for_next_request();
    const unsigned sends = exchange.sends;
    hub_.loop();
    if (!GetParam()) {
      hub_.loop();  // SENT -> listen
      hub_.loop();  // RECEIVED -> dispatch
    }
    EXPECT_EQ(exchange.sends, sends + 1);
    EXPECT_EQ(exchange.request.type, sent_type);
    EXPECT_EQ(exchange.request.id, sent_id);
  }

  void write_dhw() {
    transact(frame(WRITE_ACK, DHW_SETPOINT, 48), WRITE_DATA, DHW_SETPOINT);
    EXPECT_EQ(exchange.request.valueHB, 48);
    EXPECT_EQ(exchange.request.valueLB, 0);
    EXPECT_EQ(echoes_, (std::vector<float>{48}));
  }

  static void wait_for_next_request() {
    // The hub checks the monotonic HAL clock, not the cached main-loop clock.
    std::this_thread::sleep_for(std::chrono::milliseconds(101));
  }

  OpenthermHub hub_;
  sensor::Sensor return_sensor_, dhw_sensor_;
  std::vector<float> temperatures_, echoes_;
  std::vector<uint8_t> replies_;
  bool translate_{false};
};

TEST_P(AcknowledgmentTest, PublishesIdenticalReadingsAndAcceptsWriteEcho) {
  hub_.add_repeating_message(RETURN_WATER_TEMP);
  transact(frame(READ_ACK, RETURN_WATER_TEMP, 22), READ_DATA, RETURN_WATER_TEMP);
  write_dhw();
  // STATUS is also scheduled. Its order relative to the temperature is unspecified.
  exchange.response = frame(READ_ACK, RETURN_WATER_TEMP, 22);
  exchange.answer_status = true;
  for (int i = 0; i < 2; i++) {
    wait_for_next_request();
    hub_.loop();
    if (!GetParam()) {
      hub_.loop();
      hub_.loop();
    }
  }
  EXPECT_EQ(temperatures_, (std::vector<float>{22, 22}));
}

TEST_P(AcknowledgmentTest, RequiresMatchingAcknowledgmentBeforePublishing) {
  // Fresh hub per row: a rejected first reply must not publish zero or block the next write.
  const auto reply = frame(GetParam() ? DATA_INVALID : UNKNOWN_DATAID, RETURN_WATER_TEMP, 0);
  transact(reply, READ_DATA, RETURN_WATER_TEMP);
  EXPECT_TRUE(temperatures_.empty());
  EXPECT_EQ(replies_, (std::vector<uint8_t>{reply.type}));
  write_dhw();
}

TEST_P(AcknowledgmentTest, RejectsWrongIdAndWrongAckType) {
  transact(frame(READ_ACK, DHW_SETPOINT, 20), READ_DATA, RETURN_WATER_TEMP);
  EXPECT_TRUE(echoes_.empty());  // The wrong ID is another configured sensor.
  transact(frame(READ_ACK, DHW_SETPOINT, 48), WRITE_DATA, DHW_SETPOINT);
  EXPECT_TRUE(echoes_.empty());
}

TEST_P(AcknowledgmentTest, MatchesSentIdThenAllowsResponseTranslation) {
  translate_ = true;
  transact(frame(READ_ACK, FEED_TEMP, 20), READ_DATA, FEED_TEMP);
  EXPECT_EQ(temperatures_, (std::vector<float>{25}));
}

TEST_P(AcknowledgmentTest, CallbackCannotPromoteNegativeRawResponse) {
  translate_ = true;
  transact(frame(DATA_INVALID, FEED_TEMP, 0), READ_DATA, FEED_TEMP);
  EXPECT_TRUE(temperatures_.empty());
  EXPECT_EQ(replies_, (std::vector<uint8_t>{DATA_INVALID}));
  write_dhw();
}

INSTANTIATE_TEST_SUITE_P(AsyncAndSync, AcknowledgmentTest, ::testing::Bool());

}  // namespace esphome::opentherm::testing

namespace esphome::opentherm {

OpenTherm::OpenTherm(InternalGPIOPin *, InternalGPIOPin *, int32_t) : mode_(IDLE) {}
bool OpenTherm::initialize() { return true; }
void OpenTherm::send(OpenthermData &data) {
  testing::exchange.request = data;
  testing::exchange.sends++;
  this->mode_ = SENT;
}
void OpenTherm::listen() { this->mode_ = RECEIVED; }
bool OpenTherm::get_message(OpenthermData &data) {
  const auto &exchange = testing::exchange;
  data =
      exchange.answer_status && exchange.request.id == STATUS ? testing::frame(READ_ACK, STATUS, 0) : exchange.response;
  return this->mode_ == RECEIVED;
}
void OpenTherm::stop() { this->mode_ = IDLE; }
bool OpenTherm::get_protocol_error(OpenThermError &) { return false; }
void OpenTherm::report_and_reset_timer_error() {}
void OpenTherm::debug_error(OpenThermError &) const {}
void OpenTherm::debug_data(OpenthermData &) {}
const char *OpenTherm::protocol_error_to_str(ProtocolErrorType) { return ""; }
const char *OpenTherm::message_id_to_str(MessageId) { return ""; }
const char *OpenTherm::operation_mode_to_str(OperationMode) { return ""; }
uint16_t OpenthermData::get_u16() { return (this->valueHB << 8) | this->valueLB; }
int16_t OpenthermData::get_s16() { return static_cast<int16_t>(this->get_u16()); }
float OpenthermData::get_f88() { return this->get_s16() / 256.0f; }
void OpenthermData::set_u16(uint16_t value) {
  this->valueHB = value >> 8;
  this->valueLB = value;
}
void OpenthermData::set_s16(int16_t value) { this->set_u16(value); }
void OpenthermData::set_f88(float value) { this->set_s16(value * 256); }

}  // namespace esphome::opentherm

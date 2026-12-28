#include "bench.h"
#include <helpers/YlgrCommand.h>
#include <string>

using Line = YlgrCommand::SerialLine;

TEST(serial_crlf_and_empty_region_terminator) {
  Line input;
  for (char c : std::string("get tx")) CHECK(input.push(c) == Line::Pending);
  CHECK(input.push('\r') == Line::Complete);
  CHECK(strcmp(input.data, "get tx") == 0);
  CHECK(input.push('\n') == Line::Pending);
  CHECK(input.push('\r') == Line::Complete);
  CHECK(input.data[0] == 0);
}

TEST(serial_limit_and_recovery_after_rejected_lines) {
  Line input;
  const std::string longest(158, 'a');
  for (char c : longest) CHECK(input.push(c) == Line::Pending);
  CHECK(input.push('\r') == Line::Complete);
  CHECK(input.data == longest);
  for (const auto& bad : {std::string(159, 'x'), std::string(1024, 'x'),
                          std::string("set tx 0") + '\0' + "set tx 21"}) {
    for (char c : bad) CHECK(input.push(c) == Line::Pending);
    CHECK(input.push('\r') == Line::Rejected);
    CHECK(input.data[0] == 0);
    for (char c : std::string("\nver")) CHECK(input.push(c) == Line::Pending);
    CHECK(input.push('\r') == Line::Complete);
    CHECK(strcmp(input.data, "ver") == 0);
  }
}

TEST(serial_cli_scratch_capacity_includes_terminator) {
  char scratch[132];
  const std::string longest(131, 'A');
  CHECK(YlgrCommand::copyArgs(scratch, longest.c_str()));
  CHECK(scratch == longest);
  CHECK(!YlgrCommand::copyArgs(scratch, std::string(132, 'B').c_str()));
  CHECK(scratch == longest);
}

TEST(serial_temp_radio_signed_deadline) {
  CHECK(YlgrCommand::tempMinutes("1") == 1);
  CHECK(YlgrCommand::tempMinutes(" +035791 ") == 35791);
  CHECK(2000LL + 35791LL * 60000 <= INT32_MAX);
  CHECK(2000LL + 35792LL * 60000 > INT32_MAX);
  for (const char* arg : {"", "0", "1x", "-1", "35792", "4294967297", "9999999999999999999999"}) {
    CHECK(YlgrCommand::tempMinutes(arg) == 0);
  }
}

TEST(serial_radio_preset_and_decimal_frequency) {
  YlgrCommand::RadioParams p = {};
  char args[132];
  CHECK(YlgrCommand::copyArgs(args, "868.731,62.5,7,7"));
  CHECK(YlgrCommand::parseRadio(args, false, p, true));
  CHECK(p.freq == 868.731f && p.bw == 62.5f && p.sf == 7 && p.cr == 7 && p.minutes == 0);
  CHECK(YlgrCommand::copyArgs(args, " 869.525 , 250 , 11, 5, "));
  CHECK(YlgrCommand::parseRadio(args, false, p, true));
  CHECK(p.freq == 869.525f && p.bw == 250.0f && p.sf == 11 && p.cr == 5);
  CHECK(YlgrCommand::copyArgs(args, "915.8,7.8,12,8,35791"));
  CHECK(YlgrCommand::parseRadio(args, true, p, true));
  CHECK(p.freq == 915.8f && p.bw == 7.8f && p.sf == 12 && p.cr == 8 && p.minutes == 35791);
  CHECK(YlgrCommand::frequency("915.8125", p.freq, true) && p.freq == 915.8125f);
  CHECK(!YlgrCommand::frequency("915.8125MHz", p.freq, true) && p.freq == 915.8125f);
}

TEST(serial_sx1262_frequency_and_bandwidth_limits) {
  YlgrCommand::RadioParams p = {};
  char args[132];
  for (const char* bw : {"7.8", "10.4", "15.6", "20.8", "31.25", "41.7", "62.5", "125", "250", "500",
                         "7.8125", "10.41667", "15.625", "20.8333", "41.6667"}) {
    const std::string command = std::string("868.731,") + bw + ",7,7";
    CHECK(YlgrCommand::copyArgs(args, command.c_str()));
    CHECK(YlgrCommand::parseRadio(args, false, p, true));
    CHECK(p.bw == strtof(bw, nullptr));
  }
  CHECK(YlgrCommand::frequency("150", p.freq, true));
  CHECK(YlgrCommand::frequency("960", p.freq, true));
  CHECK(!YlgrCommand::frequency("960.00001", p.freq, true));
  for (const char* text : {"961,125,7,7", "2400,125,7,7", "915,100,7,7", "915,62.6,7,7"}) {
    CHECK(YlgrCommand::copyArgs(args, text));
    CHECK(!YlgrCommand::parseRadio(args, false, p, true));
    CHECK(YlgrCommand::copyArgs(args, text));
    CHECK(YlgrCommand::parseRadio(args, false, p, false));
  }
  CHECK(YlgrCommand::copyArgs(args, "868.731,63,7,7,1"));
  CHECK(!YlgrCommand::parseRadio(args, true, p, true));
}

TEST(serial_radio_rejects_bad_fields_before_applying) {
  YlgrCommand::RadioParams p = {915.8f, 125.0f, 7, 7, 0};
  char args[132];
  for (const char* text : {"", "915,125,7", "915,,7,7", "915,125,,7", "915,125,7,",
                           "915,125,263,7", "915,125,7,263", "915,125,7.1,7", "915,125,7,7x",
                           "915MHz,125,7,7", "915,125k,7,7", "915,125,7,7,8", "0x393,125,7,7",
                           "nan,125,7,7", "915,inf,7,7", "915,1e50,7,7",
                           "149.9,125,7,7", "2501,125,7,7", "915,501,7,7", "915,125,4,8"}) {
    CHECK(YlgrCommand::copyArgs(args, text));
    CHECK(!YlgrCommand::parseRadio(args, false, p, true));
  }
  for (const char* text : {"915,125,7,7", "915,125,7,7,", "915,125,7,7,35792",
                           "915,125,7,7,1,2", "915,125,7,263,1", "915,125,263,7,1"}) {
    CHECK(YlgrCommand::copyArgs(args, text));
    CHECK(!YlgrCommand::parseRadio(args, true, p, true));
  }
  CHECK(p.freq == 915.8f && p.bw == 125.0f && p.sf == 7 && p.cr == 7 && p.minutes == 0);
}

#include "bench.h"
#include <helpers/YlgrPower.h>
#include <string>

TEST(power_cli_and_stored_byte_agree_on_range) {
  for (int n = -128; n <= 127; ++n) {
    int8_t output = 7;
    const bool valid = n >= -9 && n <= 22;
    CHECK(YlgrPower::parse(std::to_string(n).c_str(), output) == valid);
    CHECK(output == (valid ? n : 7));
    CHECK(YlgrPower::fromPrefs(static_cast<int8_t>(n)) == (n < -9 ? -9 : n > 22 ? 22 : n));
  }
}

TEST(power_cli_preserves_decimal_input) {
  int8_t output = 0;
  CHECK(YlgrPower::parse("  +021 \t", output) && output == 21);
  CHECK(YlgrPower::parse("-009", output) && output == -9);
  CHECK(YlgrPower::parse("-0", output) && output == 0);
  CHECK(YlgrPower::parse("22\r\n", output) && output == 22);
}

TEST(power_invalid_arguments_leave_power_unchanged) {
  int8_t output = 21;
  for (const char* arg : {"", " ", "+", "-", "- 9", "--9", "+-9", "foo",
                          "20dBm", "1.5", "0x0", "2 1", "22\n1", "21,",
                          "4294967296", "-4294967296", "9999999999999999999999"}) {
    CHECK(!YlgrPower::parse(arg, output));
    CHECK(output == 21);
  }
}

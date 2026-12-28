#pragma once
#include <stdexcept>
#include <string>
#include <vector>

namespace bench {
struct Scenario {
  const char* name;
  void (*test)();
};
inline std::vector<Scenario>& cases() {
  static std::vector<Scenario> all;
  return all;
}
struct Register {
  Register(const char* name, void (*test)()) { cases().push_back({name, test}); }
};
}
#define TEST(name) static void name(); static bench::Register register_##name(#name, name); static void name()
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + " " #__VA_ARGS__); } while (false)

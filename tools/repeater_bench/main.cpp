#include "bench.h"
#include <iostream>
#include <set>

int main(int argc, char** argv) {
  const std::string filter = argc > 1 ? argv[1] : "";
  std::set<std::string> seen;
  int failures = 0;
  for (const auto& test : bench::cases()) {
    if (std::string(test.name).find(filter) == std::string::npos) continue;
    if (!seen.insert(test.name).second) {
      std::cerr << "Duplicate scenario " << test.name << '\n';
      return 2;
    }
    try {
      test.test();
      std::cout << "PASS " << test.name << '\n';
    } catch (const std::exception& e) {
      std::cerr << "FAIL " << test.name << " " << e.what() << '\n';
      ++failures;
    }
  }
  std::cout << seen.size() - failures << "/" << seen.size() << " passed\n";
  return seen.empty() ? 2 : failures > 0;
}

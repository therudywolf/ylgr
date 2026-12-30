#pragma once
struct TestBoard {
  const char* getManufacturerName() const { return "test"; }
};
inline TestBoard board;

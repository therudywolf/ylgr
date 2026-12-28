#include "bench.h"
#include <helpers/mqtt/PacketJson.h>
#include <cstring>

namespace {

// Use Packet's wire encoder. Supply a fixed hash since this bench excludes SHA256.
std::string render(const mesh::Packet& packet, bool tx, int score, int duration,
                   const char* origin = "bench", const char* id = "ABCD") {
  uint8_t bytes[MAX_TRANS_UNIT];
  const int len = packet.writeTo(bytes);
  CHECK(len == packet.getRawLength());
  const char hex[] = "0123456789ABCDEF";
  std::string raw;
  for (int i = 0; i < len; ++i) {
    raw += hex[bytes[i] >> 4];
    raw += hex[bytes[i] & 15];
  }
  const mqtt_uplink::PacketJson json{origin, id, "2026-01-02T03:04:05.000000", "03:04:05",
                                     "02/01/2026", len, raw.c_str(), "0123456789ABCDEF"};
  char out[1280];
  const int n = json.writeTo(out, sizeof(out), packet, tx, -107, -2.5f, score, duration);
  CHECK(n > 0 && n < static_cast<int>(sizeof(out)));
  CHECK(std::strlen(out) == static_cast<size_t>(n));
  // MQTTUplink drops truncated documents using snprintf's required length.
  char small[12];
  CHECK(json.writeTo(small, sizeof(small), packet, tx, -107, -2.5f, score, duration) == n);
  CHECK(small[sizeof(small) - 1] == '\0');
  return out;
}

TEST(mqtt_tx_json_direct_last_hop) {
  mesh::Packet packet;
  const uint8_t wire[] = {0x3E, 0x00, 0xAB, 0x01};
  CHECK(packet.readFrom(wire, sizeof(wire)));
  CHECK(render(packet, true, -1, 123) ==
        R"({"origin":"bench","origin_id":"ABCD","timestamp":"2026-01-02T03:04:05.000000","type":"PACKET",)"
        R"("direction":"tx","time":"03:04:05","date":"02/01/2026","len":"4","packet_type":"15",)"
        R"("route":"D","payload_len":"2","raw":"3E00AB01","duration":"123","hash":"0123456789ABCDEF"})");
  for (auto route : {ROUTE_TYPE_DIRECT, ROUTE_TYPE_TRANSPORT_DIRECT}) {
    packet.header = (PAYLOAD_TYPE_RAW_CUSTOM << PH_TYPE_SHIFT) | route;
    for (int width = 1; width <= 3; ++width) {
      packet.setPathHashSizeAndCount(width, 0);
      for (bool tx : {false, true}) {
        const auto text = render(packet, tx, 0, 0);
        CHECK(text.find("\"route\":\"D\"") != std::string::npos);
        CHECK(text.find("\"path\"") == std::string::npos);
        CHECK(text.find("\"duration\":\"0\"") != std::string::npos);
      }
    }
  }
}

TEST(mqtt_tx_json_direct_path_and_rx_fields) {
  mesh::Packet packet;
  const uint8_t wire[] = {0x3E, 0x42, 0xAB, 0x01, 0xFE, 0xDC, 0x19};
  CHECK(packet.readFrom(wire, sizeof(wire)));
  const auto tx = render(packet, true, 850, 48);
  CHECK(tx.find("\"route\":\"D\"") != std::string::npos);
  CHECK(tx.find("\"raw\":\"3E42AB01FEDC19\",\"duration\":\"48\",\"hash\":\"0123456789ABCDEF\","
                "\"path\":\"path_2x2_4b\"}") != std::string::npos);
  CHECK(render(packet, false, 850, 49) ==
        R"({"origin":"bench","origin_id":"ABCD","timestamp":"2026-01-02T03:04:05.000000","type":"PACKET",)"
        R"("direction":"rx","time":"03:04:05","date":"02/01/2026","len":"7","packet_type":"15",)"
        R"("route":"D","payload_len":"1","raw":"3E42AB01FEDC19","SNR":"-2.5","RSSI":"-107",)"
        R"("score":"850","duration":"49","hash":"0123456789ABCDEF","path":"path_2x2_4b"})");
}

TEST(mqtt_tx_json_flood_optional_metrics) {
  mesh::Packet packet;
  const uint8_t wire[] = {0x3D, 0x01, 0xAA, 0xFF};
  CHECK(packet.readFrom(wire, sizeof(wire)));
  for (auto route : {ROUTE_TYPE_FLOOD, ROUTE_TYPE_TRANSPORT_FLOOD}) {
    packet.header = (PAYLOAD_TYPE_RAW_CUSTOM << PH_TYPE_SHIFT) | route;
    const auto tx = render(packet, true, -1, -1);
    CHECK(tx.find("\"route\":\"F\"") != std::string::npos);
    for (const char* key : {"\"path\"", "\"SNR\"", "\"RSSI\"", "\"score\"", "\"duration\""}) {
      CHECK(tx.find(key) == std::string::npos);
    }
    CHECK(render(packet, true, -1, 15).find("\"duration\":\"15\"") != std::string::npos);
    const auto rx = render(packet, false, -1, 15);
    CHECK(rx.find("\"route\":\"F\"") != std::string::npos);
    CHECK(rx.find("\"SNR\":\"-2.5\",\"RSSI\":\"-107\",\"hash\":\"0123456789ABCDEF\"}") != std::string::npos);
  }
}

TEST(mqtt_tx_json_full_transport_frame) {
  mesh::Packet packet;
  packet.header = (PAYLOAD_TYPE_RAW_CUSTOM << PH_TYPE_SHIFT) | ROUTE_TYPE_TRANSPORT_DIRECT;
  packet.transport_codes[0] = packet.transport_codes[1] = 0;
  packet.setPathHashSizeAndCount(2, 32);
  packet.payload_len = MAX_PACKET_PAYLOAD;
  std::memset(packet.path, 0xAB, sizeof(packet.path));
  std::memset(packet.payload, 0xFF, sizeof(packet.payload));
  const std::string origin(79, 'a'), id(PUB_KEY_SIZE * 2, 'A');
  for (bool tx : {false, true}) {
    const auto text = render(packet, tx, 1000, 12345, origin.c_str(), id.c_str());
    CHECK(text.find("\"len\":\"254\"") != std::string::npos);
    CHECK(text.find(std::string(MAX_PACKET_PAYLOAD * 2, 'F') + "\"") != std::string::npos);
    CHECK(text.find("\"duration\":\"12345\",\"hash\":\"0123456789ABCDEF\","
                    "\"path\":\"path_32x2_64b\"}") != std::string::npos);
  }
}
}  // namespace

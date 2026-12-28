#pragma once

#include <Packet.h>
#include <stdio.h>

namespace mqtt_uplink {

// The caller supplies escaped origin text and the encoded wire image and hash.
struct PacketJson {
  const char* origin;
  const char* origin_id;
  const char* timestamp;
  const char* time_only;
  const char* date_only;
  int raw_len;
  const char* raw_hex;
  const char* hash_hex;

  int writeTo(char* buffer, size_t size, const mesh::Packet& packet, bool is_tx,
              int rssi, float snr, int score, int duration) const {
    // The upper bits of path_len encode hash width, even on the last direct hop.
    const bool direct = packet.isRouteDirect();
    char path[36] = {};
    if (direct && packet.getPathHashCount() != 0) {
      snprintf(path, sizeof(path), ",\"path\":\"path_%ux%u_%ub\"", (unsigned)packet.getPathHashCount(),
               (unsigned)packet.getPathHashSize(), (unsigned)packet.getPathByteLen());
    }

    char metrics[128] = {};
    int n = 0;
    if (is_tx) {
      if (duration >= 0) {
        n = snprintf(metrics, sizeof(metrics), ",\"duration\":\"%d\"", duration);
      }
    } else if (score >= 0) {
      n = snprintf(metrics, sizeof(metrics),
                   ",\"SNR\":\"%.1f\",\"RSSI\":\"%d\",\"score\":\"%d\",\"duration\":\"%d\"",
                   snr, rssi, score, duration);
    } else {
      n = snprintf(metrics, sizeof(metrics), ",\"SNR\":\"%.1f\",\"RSSI\":\"%d\"", snr, rssi);
    }
    if (n < 0 || static_cast<size_t>(n) >= sizeof(metrics)) return -1;

    return snprintf(buffer, size,
                    "{\"origin\":\"%s\",\"origin_id\":\"%s\",\"timestamp\":\"%s\",\"type\":\"PACKET\","
                    "\"direction\":\"%s\",\"time\":\"%s\",\"date\":\"%s\",\"len\":\"%d\",\"packet_type\":\"%u\","
                    "\"route\":\"%c\",\"payload_len\":\"%u\",\"raw\":\"%s\"%s,\"hash\":\"%s\"%s}",
                    origin, origin_id, timestamp, is_tx ? "tx" : "rx", time_only, date_only, raw_len,
                    (unsigned)packet.getPayloadType(), direct ? 'D' : 'F', (unsigned)packet.payload_len,
                    raw_hex, metrics, hash_hex, path);
  }
};

}  // namespace mqtt_uplink

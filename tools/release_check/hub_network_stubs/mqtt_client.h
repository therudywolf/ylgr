#pragma once
#include <cstdlib>

// Only enough of the SDK to compile the real settings and reload paths.
// Any attempt to connect or enqueue a message must fail the test.
enum { MQTT_TRANSPORT_OVER_WSS, MQTT_EVENT_ANY, MQTT_EVENT_CONNECTED, MQTT_EVENT_DISCONNECTED,
       MQTT_EVENT_ERROR, MQTT_EVENT_BEFORE_CONNECT };
using esp_event_base_t = const char*;
using esp_mqtt_client_handle_t = void*;
struct TestEvent { void* error_handle; };
using esp_mqtt_event_handle_t = TestEvent*;
struct esp_mqtt_client_config_t {
  const char *uri, *password, *host, *path, *cert_pem, *username, *client_id, *lwt_topic, *lwt_msg;
  int transport, port, keepalive, buffer_size, out_buffer_size, reconnect_timeout_ms;
  int network_timeout_ms, disable_auto_reconnect, lwt_qos, lwt_retain;
};
inline void* esp_mqtt_client_init(const esp_mqtt_client_config_t*) { std::abort(); }
inline int esp_mqtt_client_register_event(...) { std::abort(); }
inline int esp_mqtt_client_start(...) { std::abort(); }
inline int esp_mqtt_client_stop(...) { std::abort(); }
inline int esp_mqtt_client_destroy(...) { std::abort(); }
inline int esp_mqtt_client_enqueue(...) { std::abort(); }

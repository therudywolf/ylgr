#!/usr/bin/env python3
"""Offline compatibility checks for this Ylgr pair. No device or network access."""
import argparse
from pathlib import Path
import json
import re
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]
PAGER = ROOT / "overlays/pager"
HUB = ROOT / "overlays/repeater"


def require(condition, label):
    if not condition:
        raise ValueError(label)


def read(path):
    return path.read_text(encoding="utf-8")


def status_packet(hub_header, hub, ui):
    # Recreate the little-endian wire record from the real C declarations.
    fields = re.search(r"struct RepeaterStats\s*\{(.*?)\};", hub_header, re.S)[1]
    fields = re.sub(r"//[^\n]*", "", fields)
    codes = {"uint16_t": "H", "int16_t": "h", "uint32_t": "I"}
    layout = {}
    wire = bytearray()
    for line in fields.split(";"):
        if not line.strip():
            continue
        kind, names = line.split(None, 1)
        fmt = "<" + codes[kind]
        size = struct.calcsize(fmt)
        for key in names.split(","):
            name = key.strip()
            require(len(wire) % size == 0, "target alignment changed")
            value = (len(layout) + 1) * (-17 if kind == "int16_t" else 19)
            layout[name] = (len(wire), size, fmt, value)
            wire.extend(struct.pack(fmt, value))
    require(len(wire) == 56 and "memcpy(&reply_data[4], &stats, sizeof(stats))" in hub,
            "STATUS response layout")
    mapping = {
        "hub_batt_mv": "batt_milli_volts", "hub_queue_len": "curr_tx_queue_len",
        "hub_noise": "noise_floor", "hub_rssi": "last_rssi", "hub_rx_pkts": "n_packets_recv",
        "hub_tx_pkts": "n_packets_sent", "hub_uptime": "total_up_time_secs",
        "hub_tx_flood": "n_sent_flood", "hub_tx_direct": "n_sent_direct",
        "hub_errors": "err_events", "snr_x4": "last_snr",
    }
    decode = ui.split("bool handleHubResponse(", 1)[1].split("return true;\n  }", 1)[0]
    copies = re.findall(r"memcpy\(&(\w+),\s*data \+ (\d+),\s*(\d+)\)", decode)
    require(len(copies) == len(mapping) and "len < 52" in decode, "STATUS parser")
    for dest, offset, length in copies:
        position, size, fmt, expected = layout[mapping[dest]]
        require((position, size) == (int(offset), int(length)), "STATUS offsets: " + dest)
        require(struct.unpack_from(fmt, wire, int(offset))[0] == expected, dest)
    require("snr_x4 / 4.0f" in decode, "SNR scaling")
    print("PASS STATUS: 4-byte tag, 56-byte body, 11 fields, signed SNR x4")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--working-pager", action="store_true", help="use the MeshCore working tree")
    parser.add_argument("--working-hub", action="store_true", help="use the MeshCoreTel-firmware working tree")
    args = parser.parse_args()
    companion = (ROOT / "MeshCore" if args.working_pager else PAGER) / "examples/companion_radio"
    hub_dir = ROOT / "MeshCoreTel-firmware" if args.working_hub else HUB
    repeater = hub_dir / "examples/simple_repeater"
    pager = read(companion / "MyMesh.cpp")
    hub = read(repeater / "MyMesh.cpp")
    ui = read(companion / "ui-new/UITask.cpp")
    web = read(hub_dir / "src/helpers/web/WebPanelServer.cpp")
    cli = read(hub_dir / "src/helpers/CommonCLI.cpp")
    mqtt = read(hub_dir / "src/helpers/mqtt/MQTTUplink.cpp")
    status_packet(read(repeater / "MyMesh.h"), hub, ui)

    profile = pager.split("void MyMesh::applyMowProfile()", 1)[1].split("}", 1)[0]
    params = {name: float(value) for name, value in
              re.findall(r"_prefs\.(\w+)\s*=\s*([0-9.]+)f?;", profile)}
    require(struct.pack("<f", params.pop("freq")) == struct.pack("<f", 868.731),
            "MOW frequency after float32 rounding")
    require(params == dict(bw=62.5, sf=7, cr=7, path_hash_mode=1, tz_offset=3), "MOW preset")
    require("savePrefs();" in profile and "radio_driver.setParams" in profile, "preset persistence")
    require("path_hash_mode == 1" in ui and "tz_offset == 3" in ui, "MOW indicator")
    require('name="pathHashMode"' in web or 'id="pathHashMode"' in web, "hash selector")
    require('value="1">2-byte' in web and 'data-prefix="set path.hash.mode "' in web
            and 'data-prefix="set mqtt.iata "' in web, "separate controls")
    require("path.hash.mode " in cli and "path_hash_mode + 1" in hub, "wire hash width")
    require('meshcore/%s/%s/%s' in mqtt and "isUnsetIataValue" in mqtt
            and "hasTimeSync()" in mqtt and "isWifiConnected()" in mqtt, "observer gates")
    preset = json.loads(read(ROOT / "docs/integrations/meshcoretel_mow.json"))
    require((preset["id"], preset["freq_hz"], preset["bw_khz"], preset["sf"], preset["cr"],
             preset["path_hash_bytes"]) == ("meshcoretel_mow", 868731018, 62.5, 7, "4/7", 2),
            "Vitnir SDR MOW preset")
    require(preset["symbol_ms"] == 2 ** preset["sf"] / preset["bw_khz"], "MOW symbol time")
    print("PASS MOW: 868.731 MHz, 62.5 kHz, SF7, CR4/7, path 2 bytes; Vitnir SDR and symbol time")
    require("TXT_TYPE_CLI_DATA, cmd" in pager and "TXT_TYPE_CLI_DATA" in hub, "CLI type")
    require("command[2] == '|'" in hub and 'get wifi.status' in hub, "CLI correlation")
    require("REQ_TYPE_GET_STATUS" in pager and "REQ_TYPE_GET_STATUS" in hub, "STATUS type")
    require("client->isAdmin()" in hub and "client->permissions" in hub, "server role")
    print("PASS paired CLI command, STATUS and role fields (source contracts only)")
    print("LIMIT Static checks cannot read device settings or establish delivery, ACL or broker state.")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, TypeError, IndexError, OSError) as exc:
        sys.exit(f"FAIL {exc}")

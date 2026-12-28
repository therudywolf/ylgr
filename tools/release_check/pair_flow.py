#!/usr/bin/env python3
"""Compile selected production paths from the local overlays into a host-only test."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile


HERE = Path(__file__).resolve().parent
OVERLAYS = HERE.parents[1] / "overlays"
PAGER = OVERLAYS / "pager/examples/companion_radio"
HUB = OVERLAYS / "repeater/examples/simple_repeater"


def section(path, first, after):
    """Keep the original code and line numbers. Refuse ambiguous boundaries."""
    src = path.read_text(encoding="utf-8")
    for anchor in (first, after):
        if src.count(anchor) != 1:
            raise ValueError(f"{path.name}: expected one occurrence of {anchor!r}")
    start, end = src.index(first), src.index(after)
    if start >= end:
        raise ValueError(f"{path.name}: reversed boundaries at {first!r}")
    number = src.count("\n", 0, start) + 1
    return f'#line {number} "{path.relative_to(OVERLAYS).as_posix()}"\n' + src[start:end] + "\n"


def definitions(path, names):
    src = path.read_text(encoding="utf-8")
    result = ""
    for name in names.split():
        lines = re.findall(rf"^#define +{name} +.*$", src, re.M)
        if len(lines) != 1:
            raise ValueError(f"{path.name}: expected one definition of {name}")
        result += lines[0] + "\n"
    return result


def sources():
    hub = HUB / "MyMesh.cpp"
    pager = PAGER / "MyMesh.cpp"
    header = PAGER / "MyMesh.h"
    base = PAGER.parents[1] / "src/helpers/BaseChatMesh.cpp"
    login = section(base, "int BaseChatMesh::sendLogin(", "int BaseChatMesh::sendAnonReq(")
    if login.count("    int tlen;") != 1 or login.count("pkt = createAnonDatagram(") != 1:
        raise ValueError("review login request framing")
    ui = PAGER / "ui-new/UITask.cpp"
    return {
        # The unchanged Ylgr* headers include MeshCore.h for two constants.
        "MeshCore.h": "#pragma once\n#define PUB_KEY_SIZE 32\n#define CIPHER_BLOCK_SIZE 16\n",
        "hub.inc": definitions(hub, "REQ_TYPE_GET_STATUS RESP_SERVER_LOGIN_OK FIRMWARE_VER_LEVEL")
        + section(HUB / "MyMesh.h", "struct RepeaterStats {", "struct WebSensorSnapshot {"),
        "status.inc": section(hub, "int MyMesh::handleRequest(",
                              "  if (payload[0] == REQ_TYPE_GET_TELEMETRY_DATA)") + "return 0;\n}\n",
        "login.inc": section(hub, "  uint32_t now = getRTCClock()->getCurrentTimeUnique();\n  memcpy(reply_data,",
                             "\n}\n\nuint8_t MyMesh::handleAnonRegionsReq("),
        "login_payload.inc": "    int tlen;" + login.split("    int tlen;")[1].split("pkt = createAnonDatagram(")[0],
        "app_login.inc": section(pager, "  } else if (cmd_frame[0] == CMD_SEND_LOGIN &&",
                                 "  } else if (cmd_frame[0] == CMD_SEND_ANON_REQ &&")
        + section(pager, "  } else if (cmd_frame[0] == CMD_LOGOUT &&",
                  "  } else if (cmd_frame[0] == CMD_GET_CHANNEL &&"),
        # Skip the legacy plain-text ACK path. Capture CLI_DATA before datagram creation.
        "cli.inc": section(hub, "if (type == PAYLOAD_TYPE_TXT_MSG && len > 5 && client->isAdmin())",
                           "      if (flags == TXT_TYPE_PLAIN)")
        + section(hub, "      uint8_t temp[169];",
                  "        auto reply = createDatagram(PAYLOAD_TYPE_TXT_MSG, client->id, secret, temp,")
        + "return Frame(temp, temp + 5 + text_len);\n}\n}\n}\n",
        "cli_command.inc": section(hub, "  while (*command == ' ') command++;", "  // handle ACL related commands")
        + section(hub, 'if (memcmp(command, "get wifi.status", 15) == 0)',
                  '  } else if (strcmp(command, "wifi.scan")') + "}\n",
        "pager.inc": definitions(header, "REQ_TYPE_GET_STATUS")
        + definitions(pager, "CMD_SEND_LOGIN CMD_LOGOUT ERR_CODE_TABLE_FULL ERR_CODE_NOT_FOUND "
                       "RESP_CODE_SENT PUSH_CODE_PATH_DISCOVERY_RESPONSE")
        + definitions(pager, "PUSH_CODE_LOGIN_SUCCESS PUSH_CODE_BINARY_RESPONSE "
                      "PUSH_CODE_TELEMETRY_RESPONSE PUSH_CODE_STATUS_RESPONSE"),
        "base_path.inc": section(base, "bool BaseChatMesh::onContactPathRecv(", "void BaseChatMesh::onAckRecv("),
        "pager_methods.inc": section(pager, "void MyMesh::onContactResponse(", "void MyMesh::onControlDataRecv(")
        + section(pager, "bool MyMesh::sendHubCliCommand(", "void MyMesh::recordContactSnr("),
        "ui.inc": section(header, "  bool requestRepeaterStatus(", "  // Never fall back to a public channel")
        + section(ui, "  ylgr::HubRequest hub_status;", "  static const int kHubMenuItems")
        + section(ui, "  ylgr::HubRequest hub_cli;", "\n#if UI_DISCOVER_SCREEN\n  DiscoveredNode discovered")
        + section(ui, "  bool hubAdmin() {", "  void openHub() {")
        + section(ui, "  void hubMissingAlert() {", "  void addPersonalMsg(")
        + section(ui, "  void stopWalk() {", "  void toggleWalk() {"),
        "timeout.inc": section(ui, "    if (hub_cli.pending &&", "    if (walk.expired(now)) {\n      stopWalk();"),
    }


def main():
    parts = sources()
    with tempfile.TemporaryDirectory(prefix="ylgr-flow-") as temp:
        for name, body in parts.items():
            (Path(temp) / name).write_text(body, encoding="utf-8")
        binary = Path(temp) / "pair_flow"
        subprocess.run(["g++", "-std=c++17", "-Wall", "-Werror", "-no-pie",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", temp, "-I", PAGER, HERE / "pair_flow.cpp", "-o", binary], check=True, timeout=60)
        subprocess.run([binary], check=True, timeout=15)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        sys.exit(f"FAIL {exc}")

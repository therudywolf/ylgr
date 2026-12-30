#!/usr/bin/env python3
"""Exercise the pager storage paths using a working or restored MeshCore tree."""
from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
CORE = HERE.parents[1] / "MeshCore"
PAGER = CORE / "examples/companion_radio"


def before(source, steps):
    pos = 0
    for step in steps:
        pos = source.index(step, pos) + len(step)


def guard():
    main = (PAGER / "main.cpp").read_text(encoding="utf-8")
    boot = main[main.index("void setup()"):main.index("void loop()")]
    if "SPIFFS.begin(true)" in main or "SPIFFS.format(" in main or "esp_spiffs_check(" in main:
        raise ValueError("unexpected destructive startup path")
    before(boot, ["storage::mount(SPIFFS)", "storageHold(Fault::Mount)", "confirmFirstStart()",
                  "prepareStorage(false)", "storageHold(fault)", "radio_init()", "prepareStorage(true)",
                  "the_mesh.begin()", "bluetooth_interface.begin("])
    mesh = (PAGER / "MyMesh.cpp").read_text(encoding="utf-8")
    before(mesh, ["MyMesh::prepareStorage", "if (!fresh && !_store->loadMainIdentity(self_id))",
                  "return Fault::Identity;", "if (fresh)", "radio_new_identity()", "createMainIdentity",
                  "loadPrefs(_prefs)", "loadContacts(this)", "loadChannels(this)", "protectIdentity("])
    print("PASS boot guards, storage checks before normal radio and BLE startup", flush=True)


def main():
    guard()
    with tempfile.TemporaryDirectory(prefix="ylgr-storage-") as directory:
        for name in ("pager_storage", "pager_prefs", "pager_records", "pager_identity"):
            dest = Path(directory) / name
            flags = ["-std=c++17", "-Wall", "-Wextra", "-Wno-sign-compare", "-Wno-unused-parameter", "-no-pie",
                     "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                     "-I", PAGER, "-I", CORE / "src", "-I", CORE / "test/mocks"]
            inputs = [HERE / (name + ".cpp")]
            if name == "pager_identity":
                # Only the native identity codec is linked. The Arduino
                # signature verifier is outside this test and its section is discarded.
                stub = Path(directory) / "Ed25519.h"
                stub.write_text("struct Ed25519 { static bool verify(const unsigned char*, "
                                "const unsigned char*, const unsigned char*, unsigned long); };\n",
                                encoding="utf-8")
                library = CORE / "lib/ed25519"
                # The host Stream mock lacks println() in the unused printTo method.
                flags.extend(["-ffunction-sections", "-Wl,--gc-sections", "-Dprintln()=flush()",
                              "-I", directory, "-I", library])
                inputs.append(CORE / "src/Identity.cpp")
                for source in ("fe", "ge", "keypair", "key_exchange", "sha512"):
                    obj = Path(directory) / (source + ".o")
                    subprocess.run(["gcc", "-std=c99", "-c", library / (source + ".c"), "-o", obj],
                                   check=True, timeout=30)
                    inputs.append(obj)
            if name == "pager_prefs":
                flags.append("-DENABLE_WIFI_INTERFACE")
                inputs.extend(CORE / "src" / p for p in ("helpers/ConfigSerializer.cpp",
                              "helpers/DynamicConfigSerializer.cpp", "Utils.cpp"))
            subprocess.run(["g++", *flags, *inputs, "-o", dest], check=True, timeout=60)
            subprocess.run([dest], check=True, timeout=15)


if __name__ == "__main__":
    main()

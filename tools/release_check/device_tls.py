#!/usr/bin/env python3
"""Exercise the same Mbed TLS 2.28.7 implementation on a PC, entirely in memory."""

import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile
from urllib.request import urlopen


REV = "555f84735aecdbd76a566cf087ec8425dfb0c8ab"
URL = "https://codeload.github.com/Mbed-TLS/mbedtls/tar.gz/" + REV
SHA256 = "643a5468dbec2226c6591b7cc11413dec4251a12a50f3085d0493165ce875eff"
ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=Path, help="Local pinned Mbed TLS archive for an offline build")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ylgr-tls-") as work:
        path = Path(work)
        archive = args.archive
        if archive is None:
            archive = path / "mbedtls.tar.gz"
            with urlopen(URL, timeout=60) as response:
                archive.write_bytes(response.read(12000000))
        if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
            raise SystemExit("Unexpected Mbed TLS archive")
        with tarfile.open(archive, mode="r:gz") as source:
            source.extractall(path, filter="data")
        dep = path / ("mbedtls-" + REV)
        subprocess.run(["make", "-s", "-j2", "-C", str(dep / "library"), "static"],
                       check=True, stdout=subprocess.DEVNULL)
        src = ROOT / "MeshCoreTel-firmware/src"
        app = path / "device-tls"
        subprocess.run([
            os.environ.get("CXX", "g++"), "-std=c++17", "-Wall", "-Wextra", "-O1", "-g",
            "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-sanitize-recover=all",
            "-no-pie", "-DYLGR_TLS_HOST_TEST=1", "-I" + str(src), "-I" + str(dep / "include"),
            str(src / "helpers/web/DeviceTls.cpp"), str(ROOT / "tools/release_check/device_tls.cpp"),
            "-L" + str(dep / "library"), "-lmbedtls", "-lmbedx509", "-lmbedcrypto", "-o", str(app)
        ], check=True)
        subprocess.run([str(app)], check=True, timeout=60)


if __name__ == "__main__":
    main()

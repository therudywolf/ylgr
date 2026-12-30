#!/usr/bin/env python3
"""Offline storage checks for the Heltec V4 repeater. No radio or credentials."""
from pathlib import Path
import os
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
FW = HERE.parents[1] / 'MeshCoreTel-firmware'
SRC = FW / 'src'
HELPERS = SRC / 'helpers'


def run(cmd):
    subprocess.run(cmd, check=True, timeout=160)


def main():
    entry = (FW / 'examples/simple_repeater/main.cpp').read_text(encoding='utf8')
    assert entry.index('HubStorage::mount(') < entry.index('HubStorage::prepare(') < entry.index('radio_init()')
    assert 'SPIFFS.begin(true)' not in entry
    assert 'YLGR_HUB_STORAGE=1' in (FW / 'variants/eastmesh_mqtt/platformio.ini').read_text(encoding='utf8')
    print('PASS storage gate before radio', flush=True)
    with tempfile.TemporaryDirectory(prefix='ylgr-hub-') as work:
        tmp = Path(work)
        for stub in ('freertos/FreeRTOS.h', 'freertos/semphr.h', 'esp_spiffs.h'):
            (tmp / stub).parent.mkdir(exist_ok=True)
            (tmp / stub).touch()
        (tmp / 'Ed25519.h').write_text('struct Ed25519 {static bool verify(const unsigned char*,'
                                        'const unsigned char*, const unsigned char*, unsigned long);};')
        base = [os.environ.get('CXX', 'g++'), '-std=c++17', '-O1', '-g', '-Wall', '-Wextra',
                '-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-class-memaccess', '-Wno-reorder',
                '-ffunction-sections', '-Wl,--gc-sections', '-fsanitize=address,undefined',
                '-fno-sanitize-recover=all', '-fno-omit-frame-pointer', '-no-pie']
        inc = ['-I', SRC, '-I', FW / 'test/mocks']
        acl = ['-DESP32', '-DYLGR_HUB_STORAGE=1', '-I', HERE / 'hub_acl_stubs', *inc]
        inputs = [HELPERS / 'ClientACL.cpp', SRC / 'Packet.cpp']
        binary = tmp / 'test'
        def suite(name, flags, extra=()):
            run([*base, *flags, HERE / (name+'.cpp'), *extra, '-o', binary])
            run([binary])

        lib = FW / 'lib/ed25519'
        objects = []
        for source in ('fe','ge','keypair','key_exchange','sha512'):
            obj = tmp / (source + '.o')
            run(['gcc','-std=c99','-c', lib / (source+'.c'),'-o',obj])
            objects.append(obj)
        flags = ['-I', HERE / 'hub_storage_stubs', '-I', tmp, '-I', lib, *acl,
                 '-DWITH_MQTT_UPLINK=1', '-DYLGR_DEVICE_TLS=1']
        files = [*inputs, SRC / 'Identity.cpp', HELPERS / 'NetworkPrefs.cpp',
                 HELPERS / 'web/WebPrefs.cpp', HELPERS / 'mqtt/MQTTPrefs.cpp',
                 HELPERS / 'TxtDataHelpers.cpp', *objects]
        for profile in (0, 1):
            print('Board profile',profile,flush=True)
            suite('hub_storage', [*flags, '-DYLGR_HUB_PROFILE='+str(profile)], files)
        # Exercise the actual packed fields, including both credentials and
        # fields appended at the end of the record by newer firmware.
        header = (HELPERS / 'CommonCLI.h').read_text(encoding='utf8')
        cli = (HELPERS / 'CommonCLI.cpp').read_text(encoding='utf8')
        fields = header[header.index('struct NodePrefs {'):header.index('class CommonCLICallbacks {')]
        start = cli.index('static void readPrefsFields(Source& file, NodePrefs* _prefs) {')
        codecs = cli[start:cli.index('#define MIN_LOCAL_ADVERT_INTERVAL', start)]
        (tmp / 'hub_codec.inc').write_text(fields + '\ntemplate <typename Source>\n' + codecs,
                                           encoding='utf8')
        suite('hub_common', ['-I', tmp, '-DYLGR_PROTECTED_PREFS=1', *inc])
        suite('hub_acl', acl, inputs)
        suite('hub_network', ['-I', HERE / 'hub_network_stubs', *inc])


if __name__ == '__main__':
    main()

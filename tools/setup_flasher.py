#!/usr/bin/env python3
"""Install the pinned Tuya T5AI/BK7258 UART utility for this Apple Silicon Mac."""
import hashlib
import io
from pathlib import Path
import platform
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
VERSION = '3.2.10'
URL = ('https://github.com/tuya/tyutool/releases/download/v' + VERSION +
       '/tyutool-cli_macos_aarch64_' + VERSION + '.tar.gz')
SHA256 = '4ee84e22d468d511aa99e8b5db21a60306fb52b5c37c503976b9472a5a414186'


def main():
    if platform.system() != 'Darwin' or platform.machine() != 'arm64':
        raise SystemExit('This installer targets macOS arm64; use the matching tyutool release for another host.')
    archive = ROOT / 'artifacts/tyutool-cli.tar.gz'
    archive.parent.mkdir(exist_ok=True)
    if not archive.exists() or hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
        urllib.request.urlretrieve(URL, archive)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
        raise SystemExit('tyutool checksum mismatch; refusing to install.')
    with tarfile.open(fileobj=io.BytesIO(archive.read_bytes()), mode='r:gz') as bundle:
        entry = bundle.getmember('tyutool_cli')
        if not entry.isfile():
            raise SystemExit('Unexpected archive contents.')
        binary = bundle.extractfile(entry).read()
    destination = ROOT / 'vendor/tyutool/tyutool_cli'
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(binary)
    destination.chmod(0o755)
    print(f'Installed tyutool {VERSION}: {destination}')


if __name__ == '__main__':
    main()

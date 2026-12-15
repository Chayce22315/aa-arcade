#!/usr/bin/env python3
"""Rebuilds data/certs/cacert.pem, the root certificates the game trusts for wss:// relays.

The bundle is Mozilla's list of roots trusted for websites (MPL-2.0) exactly as the certifi package
ships it. The wheel is pinned by version and SHA-256 below, so the file only ever comes from that
verified download, never from this machine's certificate store (a system store can hold local
additions, such as a company's or a sandbox's interception CA, that must never ship in the game).

    python3 tools/update_ca_bundle.py                      # download the pinned wheel from PyPI
    python3 tools/update_ca_bundle.py --wheel certifi.whl  # a copy of the same wheel, offline

To move to a newer certifi: set VERSION and SHA256 to the new wheel's (pypi.org/project/certifi,
"Download files", the .whl's SHA256), run this, read the diff, and commit both.
"""

import argparse
import hashlib
import io
import json
import pathlib
import re
import sys
import urllib.request
import zipfile

sys.dont_write_bytecode = True

VERSION = "2026.11.20"
SHA256 = "7422df25243767b9877031a2248cb14d09ddac9beee846f4cef3d5c9191d488f"  # certifi-2026.11.20-py3-none-any.whl

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "data" / "certs" / "cacert.pem"
BLOCK = re.compile(r"-----BEGIN CERTIFICATE-----\n[A-Za-z0-9+/=\n]+?-----END CERTIFICATE-----")


def download_wheel() -> bytes:
    with urllib.request.urlopen(f"https://pypi.org/pypi/certifi/{VERSION}/json", timeout=30) as r:
        info = json.load(r)
    wheels = [f for f in info["urls"] if f["filename"].endswith("-py3-none-any.whl")]
    if len(wheels) != 1:
        raise SystemExit(f"certifi {VERSION}: expected one wheel on PyPI, found {len(wheels)}")
    with urllib.request.urlopen(wheels[0]["url"], timeout=60) as r:
        return r.read()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--wheel", type=pathlib.Path, help=f"a local certifi-{VERSION}-py3-none-any.whl")
    args = parser.parse_args()

    wheel = args.wheel.read_bytes() if args.wheel else download_wheel()
    digest = hashlib.sha256(wheel).hexdigest()
    if digest != SHA256:
        print(f"certifi wheel SHA-256 {digest} is not the pinned {SHA256}: refusing it", file=sys.stderr)
        return 1
    with zipfile.ZipFile(io.BytesIO(wheel)) as z:
        pem = z.read("certifi/cacert.pem").decode("ascii").replace("\r\n", "\n")
    count = len(BLOCK.findall(pem))
    if count < 100:
        print(f"only {count} certificates in certifi {VERSION}: not Mozilla's root list", file=sys.stderr)
        return 1
    header = (
        "# Root certificates spindle trusts for wss:// relays (docs/ONLINE.md): Mozilla's list of roots\n"
        f"# trusted for websites (MPL-2.0, https://www.mozilla.org/MPL/2.0/), as certifi {VERSION} ships it\n"
        f"# (wheel SHA-256 {SHA256}).\n"
        f"# {count} certificates. Rebuild with tools/update_ca_bundle.py; never from a system store.\n\n"
    )
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(header + pem.rstrip("\n") + "\n", encoding="ascii", newline="\n")
    print(f"wrote {count} certificates from certifi {VERSION} to {OUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

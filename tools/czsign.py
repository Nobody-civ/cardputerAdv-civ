#!/usr/bin/env python3
"""Owner-side tool for Cardputer Civ update packs.  Run this on YOUR computer, never on the device.

    pip install cryptography

    czsign.py keygen [--out czupdate.key]               make your signing key (do this ONCE)
    czsign.py knobs                                      list adjustable balance knobs, defaults and limits
    czsign.py sign spec.json --version N [--key czupdate.key] [--out update.czpack]
    czsign.py show update.czpack [--pubkey HEX]          inspect (and optionally verify) a pack

spec.json:  {"message": "Slower late game", "set": {"SCI_RATE": 0.01, "TECH_COST_LATE_GROWTH": 1.45}}

A pack is a COMPLETE snapshot: knobs it does not list go back to their defaults.
Version numbers must keep increasing; devices refuse a pack whose version is not newer.
"""
import argparse, json, os, re, struct, sys

try:
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey
    from cryptography.hazmat.primitives import serialization
    from cryptography.exceptions import InvalidSignature
except ImportError:
    sys.exit("This tool needs the 'cryptography' package:  pip install cryptography")

CONTEXT = b"CZ-UPDATE-1"
FORMAT = 1
MAX_SIZE = 512
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")

def f32(x):
    return struct.unpack("<f", struct.pack("<f", x))[0]

def load_knobs():
    """Single source of truth: parse ids/bounds from core/tunables.h and defaults from core/balance.h."""
    t = open(os.path.join(ROOT, "core", "tunables.h")).read()
    b = open(os.path.join(ROOT, "core", "balance.h")).read()
    defaults = {m.group(1): float(m.group(2)) for m in re.finditer(r"inline float\s+(\w+)\s*=\s*([-\d.]+)f", b)}
    knobs = {}
    for m in re.finditer(r"CZ_T\(\s*(\d+)\s*,\s*(\w+)\s*,\s*([-\d.]+)f?\s*,\s*([-\d.]+)f?\s*\)", t):
        kid, name, lo, hi = int(m.group(1)), m.group(2), float(m.group(3)), float(m.group(4))
        knobs[name] = dict(id=kid, lo=f32(lo), hi=f32(hi), default=defaults.get(name))
    if not knobs:
        sys.exit("could not read knob table from core/tunables.h")
    return knobs

def read_seed(path):
    raw = open(path).read().strip()
    seed = bytes.fromhex(raw)
    if len(seed) != 32:
        sys.exit("key file must contain a 32-byte hex seed")
    return seed

def pubkey_bytes(priv):
    return priv.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)

def cmd_keygen(a):
    if os.path.exists(a.out):
        sys.exit(f"{a.out} already exists; refusing to overwrite your signing key")
    seed = os.urandom(32)
    fd = os.open(a.out, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write(seed.hex() + "\n")
    pk = pubkey_bytes(Ed25519PrivateKey.from_private_bytes(seed))
    print(f"Private key written to {a.out}  (KEEP SECRET, BACK IT UP, never commit or upload it)")
    print(f"Public key (hex): {pk.hex()}\n")
    print("Paste into core/update_key.h:\n")
    print("constexpr uint8_t kUpdatePublicKey[32] = {")
    for i in range(0, 32, 16):
        print("    " + ", ".join("0x%02x" % x for x in pk[i:i+16]) + ",")
    print("};")

def cmd_knobs(a):
    print(f"{'knob':28} {'id':>3}  {'default':>9}  {'min':>9}  {'max':>9}")
    for name, k in sorted(load_knobs().items(), key=lambda kv: kv[1]["id"]):
        d = "?" if k["default"] is None else f"{k['default']:g}"
        print(f"{name:28} {k['id']:>3}  {d:>9}  {k['lo']:>9g}  {k['hi']:>9g}")

def cmd_sign(a):
    knobs = load_knobs()
    spec = json.load(open(a.spec))
    msg = spec.get("message", "")
    sets = spec.get("set", {})
    if not (1 <= a.version <= 0xFFFFFFFF):
        sys.exit("--version must be 1..4294967295 and higher than your previous pack")
    if len(msg) > 80 or not all(0x20 <= ord(c) <= 0x7E for c in msg):
        sys.exit("message must be printable ASCII, 80 characters max")
    if len(sets) > 64:
        sys.exit("too many knobs in one pack (max 64)")
    body = b"CZUP" + struct.pack("<BIB", FORMAT, a.version, len(sets))
    for name, val in sets.items():
        if name not in knobs:
            sys.exit(f"unknown knob '{name}' (run: czsign.py knobs)")
        k, v = knobs[name], f32(float(val))
        if not (k["lo"] <= v <= k["hi"]):
            sys.exit(f"{name}={val} is outside its allowed range [{k['lo']:g}, {k['hi']:g}]; devices would reject the whole pack")
        body += struct.pack("<Bf", k["id"], v)
    body += struct.pack("<B", len(msg)) + msg.encode("ascii")
    priv = Ed25519PrivateKey.from_private_bytes(read_seed(a.key))
    sig = priv.sign(CONTEXT + body)
    pack = body + sig
    if len(pack) > MAX_SIZE:
        sys.exit("pack too large")
    pubkey = priv.public_key()
    pubkey.verify(sig, CONTEXT + body)  # self-check
    with open(a.out, "wb") as f:
        f.write(pack)
    print(f"Wrote {a.out}: version {a.version}, {len(sets)} knob(s), {len(pack)} bytes")
    print(f"Signed with key whose public half is {pubkey_bytes(priv).hex()}")
    print("Reminder: this pack replaces ALL earlier overrides; unlisted knobs return to defaults.")

def parse(pack):
    if len(pack) < 75 or pack[:4] != b"CZUP":
        sys.exit("not a CZUP pack")
    body, sig = pack[:-64], pack[-64:]
    fmt, version, count = struct.unpack_from("<BIB", body, 4)
    off, entries = 4 + 6, []
    for _ in range(count):
        kid, val = struct.unpack_from("<Bf", body, off); off += 5
        entries.append((kid, val))
    mlen = body[off]; msg = body[off+1:off+1+mlen].decode("ascii", "replace")
    return body, sig, fmt, version, entries, msg

def cmd_show(a):
    pack = open(a.pack, "rb").read()
    body, sig, fmt, version, entries, msg = parse(pack)
    by_id = {k["id"]: n for n, k in load_knobs().items()}
    print(f"format {fmt}, version {version}, {len(pack)} bytes\nmessage: {msg}")
    for kid, val in entries:
        print(f"  {by_id.get(kid, '(unknown id %d)' % kid)} = {val:g}")
    if a.pubkey:
        try:
            Ed25519PublicKey.from_public_bytes(bytes.fromhex(a.pubkey)).verify(sig, CONTEXT + body)
            print("signature: VALID for the given public key")
        except InvalidSignature:
            print("signature: INVALID"); sys.exit(1)

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = p.add_subparsers(dest="cmd", required=True)
    k = sp.add_parser("keygen"); k.add_argument("--out", default="czupdate.key"); k.set_defaults(fn=cmd_keygen)
    n = sp.add_parser("knobs"); n.set_defaults(fn=cmd_knobs)
    s = sp.add_parser("sign"); s.add_argument("spec"); s.add_argument("--version", type=int, required=True)
    s.add_argument("--key", default="czupdate.key"); s.add_argument("--out", default="update.czpack"); s.set_defaults(fn=cmd_sign)
    w = sp.add_parser("show"); w.add_argument("pack"); w.add_argument("--pubkey"); w.set_defaults(fn=cmd_show)
    a = p.parse_args(); a.fn(a)

if __name__ == "__main__":
    main()

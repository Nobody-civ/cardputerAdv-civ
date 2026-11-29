#!/usr/bin/env bash
# End to end: Python signs a pack, the shipping C++ verifier accepts/rejects it.
set -u
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
PASS=0; FAIL=0
ok()   { PASS=$((PASS+1)); echo "  ok    $1"; }
bad()  { FAIL=$((FAIL+1)); echo "  FAIL  $1"; }
expect_fail() { if "$@" >/dev/null 2>&1; then bad "$DESC"; else ok "$DESC"; fi; }
expect_pass() { if "$@" >/dev/null 2>&1; then ok "$DESC"; else bad "$DESC"; fi; }

python3 tools/czsign.py keygen --out "$T/owner.key" > "$T/keygen.txt" || { echo "keygen failed"; exit 1; }
PK=$(grep -o 'Public key (hex): [0-9a-f]*' "$T/keygen.txt" | awk '{print $4}')
python3 tools/czsign.py keygen --out "$T/other.key" > "$T/keygen2.txt"
PK2=$(grep -o 'Public key (hex): [0-9a-f]*' "$T/keygen2.txt" | awk '{print $4}')
[ ${#PK} -eq 64 ] && ok "keygen prints a 32-byte public key" || bad "keygen output"
[ "$(stat -c %a "$T/owner.key")" = "600" ] && ok "private key file is mode 600" || bad "key file permissions"
DESC="keygen refuses to overwrite an existing key"; expect_fail python3 tools/czsign.py keygen --out "$T/owner.key"

echo '{"message":"Late game is slower","set":{"SCI_RATE":0.01,"TECH_COST_LATE_GROWTH":1.45}}' > "$T/spec.json"
DESC="owner signs a pack";                          expect_pass python3 tools/czsign.py sign "$T/spec.json" --version 1 --key "$T/owner.key" --out "$T/p.czpack"
DESC="device verifier accepts the owner's pack";    expect_pass ./build/czpack_check "$T/p.czpack" "$PK"
./build/czpack_check "$T/p.czpack" "$PK" | grep -q "SCI_RATE = 0.01" && ok "verifier applied the requested value" || bad "applied value"
DESC="a different public key is refused";           expect_fail ./build/czpack_check "$T/p.czpack" "$PK2"

python3 tools/czsign.py sign "$T/spec.json" --version 1 --key "$T/other.key" --out "$T/forged.czpack" >/dev/null
DESC="a pack signed by someone else is refused";    expect_fail ./build/czpack_check "$T/forged.czpack" "$PK"

python3 - "$T/p.czpack" "$T/tampered.czpack" <<'PY'
import sys
d = bytearray(open(sys.argv[1],'rb').read()); d[12] ^= 0x01
open(sys.argv[2],'wb').write(d)
PY
DESC="a tampered pack is refused";                  expect_fail ./build/czpack_check "$T/tampered.czpack" "$PK"

echo '{"message":"bad","set":{"SCI_RATE":5.0}}' > "$T/bad.json"
DESC="signing tool refuses an out-of-range value";  expect_fail python3 tools/czsign.py sign "$T/bad.json" --version 2 --key "$T/owner.key" --out "$T/bad.czpack"
echo '{"message":"x","set":{"NOT_A_KNOB":1}}' > "$T/bad2.json"
DESC="signing tool refuses an unknown knob";        expect_fail python3 tools/czsign.py sign "$T/bad2.json" --version 2 --key "$T/owner.key" --out "$T/bad2.czpack"
DESC="show verifies against the public key";        expect_pass python3 tools/czsign.py show "$T/p.czpack" --pubkey "$PK"
DESC="show flags a wrong public key";               expect_fail python3 tools/czsign.py show "$T/p.czpack" --pubkey "$PK2"
DESC="knobs lists the table";                       expect_pass python3 tools/czsign.py knobs

echo; echo "e2e: $PASS passed, $FAIL failed"; [ $FAIL -eq 0 ]

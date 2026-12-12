"""Check two source-bound profile facts in cf6185d2. No client execution or network."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile

WASM_SHA256 = 'bdb01c53285ef8b3cf8b70556845f896b289772119faecc5dd513df77a838959'
PROFILE = 2636

def confirm_profile(body):
    def hits(pattern):
        return sum(body[i:i + len(pattern)] == pattern for i in range(len(body)))
    if (hits(['end', 'local.get 5', 'i32.const 12', 'i32.ne', 'br_if 0']) != 1 or
        hits(['i32.const 1200', 'i32.ne', 'br_if 0']) != 2):
        raise ValueError('profile reader guard or paired inventory iteration bounds do not match')
    return {'function': PROFILE, 'version': 12, 'inventoryEntries': 1200}

def read_profile(path, wasm2wat):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != WASM_SHA256:
        raise ValueError('expected exact cf6185d2 WASM SHA-256')
    with tempfile.TemporaryFile() as wat:
        # Format emitted by WABT 1.0.39, no debug names or folded expressions.
        subprocess.run([wasm2wat, '--no-debug-names', '-'], input=data, stdout=wat, check=True)
        wat.seek(0)
        capture = False
        body = []
        for line in wat:
            if line.startswith(b'  ('):
                if capture:
                    break
                capture = line.startswith(f'  (func (;{PROFILE};) '.encode())
            elif capture:
                mnemonic = re.sub(rb'\s*\(;.*?;\)|\s*;;.*$', b'', line).strip()
                body.append(mnemonic.decode('ascii'))
        return confirm_profile(body)

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('wasm', type=Path)
    parser.add_argument('--wasm2wat', default='wasm2wat')
    args = parser.parse_args()
    try:
        print(json.dumps(read_profile(args.wasm, args.wasm2wat), sort_keys=True))
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f'{exc}\n')

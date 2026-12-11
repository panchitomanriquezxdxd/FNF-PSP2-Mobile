#!/usr/bin/env python3
"""Extrae los assets del ISO de PS2 (sin ELF) a una carpeta, con nombres en minuscula."""
import sys, os, io
try:
    import pycdlib
except ImportError:
    import subprocess
    subprocess.check_call([sys.executable, "-m", "pip", "install", "--break-system-packages", "-q", "pycdlib"])
    import pycdlib

def main(iso_path, out):
    iso = pycdlib.PyCdlib(); iso.open(iso_path)
    def walk(p):
        for c in iso.list_children(iso_path=p):
            n = c.file_identifier().decode()
            if n in ('.', '..'): continue
            full = p.rstrip('/') + '/' + n
            if c.is_dir():
                walk(full)
            else:
                rel = full.split(';')[0].lstrip('/').lower()
                if rel.endswith('.elf') or rel == 'system.cnf': continue
                dst = os.path.join(out, rel)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                b = io.BytesIO(); iso.get_file_from_iso_fp(b, iso_path=full)
                open(dst, 'wb').write(b.getvalue())
    walk('/')
    print("OK ->", out)

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])

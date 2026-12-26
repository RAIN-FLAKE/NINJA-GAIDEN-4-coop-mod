"""Pack the ng4mm manifest payload with portable forward-slash ZIP entry names."""
from pathlib import Path
import sys
import zipfile


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: pack_manifest_zip.py <package-dir> <out.zip>")
        return 2
    package = Path(sys.argv[1])
    out = Path(sys.argv[2])
    files = [p for p in package.rglob("*") if p.is_file()]
    if not any(p.name == "mod.json" for p in files):
        raise SystemExit("mod.json missing")
    out.unlink(missing_ok=True)
    with zipfile.ZipFile(out, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for p in sorted(files):
            archive.write(p, p.relative_to(package).as_posix())
    with zipfile.ZipFile(out) as archive:
        for info in archive.infolist():
            print(f"{info.file_size:9d}  {info.filename}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

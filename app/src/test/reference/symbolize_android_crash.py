"""Symbolicate local Android tombstone frames with a matching unstripped binary."""
import argparse
from pathlib import Path, PurePosixPath
import re
import subprocess


FRAME = re.compile(r"#\d+\s+pc\s+([0-9a-fA-F]+)\s+(\S+)")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tombstone", type=Path, help="Text from a tombstone or the Android crash log")
    parser.add_argument("symbolizer", type=Path, help="NDK llvm-addr2line executable")
    parser.add_argument("binary", type=Path, help="Unstripped binary from the crashing build")
    parser.add_argument("--module", help="Module filename in the tombstone, if it differs from the local filename")
    args = parser.parse_args()
    module = args.module or args.binary.name
    lines = args.tombstone.read_text(encoding="utf-8-sig").splitlines()
    addresses = {}
    for line in lines:
        match = FRAME.search(line)
        if match and PurePosixPath(match[2]).name == module:
            addresses.setdefault(match[1], None)
    if not addresses:
        parser.error(f"No frames found for {module}")
    for address in addresses:
        result = subprocess.run(
            [str(args.symbolizer), "--functions", "--demangle", "--inlines", "--exe",
             str(args.binary), f"0x{address}"],
            check=True, capture_output=True, text=True,
        )
        addresses[address] = result.stdout.rstrip()
    for line in lines:
        match = FRAME.search(line)
        if match and PurePosixPath(match[2]).name == module:
            print(line)
            print("\n".join(f"    {entry}" for entry in addresses[match[1]].splitlines()))


if __name__ == "__main__":
    main()


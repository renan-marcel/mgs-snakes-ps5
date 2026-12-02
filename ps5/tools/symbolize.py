"""PS5: name the addresses of a crash log with the title's link map.

    python -I ps5/tools/symbolize.py MAP ADDRESS... [--base HEX]
    python -I ps5/tools/symbolize.py MAP --log LAUNCH_LOG

MAP is the link map ps5/tools/link.sh writes (<build>/<target>.ps5link/link/title.map). An address is taken as
the map's (the title placed at its link address); --base subtracts where the title was put, when the log
names it (ps5_startup's "ps5::startup at" against the map's address of ps5::startup).
"""
import argparse
import bisect
import re
import sys


def load(map_path):
    """(address, name) of every symbol in an lld map, sorted."""
    symbols = []
    # "VMA LMA Size Align" then the rest: an output section, an input section (path:(section)) or a symbol
    row = re.compile(r"^\s*([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s+\d+\s+(.*)$")
    for line in open(map_path, encoding="utf-8", errors="replace"):
        m = row.match(line)
        if not m:
            continue
        address, size, name = int(m.group(1), 16), int(m.group(2), 16), m.group(3).strip()
        if address and name and not name.startswith((".", "<", "/", "(", "QUAD")) and ":(" not in name:
            symbols.append((address, size, name))
    symbols.sort()
    return symbols


def name_of(symbols, starts, address):
    i = bisect.bisect_right(starts, address) - 1
    if i < 0:
        return "?"
    start, size, name = symbols[i]
    return f"{name}+{address - start:#x}"


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("map")
    parser.add_argument("addresses", nargs="*")
    parser.add_argument("--log")
    parser.add_argument("--base", default="0")
    args = parser.parse_args()
    symbols = load(args.map)
    starts = [s[0] for s in symbols]
    base = int(args.base, 16)
    addresses = [int(a, 16) for a in args.addresses]
    if args.log:
        text = open(args.log, encoding="utf-8", errors="replace").read()
        addresses += [int(a, 16) for a in re.findall(r"^\s+(?:#\d+\s+)?(?:0x)?([0-9a-f]{5,16})\s*$", text, re.M)]
    for a in addresses:
        print(f"{a:#18x}  {name_of(symbols, starts, a - base)}")


if __name__ == "__main__":
    main()

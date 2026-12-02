"""PS5: read a title's logs from the console over FTP (ps5/platform/logfile.c writes them).

    python -I ps5/tools/fetch-log.py HOST TITLE_ID NAME             logs/NAME.txt, printed
    python -I ps5/tools/fetch-log.py HOST TITLE_ID --latest PREFIX  the newest logs/PREFIX_*.txt, printed
    python -I ps5/tools/fetch-log.py HOST TITLE_ID --all DIR        every file in logs/, copied into DIR
    python -I ps5/tools/fetch-log.py HOST TITLE_ID --list           the logs/ folder

A launch log that does not end with "exit() called" or the game's own last line ended in a crash or a
killed process; its last lines say how far the program got.
"""
import argparse
import io
import sys
from ftplib import FTP
from pathlib import Path


def names(ftp):
    lines = []
    ftp.retrlines("LIST", lines.append)
    out = []
    for line in lines:
        parts = line.split(None, 8)
        if len(parts) == 9 and not line.startswith("d"):
            out.append((parts[8], int(parts[4])))
    return out


def fetch(ftp, name):
    buffer = io.BytesIO()
    ftp.retrbinary(f"RETR {name}", buffer.write)
    return buffer.getvalue()


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("host")
    parser.add_argument("title_id")
    parser.add_argument("name", nargs="?")
    parser.add_argument("--latest", metavar="PREFIX")
    parser.add_argument("--all", metavar="DIR")
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--port", type=int, default=2121)
    args = parser.parse_args()
    with FTP() as ftp:
        ftp.connect(args.host, args.port, timeout=30)
        ftp.login()
        ftp.voidcmd("TYPE I")
        ftp.cwd(f"/data/homebrew/{args.title_id}/logs")
        files = names(ftp)
        if args.list:
            for name, size in sorted(files):
                print(f"{size:>10,}  {name}")
        elif args.all:
            out = Path(args.all)
            out.mkdir(parents=True, exist_ok=True)
            for name, size in files:
                (out / name).write_bytes(fetch(ftp, name))
                print(f"{out / name} ({size:,} bytes)")
        elif args.latest:
            matching = sorted(n for n, _ in files if n.startswith(args.latest + "_"))
            if not matching:
                sys.exit(f"no logs/{args.latest}_*.txt")
            print(f"== logs/{matching[-1]}", file=sys.stderr)
            sys.stdout.write(fetch(ftp, matching[-1]).decode("utf-8", "replace"))
        elif args.name:
            sys.stdout.write(fetch(ftp, f"{args.name}.txt").decode("utf-8", "replace"))
        else:
            parser.error("NAME, --latest, --all or --list")


if __name__ == "__main__":
    main()

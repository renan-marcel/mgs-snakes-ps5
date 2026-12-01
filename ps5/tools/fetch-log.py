"""PS5: print a title's log file from the console over FTP.

    python -I ps5/tools/fetch-log.py HOST TITLE_ID NAME [--port 2121]

Reads /data/homebrew/<TITLE_ID>/logs/<NAME>.txt (ps5/platform/logfile.c writes it there).
"""
import argparse
import io
import sys
from ftplib import FTP

parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
parser.add_argument("host")
parser.add_argument("title_id")
parser.add_argument("name")
parser.add_argument("--port", type=int, default=2121)
args = parser.parse_args()
buffer = io.BytesIO()
with FTP() as ftp:
    ftp.connect(args.host, args.port, timeout=30)
    ftp.login()
    ftp.retrbinary(f"RETR /data/homebrew/{args.title_id}/logs/{args.name}.txt", buffer.write)
sys.stdout.write(buffer.getvalue().decode("utf-8", "replace"))

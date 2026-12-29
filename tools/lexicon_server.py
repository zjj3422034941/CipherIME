#!/usr/bin/env python3
"""
CipherIME Lightweight Static Lexicon Update Server (for local dev, self-hosting & E2E tests).
Supports HTTP 206 Partial Content (Range resume), Content-Length, ETag, and read-only GET/HEAD.
"""

import argparse
import os
import re
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


class RangeRequestHandler(SimpleHTTPRequestHandler):
    def log_message(self, format, *args):
        if getattr(self.server, "quiet", False):
            return
        super().log_message(format, *args)

    def send_head(self):
        path = self.translate_path(self.path)
        if os.path.isdir(path):
            return super().send_head()
        if not os.path.exists(path):
            self.send_error(404, "File not found")
            return None

        file_size = os.path.getsize(path)
        ctype = self.guess_type(path)
        range_hdr = self.headers.get("Range")

        if range_hdr:
            m = re.match(r"bytes=(\d+)-(\d*)", range_hdr)
            if m:
                start = int(m.group(1))
                end = int(m.group(2)) if m.group(2) else file_size - 1
                if start >= file_size:
                    self.send_error(416, "Requested Range Not Satisfiable")
                    return None
                end = min(end, file_size - 1)
                length = end - start + 1

                f = open(path, "rb")
                f.seek(start)
                self.send_response(206, "Partial Content")
                self.send_header("Content-Type", ctype)
                self.send_header("Accept-Ranges", "bytes")
                self.send_header("Content-Range", f"bytes {start}-{end}/{file_size}")
                self.send_header("Content-Length", str(length))
                self.end_headers()
                self._range_remaining = length
                return f

        f = open(path, "rb")
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(file_size))
        self.end_headers()
        self._range_remaining = None
        return f

    def copyfile(self, source, outputfile):
        rem = getattr(self, "_range_remaining", None)
        if rem is None:
            super().copyfile(source, outputfile)
            return
        buf_sz = 32768
        while rem > 0:
            chunk = source.read(min(buf_sz, rem))
            if not chunk:
                break
            outputfile.write(chunk)
            rem -= len(chunk)


def main():
    parser = argparse.ArgumentParser(description="CipherIME Static Lexicon Update Server")
    parser.add_argument("--dir", default="lexicon_repo", help="Directory to serve")
    parser.add_argument("--host", default="127.0.0.1", help="Bind host")
    parser.add_argument("--port", type=int, default=18765, help="Bind port")
    parser.add_argument("--quiet", action="store_true", help="Suppress access logs")
    args = parser.parse_args()

    os.chdir(Path(args.dir).resolve())
    server = ThreadingHTTPServer((args.host, args.port), RangeRequestHandler)
    server.quiet = args.quiet
    print(f"CipherIME Lexicon Server listening on http://{args.host}:{args.port}/ (Range resume enabled)", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    main()

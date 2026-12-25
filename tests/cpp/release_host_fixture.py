"""A stand-in for GitHub on 127.0.0.1. Usage: release_host_fixture.py FOLDER

Each answer is FOLDER/<path with / as _>.json: {"status", "headers", "body" or "file", "stall"}.
The port is written to FOLDER/port and every request to FOLDER/requests.
"""

import http.server
import json
import pathlib
import sys
import time

FOLDER = pathlib.Path(sys.argv[1])


class Host(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        with (FOLDER / "requests").open("a") as log:
            log.write(self.path + "\n" + "".join(f"  {name}: {value}\n" for name, value in self.headers.items()))
        found = FOLDER / (self.path.strip("/").replace("/", "_") + ".json")
        answer = json.loads(found.read_text()) if found.exists() else {"status": 404, "body": "{}"}
        body = pathlib.Path(answer["file"]).read_bytes() if "file" in answer else answer.get("body", "").encode()
        self.send_response(answer.get("status", 200))
        for name, value in answer.get("headers", {}).items():
            self.send_header(name, value)
        if not answer.get("unsized"):
            self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.close_connection = True
        try:
            if answer.get("stall"):
                self.wfile.write(body[: len(body) // 2])
                self.wfile.flush()
                time.sleep(20)
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def log_message(self, *arguments):
        pass


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Host)
server.daemon_threads = True
(FOLDER / "port.new").write_text(str(server.server_address[1]))
(FOLDER / "port.new").rename(FOLDER / "port")
server.serve_forever()

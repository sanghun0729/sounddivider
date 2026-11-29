"""Read-only Sound Divider update feed hosted on the publisher's laptop."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import re
import shutil

STORE = Path(__file__).resolve().parent.parent / "updates"
PACKAGE = re.compile(r"/stable/([a-f0-9]{64})\.exe")
RELEASE = re.compile(r"/releases/(\d+\.\d+\.\d+)/(release\.json|sbom\.cdx\.json)",re.ASCII)


class Handler(BaseHTTPRequestHandler):
    def serve(self, with_body):
        try:
            if self.path == "/stable/manifest":
                path = STORE / "manifest"
                content_type = "text/plain"
            elif self.path == "/SoundDivider.exe":
                lines = (STORE / "manifest").read_text(encoding="ascii").splitlines()
                if len(lines) != 4 or not re.fullmatch(r"[a-f0-9]{64}", lines[2]):
                    raise FileNotFoundError
                path = STORE / (lines[2] + ".exe")
                content_type = "application/octet-stream"
            elif match := PACKAGE.fullmatch(self.path):
                path = STORE / (match[1] + ".exe")
                content_type = "application/octet-stream"
            elif match := RELEASE.fullmatch(self.path):
                path = STORE / "releases" / match[1] / match[2]
                content_type = "application/json"
            else:
                self.send_error(404)
                return
            with path.open("rb") as source:
                self.send_response(200)
                self.send_header("Content-Type", content_type)
                self.send_header("Content-Length", str(source.seek(0, 2)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                if with_body:
                    source.seek(0)
                    shutil.copyfileobj(source, self.wfile)
        except FileNotFoundError:
            self.send_error(404)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def do_GET(self):
        self.serve(True)

    def do_HEAD(self):
        self.serve(False)

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    with ThreadingHTTPServer(("0.0.0.0", 48721), Handler) as server:
        server.serve_forever()

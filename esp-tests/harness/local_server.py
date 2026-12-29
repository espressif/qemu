"""Local loopback HTTP and HTTPS servers for OpenETH networking tests."""

from __future__ import annotations

import datetime
import hashlib
import ipaddress
import ssl
import tempfile
import threading
import typing as t
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import NameOID

HELLO_BODY = b"ESP_QEMU_LOCAL_HTTP_OK\n"
LARGE_BODY = bytes((i * 31 + 17) & 0xFF for i in range(8192))
LARGE_SHA256 = hashlib.sha256(LARGE_BODY).hexdigest()


def _make_handler_class() -> type[BaseHTTPRequestHandler]:
    class _TestHandler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, format: str, *args: t.Any) -> None:  # noqa: A002
            pass

        def _send_bytes(self, status: int, body: bytes, content_type: str = "text/plain") -> None:
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self) -> None:  # noqa: N802
            if self.path == "/hello":
                self._send_bytes(200, HELLO_BODY)
            elif self.path == "/large":
                self._send_bytes(200, LARGE_BODY, "application/octet-stream")
            else:
                self._send_bytes(404, b"not found\n")

        def do_POST(self) -> None:  # noqa: N802
            length = int(self.headers.get("Content-Length", "0"))
            payload = self.rfile.read(length) if length > 0 else b""
            if self.path == "/echo":
                self._send_bytes(200, payload, "application/octet-stream")
            else:
                self._send_bytes(404, b"not found\n")

    return _TestHandler


def generate_test_tls_cert() -> tuple[bytes, bytes]:
    """Generate a self-signed ECDSA P-256 certificate valid for 10.0.2.2 and localhost."""
    key = ec.generate_private_key(ec.SECP256R1())
    subject = issuer = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "10.0.2.2")])
    # Broad validity window works whether the guest clock is at epoch 0 or host time.
    not_before = datetime.datetime(1970, 1, 1, tzinfo=datetime.timezone.utc)
    not_after = datetime.datetime(2099, 12, 31, tzinfo=datetime.timezone.utc)
    cert = (
        x509.CertificateBuilder()
        .subject_name(subject)
        .issuer_name(issuer)
        .public_key(key.public_key())
        .serial_number(x509.random_serial_number())
        .not_valid_before(not_before)
        .not_valid_after(not_after)
        .add_extension(x509.BasicConstraints(ca=True, path_length=None), critical=True)
        .add_extension(
            x509.SubjectAlternativeName(
                [
                    x509.IPAddress(ipaddress.IPv4Address("10.0.2.2")),
                    x509.IPAddress(ipaddress.IPv4Address("127.0.0.1")),
                    x509.DNSName("localhost"),
                ]
            ),
            critical=False,
        )
        .sign(key, hashes.SHA256())
    )
    cert_pem = cert.public_bytes(serialization.Encoding.PEM)
    key_pem = key.private_bytes(
        encoding=serialization.Encoding.PEM,
        format=serialization.PrivateFormat.PKCS8,
        encryption_algorithm=serialization.NoEncryption(),
    )
    return cert_pem, key_pem


class LocalHttpServer:
    """Loopback HTTP or HTTPS server running in a background thread."""

    def __init__(self, *, use_tls: bool = False) -> None:
        self.use_tls = use_tls
        self.cert_pem: bytes | None = None
        self._tmpdir: tempfile.TemporaryDirectory[str] | None = None
        self._server: ThreadingHTTPServer | None = None
        self._thread: threading.Thread | None = None

    @property
    def port(self) -> int:
        assert self._server is not None
        return int(self._server.server_address[1])

    def start(self) -> None:
        server = ThreadingHTTPServer(("127.0.0.1", 0), _make_handler_class())
        server.daemon_threads = True
        if self.use_tls:
            cert_pem, key_pem = generate_test_tls_cert()
            self.cert_pem = cert_pem
            self._tmpdir = tempfile.TemporaryDirectory(prefix="esp-tests-tls-")
            cert_file = Path(self._tmpdir.name) / "cert.pem"
            key_file = Path(self._tmpdir.name) / "key.pem"
            cert_file.write_bytes(cert_pem)
            key_file.write_bytes(key_pem)
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            ctx.load_cert_chain(certfile=str(cert_file), keyfile=str(key_file))
            server.socket = ctx.wrap_socket(server.socket, server_side=True)

        self._server = server
        self._thread = threading.Thread(target=server.serve_forever, daemon=True)
        self._thread.start()

    def stop(self) -> None:
        if self._server is not None:
            self._server.shutdown()
            self._server.server_close()
            self._server = None
        if self._thread is not None:
            self._thread.join(timeout=5.0)
            self._thread = None
        if self._tmpdir is not None:
            self._tmpdir.cleanup()
            self._tmpdir = None

    def __enter__(self) -> LocalHttpServer:
        self.start()
        return self

    def __exit__(self, *_exc: object) -> None:
        self.stop()

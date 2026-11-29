#!/usr/bin/env python3
"""Minimal local HTTP server for ProtoPirates WASM with proper .wasm MIME type."""
import argparse
import http.server
import os
import socketserver


class ProtoHandler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {
        **http.server.SimpleHTTPRequestHandler.extensions_map,
        ".wasm": "application/wasm",
        ".js": "application/javascript",
        ".mjs": "application/javascript",
        ".css": "text/css",
        ".html": "text/html; charset=utf-8",
        ".json": "application/json",
    }

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()


import socket
import threading


class DualStackV6Server(socketserver.ThreadingTCPServer):
    address_family = socket.AF_INET6
    allow_reuse_address = True


class IPv4Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True


def main():
    parser = argparse.ArgumentParser(description="Serve ProtoPirates WebAssembly build")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument(
        "--dir",
        default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "dist"),
    )
    args = parser.parse_args()

    handler = lambda *hargs, **kwargs: ProtoHandler(*hargs, directory=args.dir, **kwargs)
    servers = []

    try:
        v4 = IPv4Server(("127.0.0.1", args.port), handler)
        servers.append(v4)
    except OSError as e:
        print(f"IPv4 bind warning on 127.0.0.1:{args.port}: {e}", flush=True)

    try:
        v6 = DualStackV6Server(("::1", args.port), handler)
        servers.append(v6)
    except OSError as e:
        print(f"IPv6 bind note on ::1:{args.port}: {e}", flush=True)

    if not servers:
        raise RuntimeError(f"Could not bind port {args.port} on IPv4 or IPv6")

    print(f"Serving {args.dir} at http://localhost:{args.port}", flush=True)
    threads = []
    for srv in servers[1:]:
        t = threading.Thread(target=srv.serve_forever, daemon=True)
        t.start()
        threads.append(t)
    try:
        servers[0].serve_forever()
    finally:
        for srv in servers:
            srv.shutdown()
            srv.server_close()


if __name__ == "__main__":
    main()

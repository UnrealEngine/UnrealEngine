#!/usr/bin/env python3

# It's python3 -m http.server PORT for a CORS world

from http.server import HTTPServer, SimpleHTTPRequestHandler
import argparse
import sys
import ssl
import socketserver
import threading
import http.server
import os
from pathlib import Path

ENGINE_DIR = ''
PROJECT_DIR = ''

class CORSRequestHandler(SimpleHTTPRequestHandler):
    def send_file(self, file_path):
      # Simple handler for serving source
      # files. 
      try:
          with open(file_path, 'rb') as f:
              self.send_response(200)
              self.send_header('Content-type', self.guess_type(file_path))
              self.send_header('Content-Length', str(os.path.getsize(file_path)))
              self.end_headers()
              self.wfile.write(f.read())
      except IOError as e:
          self.send_error(404, f"File IO error: {e}")
    
    def end_headers(self):
      self.send_header('Access-Control-Allow-Origin', '*')
      self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
      self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
      self.send_header('Cross-Origin-Resource-Policy', 'cross-origin')
      self.send_header('Cache-Control', 'no-cache, no-store, must-revalidate')
      return super(CORSRequestHandler, self).end_headers()

    def do_OPTIONS(self):
        self.send_response(200)
        self.end_headers()

    def do_HEAD(self):
        self.send_response(200)
        self.end_headers()
        
    def do_GET(self):
        requested_path = self.path
        requested_path = requested_path.split("?")[0]
        engine_file = Path(ENGINE_DIR + requested_path)
        project_src_file = Path(PROJECT_DIR + requested_path)
        
        # See if we need to serve a file 
        # from Engine or Project source 
        if os.path.exists(engine_file):
          self.send_file(engine_file)
          return
        
        if os.path.exists(project_src_file):
          self.send_file(project_src_file)
          return
        
        # Use default handler to serve static
        # files in server root. 
        super().do_GET()
        

# Register WASM Mime type
CORSRequestHandler.extensions_map['.wasm'] = 'application/wasm'

# Allows the server to serve multiple requests at once.        
class ThreadedHTTPServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    pass

def parse_args():
    parser = argparse.ArgumentParser("UE WASM Server", usage='python wasmserver.py --engine <dir>', description="Simple HTTP server for UE WASM")
    parser.add_argument("--engine", required=False, default="", help="Engine Root Directory")
    parser.add_argument("--project", required=False, default="", help="Project Root Directory")
    parser.add_argument("--host", required=False, default="0.0.0.0", help="Host IP (Default 0.0.0.0)")
    parser.add_argument("--port", required=False, default=8000, help="Port (Default 8000)")
    return parser.parse_args()


if __name__ == "__main__":
    args = parse_args()
    host = args.host
    port = args.port
    ENGINE_DIR = args.engine
    PROJECT_DIR = args.project

    # Start threaded HTTP server with custom 
    # HTTP Request handler. 
    with ThreadedHTTPServer((host, port), CORSRequestHandler) as httpd:
        print(f"Serving at {host}:{port}")
        httpd.serve_forever()

# SSL Setup
#context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
#context.load_cert_chain(certfile='D:/cert.pem', keyfile='D:/key.pem')
#context.check_hostname = False
#httpd.socket = context.wrap_socket(httpd.socket, server_side=True)
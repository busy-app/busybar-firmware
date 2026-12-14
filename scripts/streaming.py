#!/usr/bin/env python3

import base64
import pygame
import requests
import socket
import time
from flipper.app import App

REQUEST_PREFIX = b"GET /api/screen?display="


class Main(App):

    def init(self):
        self.parser.add_argument(
            "display", help="Required display", choices=["front", "back"]
        )
        self.parser.add_argument(
            "--ip", help="BUSY Bar IP address", required=False, default="10.0.4.20"
        )
        self.parser.add_argument(
            "--timeout",
            help="HTTP request timeout in seconds",
            default=5,
            type=int,
            required=False,
        )
        self.parser.add_argument(
            "--fps",
            help="Screen polling rate in frames per second",
            default=30,
            type=int,
            required=False,
        )
        self.parser.add_argument(
            "--token",
            help="API access token (not needed over USB)",
            required=False,
            default=None,
        )
        self.parser.add_argument(
            "--draw-grid",
            help="Draw a pixel grid over the picture",
            action="store_true",
            required=False,
        )
        self.parser.set_defaults(func=self.main)

    @staticmethod
    def back_convert_b4_to_b8(data):
        i = 0
        j = 0
        b8_bytes = bytearray(len(data) * 2)
        while i < len(data):
            px1 = data[i] & 0x0F
            px2 = (data[i] >> 4) & 0x0F
            b8_bytes[j] = px1
            b8_bytes[j + 1] = px2
            i += 1
            j += 2
        return b8_bytes

    @staticmethod
    def manual_rescale(value, original_min, original_max, new_min, new_max):
        return ((value - original_min) / (original_max - original_min)) * (
            new_max - new_min
        ) + new_min

    @staticmethod
    def back_color_palette_generate():
        palette = list()
        for x in range(0, 16):
            value = Main.manual_rescale(x, 0, 16, 0, 255)
            palette.append((value, value, value))
        return palette

    def prepare_screen(self, display_index):
        if display_index == 0:
            self.original_width = 72
            self.original_height = 16
            self.scale = 20
            self.image_mode = "BGR"
            self.frame_size = 72 * 16 * 3
        else:
            self.original_width = 160
            self.original_height = 80
            self.scale = 10
            self.back_color_palette = Main.back_color_palette_generate()
            self.image_mode = "P"
            self.frame_size = 160 * 80 // 2
        window_size = self.window_size or (
            self.original_width * self.scale,
            self.original_height * self.scale,
        )
        self.resize_screen(*window_size)

    def resize_screen(self, width, height):
        self.scale = max(
            1, min(width / self.original_width, height / self.original_height)
        )
        self.size = self.width, self.height = (
            round(self.original_width * self.scale),
            round(self.original_height * self.scale),
        )
        self.grid_x = [
            min(x * self.width // self.original_width, self.width - 1)
            for x in range(self.original_width + 1)
        ]
        self.grid_y = [
            min(y * self.height // self.original_height, self.height - 1)
            for y in range(self.original_height + 1)
        ]
        self._window_surf = pygame.display.set_mode(
            (width, height), pygame.HWSURFACE | pygame.DOUBLEBUF | pygame.RESIZABLE
        )
        left = max(0, (width - self.width) // 2)
        top = max(0, (height - self.height) // 2)
        self._display_surf = self._window_surf.subsurface(
            pygame.Rect((left, top), (min(width, self.width), min(height, self.height)))
        )

    def switch_display(self, display_index):
        self.prepare_screen(display_index)
        self.data = b""
        self.display_index = display_index
        self.new_display_index = display_index

    def on_init(self):
        pygame.init()
        self.window_size = None
        self.http_address = tuple((self.args.ip.split(":") + ["80"])[:2])
        self.sock = None
        self.session = requests.Session()
        self.session.trust_env = False
        if self.args.token:
            self.session.headers["X-API-Token"] = self.args.token
        if self.args.display == "front":
            self.switch_display(0)
        else:
            self.switch_display(1)

    def request_tail(self):
        token = f"X-API-Token: {self.args.token}\r\n" if self.args.token else ""
        return f"{self.display_index} HTTP/1.1\r\nHost: {self.args.ip}\r\n{token}\r\n".encode()

    def http_connect(self):
        self.sock = socket.create_connection(self.http_address, self.args.timeout)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.http_buffer = b""
        self.request_sent = 0

    def http_receive(self):
        data = self.sock.recv(65536)
        if not data:
            raise ConnectionError("closed by device")
        self.http_buffer += data

    def http_nudge(self):
        if self.request_sent < len(REQUEST_PREFIX):
            self.sock.sendall(REQUEST_PREFIX[self.request_sent : self.request_sent + 1])
            self.request_sent += 1

    def get_frame(self):
        try:
            if self.sock is None:
                self.http_connect()
            self.sock.sendall(REQUEST_PREFIX[self.request_sent :] + self.request_tail())
            self.request_sent = 0
            head, separator, body = self.http_buffer.partition(b"\r\n\r\n")
            while not separator:
                self.http_receive()
                head, separator, body = self.http_buffer.partition(b"\r\n\r\n")
            length = 0
            for line in head.split(b"\r\n"):
                if line.lower().startswith(b"content-length:"):
                    length = int(line.split(b":", 1)[1])
            while len(body) < length:
                self.http_nudge()
                self.http_receive()
                head, separator, body = self.http_buffer.partition(b"\r\n\r\n")
            self.http_buffer = body[length:]
            status = int(head.split(b" ", 2)[1])
            if status != 200:
                raise ValueError(
                    f"HTTP {status}: {body[:length].decode(errors='replace').strip()}"
                )
            frame = base64.b64decode(body[:length])
            if len(frame) != self.frame_size:
                raise ValueError(
                    f"unexpected frame size {len(frame)}, expected {self.frame_size}"
                )
        except (OSError, ValueError, IndexError) as ex:
            self.logger.warning(f"Unable to get frame, skip: {ex}")
            self.sock = None
        else:
            if self.display_index == 0:
                self.data = frame
            else:
                self.data = self.back_convert_b4_to_b8(frame)
            self.logger.debug(f"Frame: {len(frame)} bytes")

    def send_key(self, key):
        try:
            response = self.session.post(
                f"http://{self.args.ip}/api/input",
                params={"key": key},
                data="",
                timeout=self.args.timeout,
            )
            response.raise_for_status()
        except requests.RequestException as ex:
            self.logger.warning(f"Unable to send key {key}: {ex}")

    def on_loop(self):
        if self.new_display_index != self.display_index:
            self.switch_display(self.new_display_index)

        self.get_frame()

    def on_event(self, event):
        if event.type == pygame.QUIT:
            self._running = False
        if event.type == pygame.WINDOWRESIZED:
            self.window_size = event.x, event.y
            self.resize_screen(event.x, event.y)
        if event.type == pygame.KEYDOWN:
            if event.key == pygame.K_SPACE:
                self.new_display_index = self.new_display_index ^ 1
            else:
                keyboard_mapping = {
                    pygame.K_BACKSPACE: "back",
                    pygame.K_UP: "up",
                    pygame.K_LEFT: "up",
                    pygame.K_DOWN: "down",
                    pygame.K_RIGHT: "down",
                    pygame.K_RETURN: "ok",
                    pygame.K_BACKSLASH: "start",
                    pygame.K_q: "busy",
                    pygame.K_w: "custom",
                    pygame.K_e: "off",
                    pygame.K_r: "apps",
                    pygame.K_t: "settings",
                }
                if bsb_key := keyboard_mapping.get(event.key):
                    self.send_key(bsb_key)

    def on_render(self):
        if len(self.data) > 0:
            if self._window_surf.get_size() != self.size:
                self._window_surf.fill((0, 0, 0))

            surf = pygame.image.frombuffer(
                self.data, [self.original_width, self.original_height], self.image_mode
            )

            if self.display_index == 1:
                surf.set_palette(self.back_color_palette)

            surf = pygame.transform.scale(surf, self.size)
            self._display_surf.blit(surf, [0, 0])

            # Draw pixel grid for back display
            if self.args.draw_grid and self.display_index == 0:
                grid_color = (100, 100, 100)
                # Draw vertical lines
                for x in self.grid_x:
                    pygame.draw.line(
                        self._display_surf, grid_color, (x, 0), (x, self.height)
                    )
                # Draw horizontal lines
                for y in self.grid_y:
                    pygame.draw.line(
                        self._display_surf, grid_color, (0, y), (self.width, y)
                    )

            if self.args.draw_grid and self.display_index == 1:
                grid_color = (100, 100, 100)
                # Draw vertical lines
                for x in self.grid_x:
                    pygame.draw.line(
                        self._display_surf, grid_color, (x, 0), (x, self.height)
                    )
                # Draw horizontal lines
                for y in self.grid_y:
                    pygame.draw.line(
                        self._display_surf, grid_color, (0, y), (self.width, y)
                    )

            pygame.display.flip()

    def on_cleanup(self):
        pygame.quit()

    def main(self):
        self.on_init()
        self.get_frame()
        self._running = len(self.data) > 0
        result = 0 if self._running else 1
        frame_period = 1 / self.args.fps if self.args.fps > 0 else 0
        next_frame_time = time.monotonic()
        while self._running:
            for event in pygame.event.get():
                self.on_event(event)
            self.on_loop()
            self.on_render()
            next_frame_time = max(next_frame_time + frame_period, time.monotonic())
            time.sleep(max(0, next_frame_time - time.monotonic()))
        self.on_cleanup()
        return result


if __name__ == "__main__":
    Main()()

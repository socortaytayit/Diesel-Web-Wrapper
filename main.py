"""
SOCOR Diesel Monitoring System — Desktop Client
=================================================
Native Windows desktop shell for the existing SOCOR Diesel Monitoring
FastAPI web application.

What it does
------------
- Starts the existing FastAPI backend (app.py) only when local backend files exist.
- Client-only PCs can connect to a remote Diesel server without app.py.
- Opens the Diesel web UI in its own desktop window using WebView2.
- Keeps the live SQLite database in ./data beside the executable/script.
- Provides a system tray icon with Open, Refresh, and Quit.
- Closing the main window hides it to the tray instead of stopping the app.
- Prevents multiple copies from running on Windows.
- Does NOT create a floating/right-edge side panel or toggle.

Server/standalone installation files:
    main.py
    app.py
    static/
        index.html
        styles.css
        app.js
    data/                       # server/standalone live DB folder

Client installation:
    Only the compiled desktop app is required. On first launch it asks for
    the IP/address of the PC hosting the Diesel server.
    icon.ico                    # optional

Python packages used by this desktop wrapper:
    PySide6
    qtpy
    qtwebview2
    uvicorn

The existing Diesel app requirements are still required as well.
"""

from __future__ import annotations

import os
import sys
import socket
import threading
import json
import time
from pathlib import Path

# ---------------------------------------------------------------------------
# Paths / persistent data
# ---------------------------------------------------------------------------

APP_NAME = "SOCOR Diesel Monitoring"
APP_VERSION = "1.5.2"
# The backend must listen on all LAN interfaces when this app is used on the
# server PC. The server PC itself still navigates through 127.0.0.1.
BIND_HOST = "0.0.0.0"
LOCAL_HOST = "127.0.0.1"
PORT = 8002
DEFAULT_SERVER_URL = f"http://{LOCAL_HOST}:{PORT}"
INSTANCE_COMMAND_HOST = "127.0.0.1"
INSTANCE_COMMAND_PORT = 49382


def _runtime_dir() -> Path:
    """Directory where persistent app files should live.

    PyInstaller one-file extracts bundled resources to sys._MEIPASS, but the
    user's database must NOT live there because that folder is temporary.
    Persist data beside the actual executable instead.
    """
    if getattr(sys, "frozen", False):
        return Path(sys.executable).resolve().parent
    return Path(__file__).resolve().parent


RUNTIME_DIR = _runtime_dir()
DATA_DIR = RUNTIME_DIR / "data"
DATA_DIR.mkdir(parents=True, exist_ok=True)

# Keep desktop-client settings outside the install directory so reinstalling or
# updating the onedir package does not wipe the saved server address.
_LOCALAPPDATA = Path(os.environ.get("LOCALAPPDATA", Path.home() / "AppData" / "Local"))
CONFIG_DIR = _LOCALAPPDATA / "SOCOR" / "Diesel Monitoring System"
CONFIG_DIR.mkdir(parents=True, exist_ok=True)
CONFIG_FILE = CONFIG_DIR / "desktop_config.json"


def local_backend_available() -> bool:
    """True only when this installation can run the Diesel backend locally.

    A client-only PC may have just the compiled desktop EXE. In that case the
    app must connect to the LAN server and must never try to import app.py.
    """
    return (RUNTIME_DIR / "app.py").is_file() and (RUNTIME_DIR / "static" / "index.html").is_file()


def normalize_server_url(text: str) -> str:
    text = (text or "").strip().rstrip("/")
    if not text:
        return DEFAULT_SERVER_URL
    if not text.startswith(("http://", "https://")):
        text = "http://" + text
    return text


def load_server_url() -> str:
    try:
        if CONFIG_FILE.exists():
            data = json.loads(CONFIG_FILE.read_text(encoding="utf-8"))
            return normalize_server_url(data.get("server_url", DEFAULT_SERVER_URL))
    except Exception:
        pass
    return DEFAULT_SERVER_URL


def save_server_url(url: str) -> None:
    CONFIG_FILE.write_text(
        json.dumps({"server_url": normalize_server_url(url)}, indent=2),
        encoding="utf-8",
    )


def is_local_server_url(url: str) -> bool:
    try:
        from urllib.parse import urlparse
        parsed = urlparse(normalize_server_url(url))
        return parsed.hostname in {"127.0.0.1", "localhost", "::1"} and (parsed.port or 80) == PORT
    except Exception:
        return False

# app.py reads this variable at import time. Setting it before importing the
# backend guarantees compiled builds continue using the real/live database
# beside the EXE instead of a temporary PyInstaller extraction directory.
os.environ["DIESEL_DATA_DIR"] = str(DATA_DIR)

# ---------------------------------------------------------------------------
# Qt imports
# ---------------------------------------------------------------------------

from PySide6.QtCore import Qt, QTimer, Signal, QObject
from PySide6.QtGui import QAction, QColor, QIcon, QPainter, QPixmap
from PySide6.QtWidgets import (
    QApplication,
    QMainWindow,
    QMenu,
    QMessageBox,
    QSystemTrayIcon,
    QToolBar,
    QInputDialog,
    QLabel,
)

# IMPORTANT: qtwebview2 is built on QtPy. Importing a QtPy symbol only AFTER
# PySide6 is already loaded forces QtPy to bind to the same PySide6 backend.
# Without this safeguard, a PC that also has PyQt6 installed can end up with
# PySide6 QApplication + PyQt6/QtPy WebView objects in the same process, which
# commonly presents as a blank WebView with no obvious crash. This is the same
# compatibility pattern used by the working SOCOR Helpdesk desktop client.
from qtpy.QtCore import Slot as _qtpy_Slot  # noqa: F401
from qtwebview2 import QtWebView2Widget, DictJsBridge


# ---------------------------------------------------------------------------
# Optional icon
# ---------------------------------------------------------------------------


def make_icon() -> QIcon:
    icon_path = RUNTIME_DIR / "icon.ico"
    if icon_path.exists():
        return QIcon(str(icon_path))

    # Small generated fallback so the app still has an icon without icon.ico.
    pix = QPixmap(64, 64)
    pix.fill(Qt.GlobalColor.transparent)
    painter = QPainter(pix)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    painter.setBrush(QColor("#6f1833"))
    painter.setPen(Qt.PenStyle.NoPen)
    painter.drawRoundedRect(4, 4, 56, 56, 14, 14)
    painter.setPen(QColor("#ffffff"))
    font = painter.font()
    font.setBold(True)
    font.setPointSize(22)
    painter.setFont(font)
    painter.drawText(pix.rect(), Qt.AlignmentFlag.AlignCenter, "D")
    painter.end()
    return QIcon(pix)


# ---------------------------------------------------------------------------
# Single-instance protection (Windows)
# ---------------------------------------------------------------------------

_MUTEX_HANDLE = None


def acquire_single_instance_lock() -> bool:
    global _MUTEX_HANDLE

    if os.name != "nt":
        return True

    try:
        import ctypes
        from ctypes import wintypes

        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        create_mutex = kernel32.CreateMutexW
        create_mutex.argtypes = (wintypes.LPVOID, wintypes.BOOL, wintypes.LPCWSTR)
        create_mutex.restype = wintypes.HANDLE

        ERROR_ALREADY_EXISTS = 183
        mutex_name = r"Local\SOCORDieselMonitoringDesktop"
        ctypes.set_last_error(0)
        handle = create_mutex(None, False, mutex_name)
        error = ctypes.get_last_error()

        if not handle:
            # Fail open rather than making the program unusable because of a
            # Windows policy/security problem.
            return True

        _MUTEX_HANDLE = handle
        return error != ERROR_ALREADY_EXISTS
    except Exception:
        return True


def notify_existing_instance(command: str = "SHOW") -> bool:
    """Ask the already-running desktop instance to act, then return True.

    The named Windows mutex prevents a second real app instance. A tiny
    localhost command channel lets the second shortcut launch restore the
    existing window instead of merely showing an "already running" dialog.
    """
    try:
        with socket.create_connection(
            (INSTANCE_COMMAND_HOST, INSTANCE_COMMAND_PORT), timeout=1.2
        ) as sock:
            sock.sendall((command.strip().upper() + "\n").encode("utf-8"))
        return True
    except OSError:
        return False


class InstanceCommandBridge(QObject):
    command_received = Signal(str)


class InstanceCommandServer:
    """Local-only command listener for SHOW / REFRESH requests."""

    def __init__(self, bridge: InstanceCommandBridge):
        self.bridge = bridge
        self._stop = threading.Event()
        self._listener = None
        self._thread = threading.Thread(
            target=self._run, name="socor-diesel-instance-command", daemon=True
        )

    def start(self) -> None:
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        try:
            if self._listener is not None:
                self._listener.close()
        except OSError:
            pass

    def _run(self) -> None:
        try:
            listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            listener.bind((INSTANCE_COMMAND_HOST, INSTANCE_COMMAND_PORT))
            listener.listen(4)
            listener.settimeout(0.75)
            self._listener = listener
        except OSError:
            return

        while not self._stop.is_set():
            try:
                conn, _ = listener.accept()
            except socket.timeout:
                continue
            except OSError:
                break

            try:
                with conn:
                    data = conn.recv(128).decode("utf-8", errors="ignore").strip().upper()
                if data:
                    # Qt signals are safe to emit from this worker thread; the
                    # connected window slot executes on the GUI thread.
                    self.bridge.command_received.emit(data)
            except Exception:
                pass

        try:
            listener.close()
        except OSError:
            pass


# ---------------------------------------------------------------------------
# FastAPI / Uvicorn backend
# ---------------------------------------------------------------------------

class BackendController:
    def __init__(self) -> None:
        self.server = None
        self.thread: threading.Thread | None = None
        self.error: BaseException | None = None

    def start(self) -> None:
        if self.thread and self.thread.is_alive():
            return

        self.thread = threading.Thread(
            target=self._run,
            name="socor-diesel-fastapi",
            daemon=True,
        )
        self.thread.start()

    def _run(self) -> None:
        try:
            import uvicorn
            import importlib.util

            # In a PyInstaller EXE, an external app.py beside the executable is
            # not guaranteed to be on sys.path. Load that exact file explicitly
            # instead of using `from app import app`, which can raise
            # "No module named app" on another PC even when app.py exists.
            app_file = RUNTIME_DIR / "app.py"
            if not app_file.is_file():
                raise RuntimeError(
                    "Local Diesel backend is unavailable because app.py was not found "
                    f"beside the application: {app_file}"
                )

            runtime_path = str(RUNTIME_DIR)
            if runtime_path not in sys.path:
                sys.path.insert(0, runtime_path)

            spec = importlib.util.spec_from_file_location("socor_diesel_backend", app_file)
            if spec is None or spec.loader is None:
                raise RuntimeError(f"Could not load the local Diesel backend from {app_file}")

            backend_module = importlib.util.module_from_spec(spec)
            sys.modules[spec.name] = backend_module
            spec.loader.exec_module(backend_module)

            fastapi_app = getattr(backend_module, "app", None)
            if fastapi_app is None:
                raise RuntimeError("app.py loaded, but it does not expose a FastAPI variable named 'app'.")

            config = uvicorn.Config(
                fastapi_app,
                host=BIND_HOST,
                port=PORT,
                log_level="warning",
                access_log=False,
            )
            self.server = uvicorn.Server(config)
            self.server.install_signal_handlers = lambda: None
            self.server.run()
        except BaseException as exc:  # surfaced in the UI startup check
            self.error = exc

    def stop(self) -> None:
        if self.server is not None:
            self.server.should_exit = True


def server_reachable(server_url: str = DEFAULT_SERVER_URL, timeout: float = 0.8) -> bool:
    try:
        from urllib.parse import urlparse
        parsed = urlparse(normalize_server_url(server_url))
        host = parsed.hostname or LOCAL_HOST
        port = parsed.port or (443 if parsed.scheme == "https" else 80)
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except OSError:
        return False


def frontend_reachable(server_url: str, timeout: float = 3.0) -> tuple[bool, str]:
    """Verify that the Diesel HTML frontend is actually available over HTTP.

    A successful TCP connection is not enough: Windows Firewall, a reverse
    proxy, or a server bound only to localhost can still leave WebView2 with a
    blank/error page. This performs the same HTTP request a browser needs.
    """
    try:
        import requests
        base = normalize_server_url(server_url)
        response = requests.get(base + "/", timeout=timeout, allow_redirects=True)
        ctype = (response.headers.get("content-type") or "").lower()
        if response.status_code == 200 and ("text/html" in ctype or "<html" in response.text[:500].lower()):
            return True, base + "/"
        return False, f"HTTP {response.status_code} at {response.url}"
    except Exception as exc:
        return False, str(exc)


def wait_for_frontend(server_url: str, timeout: float = 12.0) -> tuple[bool, str]:
    deadline = time.monotonic() + timeout
    last = "No response"
    while time.monotonic() < deadline:
        ok, detail = frontend_reachable(server_url, timeout=1.5)
        if ok:
            return True, detail
        last = detail
        time.sleep(0.45)
    return False, last


def wait_for_server(controller: BackendController, timeout: float = 20.0) -> bool:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if controller.error is not None:
            return False
        if server_reachable(DEFAULT_SERVER_URL):
            return True
        time.sleep(0.12)
    return False


# ---------------------------------------------------------------------------
# WebView2 adapter
# ---------------------------------------------------------------------------

class DieselWebView(QtWebView2Widget):
    """Thin WebView2 adapter patterned after the working SOCOR Helpdesk app.

    The most reliable qtwebview2 path is constructing the widget with url=
    already supplied. Later navigation first tries native methods exposed by
    the installed qtwebview2 build and recreates the widget only as a fallback.
    """

    load_ready = Signal()

    def __init__(self, url: str = "", parent=None, js_bridge=None):
        self._js_bridge = js_bridge if js_bridge is not None else DictJsBridge()
        self._parent_ref = parent
        self._current_url = url
        super().__init__(parent=parent, url=url, js_apis=self._js_bridge)
        try:
            self.bridge.domContentLoaded.connect(self.load_ready.emit)
        except AttributeError:
            pass

    def setUrl(self, url: str):
        self._current_url = url
        for method_name in ("load_url", "navigate", "load"):
            method = getattr(self, method_name, None)
            if callable(method):
                method(url)
                return self
        return self._recreate_at(url)

    def navigate(self, url: str):
        return self.setUrl(url)

    def _recreate_at(self, url: str):
        parent_widget = self.parentWidget()
        new_view = DieselWebView(url=url, js_bridge=self._js_bridge, parent=parent_widget)
        if parent_widget is not None:
            layout = parent_widget.layout()
            if layout is not None:
                layout.replaceWidget(self, new_view)
            elif hasattr(parent_widget, "setCentralWidget"):
                parent_widget.setCentralWidget(new_view)

            if getattr(parent_widget, "web", None) is self:
                parent_widget.web = new_view

        self.setParent(None)
        self.deleteLater()
        return new_view

    def reload(self):
        # Prefer a real WebView refresh. This keeps localStorage/cookies and
        # avoids destroying/recreating the browser on every ordinary refresh.
        for method_name in ("reload_page", "refresh", "reload_url"):
            method = getattr(self, method_name, None)
            if callable(method):
                method()
                return self
        if self._current_url:
            return self.setUrl(self._current_url)
        return self

    def _find_core_webview2(self):
        """Best-effort access to the underlying Microsoft CoreWebView2 object.

        qtwebview2 versions expose their native control under slightly
        different attribute names. Keep this defensive so the same build works
        with the package version already proven by the SOCOR Helpdesk app.
        """
        candidates = [self]
        for name in (
            "webview", "web_view", "webview2", "browser", "control",
            "webView", "webView2", "_webview", "_webview2"
        ):
            obj = getattr(self, name, None)
            if obj is not None and obj not in candidates:
                candidates.append(obj)

        for obj in list(candidates):
            core = getattr(obj, "CoreWebView2", None)
            if core is not None:
                return core
            inner = getattr(obj, "WebView", None) or getattr(obj, "Control", None)
            if inner is not None:
                core = getattr(inner, "CoreWebView2", None)
                if core is not None:
                    return core
        return None

    @staticmethod
    def _cache_busted_url(url: str) -> str:
        from urllib.parse import urlsplit, urlunsplit, parse_qsl, urlencode
        parts = urlsplit(url or "")
        query = [(k, v) for k, v in parse_qsl(parts.query, keep_blank_values=True)
                 if k != "_desktop_force_refresh"]
        query.append(("_desktop_force_refresh", str(int(time.time() * 1000))))
        return urlunsplit((parts.scheme, parts.netloc, parts.path or "/",
                           urlencode(query), parts.fragment))

    def hard_refresh(self):
        """Force a server refresh instead of trusting the local browser cache.

        First try WebView2's Chromium DevTools cache controls. If the installed
        qtwebview2 package does not expose CoreWebView2 directly, fall back to
        a unique server URL so the HTML document must be requested again.
        localStorage/cookies remain intact because the origin is unchanged.
        """
        core = self._find_core_webview2()
        if core is not None:
            try:
                call = getattr(core, "CallDevToolsProtocolMethodAsync", None)
                if callable(call):
                    call("Network.enable", "{}")
                    call("Network.setCacheDisabled", '{"cacheDisabled":true}')
                    call("Network.clearBrowserCache", "{}")
                    reload_method = getattr(core, "Reload", None)
                    if callable(reload_method):
                        reload_method()
                    else:
                        self.setUrl(self._cache_busted_url(self._current_url))

                    def restore_cache():
                        try:
                            call("Network.setCacheDisabled", '{"cacheDisabled":false}')
                        except Exception:
                            pass

                    QTimer.singleShot(1800, restore_cache)
                    return self
            except Exception:
                pass

        # Fallback that works even when qtwebview2 hides CoreWebView2. Also
        # clear CacheStorage/service workers when the page exposes them, then
        # navigate with a unique query value to force a fresh document request.
        try:
            self.evaluate_js(
                "(async()=>{"
                "try{if(window.caches){for(const k of await caches.keys())await caches.delete(k);}}catch(e){}"
                "try{if(navigator.serviceWorker){for(const r of await navigator.serviceWorker.getRegistrations())await r.unregister();}}catch(e){}"
                "return true;})()"
            )
        except Exception:
            pass

        target = self._cache_busted_url(self._current_url)
        return self.setUrl(target)


# ---------------------------------------------------------------------------
# Main desktop window
# ---------------------------------------------------------------------------

class MainWindow(QMainWindow):
    def __init__(self, icon: QIcon, server_url: str):
        super().__init__()
        self._really_quit = False
        self.server_url = normalize_server_url(server_url)

        self.setWindowTitle(f"{APP_NAME} v{APP_VERSION}")
        self.setWindowIcon(icon)
        self.resize(1440, 900)
        self.setMinimumSize(1024, 650)

        self.web = DieselWebView(self.server_url + "/", self)
        self.setCentralWidget(self.web)

        # Small fixed top toolbar — intentionally no right-side/edge panel.
        toolbar = QToolBar("Navigation", self)
        toolbar.setMovable(False)
        toolbar.setFloatable(False)
        toolbar.setToolButtonStyle(Qt.ToolButtonStyle.ToolButtonTextBesideIcon)
        self.addToolBar(Qt.ToolBarArea.TopToolBarArea, toolbar)

        refresh_action = QAction("↻  Refresh", self)
        refresh_action.setToolTip("Force refresh from the Diesel server (bypass browser cache)")
        refresh_action.triggered.connect(self.refresh)
        toolbar.addAction(refresh_action)

        server_action = QAction("⚙  Server / IP", self)
        server_action.setToolTip("Change the Diesel server IP address")
        server_action.triggered.connect(self.edit_server_ip)
        toolbar.addAction(server_action)

        toolbar.addSeparator()
        self.server_label = QLabel()
        self.server_label.setStyleSheet("padding: 0 8px; color: #666; font-size: 12px;")
        toolbar.addWidget(self.server_label)
        self._update_server_label()

    def _update_server_label(self) -> None:
        self.server_label.setText(f"Server: {self.server_url}")

    def _navigate_verified(self, server_url: str, attempts: int = 3) -> None:
        """Load the frontend only after HTTP confirms it is available.

        This avoids the blank first navigation seen on some laptops when the
        network adapter/WebView2 runtime is still settling during startup.
        """
        target = normalize_server_url(server_url)

        def attempt(remaining: int) -> None:
            ok, detail = frontend_reachable(target, timeout=2.0)
            if ok:
                self.web.navigate(target + "/")
                return
            if remaining > 1:
                QTimer.singleShot(900, lambda: attempt(remaining - 1))
                return
            QMessageBox.warning(
                self,
                "Diesel frontend unavailable",
                f"The server address is reachable only if its web frontend responds.\n\n"
                f"Server: {target}\n"
                f"Result: {detail}\n\n"
                "Check that the server PC is running the Diesel backend on port 8002, "
                "that Windows Firewall allows TCP 8002, and that both PCs are on the same LAN. "
                "You can correct the address using Server / IP above.",
            )

        attempt(max(1, attempts))

    def refresh(self) -> None:
        ok, _ = frontend_reachable(self.server_url, timeout=2.0)
        if ok:
            self.web.hard_refresh()
        else:
            self._navigate_verified(self.server_url, attempts=3)

    def edit_server_ip(self) -> None:
        current = self.server_url
        text, ok = QInputDialog.getText(
            self,
            "Change Diesel Server",
            "Server address / IP (example: 192.168.7.243:8002):",
            text=current,
        )
        if not ok:
            return

        new_url = normalize_server_url(text)
        if not new_url:
            return

        ok_http, detail = frontend_reachable(new_url, timeout=2.5)
        if not ok_http:
            choice = QMessageBox.question(
                self,
                "Diesel frontend not reachable",
                f"The Diesel frontend did not respond at:\n{new_url}\n\n"
                f"Result: {detail}\n\n"
                "Save this address anyway?",
                QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
                QMessageBox.StandardButton.No,
            )
            if choice != QMessageBox.StandardButton.Yes:
                return

        self.server_url = new_url
        save_server_url(new_url)
        self._update_server_label()
        self._navigate_verified(new_url, attempts=3)

    def show_main(self) -> None:
        # Always open/restore Diesel maximized. This applies both to the first
        # launch and to a second desktop-shortcut launch that signals the
        # already-running process.
        self.showMaximized()
        self.raise_()
        self.activateWindow()

        # A shortcut can be launched while another program owns foreground
        # focus. Briefly toggling top-most makes Windows reliably surface the
        # existing Diesel window, then immediately returns it to normal.
        # Re-apply showMaximized() after changing the window flag because Qt
        # may otherwise restore the previous normal/windowed geometry.
        self.setWindowFlag(Qt.WindowType.WindowStaysOnTopHint, True)
        self.showMaximized()
        self.raise_()
        self.activateWindow()
        QTimer.singleShot(160, self._release_temporary_topmost)

    def _release_temporary_topmost(self) -> None:
        self.setWindowFlag(Qt.WindowType.WindowStaysOnTopHint, False)
        self.showMaximized()
        self.raise_()
        self.activateWindow()

    def allow_quit(self) -> None:
        self._really_quit = True

    def closeEvent(self, event) -> None:
        if self._really_quit:
            event.accept()
            return

        # Discord/Steam-style behavior: X hides to tray so the app remains
        # immediately available.
        event.ignore()
        self.hide()


# ---------------------------------------------------------------------------
# Entry point
# ---------------------------------------------------------------------------


def main() -> int:
    if not acquire_single_instance_lock():
        # Do not create another QApplication/window/process experience. Tell
        # the already-running instance to restore itself, then exit quietly.
        notify_existing_instance("SHOW")
        return 0

    qt_app = QApplication(sys.argv)
    qt_app.setApplicationName(APP_NAME)
    qt_app.setOrganizationName("SOCOR Construction Corporation")
    qt_app.setQuitOnLastWindowClosed(False)

    icon = make_icon()
    qt_app.setWindowIcon(icon)

    server_url = load_server_url()
    backend = BackendController()
    backend_started_here = False

    # Local mode is convenient for the server PC / standalone installation.
    # When a LAN IP is configured, this behaves as a normal desktop client and
    # connects to that remote Diesel server instead of opening a second local DB.
    if is_local_server_url(server_url):
        if server_reachable(DEFAULT_SERVER_URL):
            pass
        elif local_backend_available():
            # Server/standalone installation: run the bundled/local backend.
            backend.start()
            backend_started_here = True
            if not wait_for_server(backend):
                detail = str(backend.error) if backend.error else "The local server did not start in time."
                QMessageBox.critical(
                    None,
                    APP_NAME,
                    "The Diesel Monitoring backend could not start.\n\n"
                    f"{detail}\n\n"
                    "Check app.py, static/, and the required Python packages.",
                )
                backend.stop()
                return 1
        else:
            # Client-only installation. Do NOT try to import app.py. Ask for
            # the LAN server address on first launch and remember it.
            text, ok = QInputDialog.getText(
                None,
                "Diesel Server Setup",
                "This PC does not contain the local Diesel server files.\n\n"
                "Enter the Diesel server IP/address\n"
                "(example: 192.168.7.243:8002):",
                text="",
            )
            if not ok or not text.strip():
                QMessageBox.information(
                    None,
                    APP_NAME,
                    "No server address was entered. The app will close.\n\n"
                    "Run it again and enter the IP address of the PC hosting the Diesel system.",
                )
                return 0
            server_url = normalize_server_url(text)
            save_server_url(server_url)
            ok_http, detail = wait_for_frontend(server_url, timeout=5.0)
            if not ok_http:
                QMessageBox.warning(
                    None,
                    APP_NAME,
                    f"The Diesel frontend could not be loaded from:\n{server_url}\n\n"
                    f"Result: {detail}\n\n"
                    "The app will still open so you can correct the IP using Server / IP at the top.",
                )
    else:
        ok_http, detail = wait_for_frontend(server_url, timeout=5.0)
        if not ok_http:
            QMessageBox.warning(
                None,
                APP_NAME,
                f"The saved Diesel server did not return the web frontend:\n{server_url}\n\n"
                f"Result: {detail}\n\n"
                "Check the server PC firewall and make sure the backend listens on 0.0.0.0:8002. "
                "You can change the address using Server / IP at the top.",
            )

    # Construct the WebView directly at the verified URL. This mirrors the
    # working Helpdesk client and avoids an immediate second navigation after
    # startup, which can race WebView2 initialization on some PCs.
    win = MainWindow(icon, server_url)

    # Local command channel used by a second shortcut launch. The mutex still
    # guarantees one real process; this channel simply tells that one process
    # to restore its existing window.
    instance_bridge = InstanceCommandBridge()
    instance_server = InstanceCommandServer(instance_bridge)

    def handle_instance_command(command: str) -> None:
        command = (command or "").strip().upper()
        if command == "REFRESH":
            win.show_main()
            win.refresh()
        else:
            win.show_main()

    instance_bridge.command_received.connect(handle_instance_command)
    instance_server.start()

    tray = QSystemTrayIcon(icon, qt_app)
    tray.setToolTip(APP_NAME)

    menu = QMenu()
    act_open = QAction("Open", menu)
    act_refresh = QAction("Force Refresh", menu)
    act_server = QAction("Change Server / IP…", menu)
    act_quit = QAction("Quit", menu)

    act_open.triggered.connect(win.show_main)
    act_refresh.triggered.connect(win.refresh)
    act_server.triggered.connect(win.edit_server_ip)

    def quit_app() -> None:
        win.allow_quit()
        instance_server.stop()
        backend.stop()
        tray.hide()
        qt_app.quit()

    act_quit.triggered.connect(quit_app)

    menu.addAction(act_open)
    menu.addAction(act_refresh)
    menu.addAction(act_server)
    menu.addSeparator()
    menu.addAction(act_quit)
    tray.setContextMenu(menu)

    def tray_activated(reason) -> None:
        if reason in (
            QSystemTrayIcon.ActivationReason.Trigger,
            QSystemTrayIcon.ActivationReason.DoubleClick,
        ):
            win.show_main()

    tray.activated.connect(tray_activated)
    tray.show()

    # Show immediately like a normal Steam/Discord launch.
    win.show_main()

    # Ensure backend shutdown when Windows/session/app exits normally.
    qt_app.aboutToQuit.connect(instance_server.stop)
    qt_app.aboutToQuit.connect(backend.stop)

    return qt_app.exec()


if __name__ == "__main__":
    raise SystemExit(main())

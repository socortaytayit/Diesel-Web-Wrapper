# SOCOR Diesel Monitoring System – Desktop Wrapper

Windows desktop client for the SOCOR Diesel Monitoring System. It opens the Diesel web portal in its own window using Microsoft WebView2 (PySide6 + qtwebview2). It contains no business logic: the FastAPI server (`app.py`) and the web files stay on the server.

Current version: **1.5.2** (`APP_VERSION` in `main.py`)

## What it does
- Opens the Diesel web UI in a maximized desktop window.
- **Client PCs:** on first launch it asks for the server address (for example `192.168.x.x:8002`) and saves it in `%LOCALAPPDATA%\SOCOR\Diesel Monitoring System\desktop_config.json`.
- **Server or standalone PC:** if `app.py` and `static\index.html` sit beside the program, it starts the backend itself on port 8002 and keeps the databases in `data\` beside the program.
- Checks that the web frontend actually responds before loading it, and shows a clear message if it doesn't (firewall, wrong IP, server off).
- Toolbar: **↻ Refresh** (forced refresh that bypasses the browser cache) and **⚙ Server / IP**.
- Closing the window hides it to the system tray (Open, Force Refresh, Change Server / IP, Quit).
- Runs only one copy at a time. Opening the shortcut again brings the existing window to the front.

## Requirements
- Windows 10/11 with the Microsoft Edge WebView2 Runtime (already included in Windows 11)
- Python 3.13

```
pip install -r requirements.txt
```

## Run from source
```
python main.py
```

## Build the .exe (PyInstaller)
Run from this folder. Replace `SITE_PACKAGES` with your Python's site-packages folder, for example `C:\Users\<you>\AppData\Local\Programs\Python\Python313\Lib\site-packages`.

```
pyinstaller --noconsole --onedir --icon icon.ico --name "Diesel Monitoring System" --collect-all qtwebview2 ^
  --add-data "SITE_PACKAGES\qtwebview2\lib\Microsoft.Web.WebView2.WinForms.dll;lib" ^
  --add-data "SITE_PACKAGES\qtwebview2\lib\Microsoft.Web.WebView2.Core.dll;lib" ^
  --add-data "SITE_PACKAGES\qtwebview2\lib\runtimes;lib\runtimes" ^
  main.py
```

The program is created in `dist\Diesel Monitoring System\`. Put an `icon.ico` beside `main.py` before building, or the app uses a generated maroon "D" icon.

## Credits
Socor Taytay IT (Prince Harold Llego, Christopher Balag)

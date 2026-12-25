# SOCOR Diesel Monitoring System – Desktop app

The Windows desktop app for the SOCOR Diesel Monitoring System, written in C++ (Qt 6 and WebView2). It opens the
Diesel web page in its own window, with the same top bar as the SOCOR Helpdesk app. It contains no business logic:
the FastAPI server (`app.py`) and the web files stay on the server.

Download it from **[Releases](https://github.com/socortaytayit/Diesel-Web-Wrapper/releases)**. It needs Windows 10 or 11
(64-bit) with the Microsoft Edge WebView2 Runtime, which Windows 11 already has.

## What it does

- **Top bar:** Refresh (F5, reloads everything from the server), Server / IP, zoom (Ctrl and +, - or 0) and a ⋯ menu.
- **Client PCs:** on first launch it asks for the server address (for example `192.168.x.x:8002`) and saves it in
  `%LOCALAPPDATA%\SOCOR\Diesel Monitoring System\desktop_config.json`.
- **Server or standalone PC:** if `app.py` and `static\index.html` are beside the program and nothing answers on port
  8002, it starts the backend itself and keeps the databases in `data\` beside the program. This uses the Python
  installed on that PC (or a `venv` folder beside `app.py`), with the backend's packages. Output goes to `backend.log`.
- If the server doesn't answer, it says why and opens the page by itself once it does.
- Closing the window keeps it in the system tray. Opening it again brings the same window back.

| Folder | What is in it |
|---|---|
| `src/` | The app: window, tray and connection (`app`), title bar (`titlebar`), web page (`webview`), server check and local backend (`server`), settings (`util`) |
| `tests/` | Automatic tests |
| `packaging/` | The installer script |

## Release an update

1. Raise the version in `CMakeLists.txt` and add its notes at the top of `CHANGELOG.md`.
2. Commit and push, then open **Actions → Release → Run workflow** (or push a tag such as `v2.0.1`).
   GitHub builds the app, runs the tests, tries the installer, and publishes everything under **Releases**.

## Build it yourself

You need Qt 6.8 for MinGW 64-bit, MinGW 13.1, CMake and Ninja. With Qt's and MinGW's `bin` folders on the PATH:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

To try a build without touching the installed app's settings or sign-in, set `SOCOR_DIESEL_PROFILE_DIR` to an empty
folder first.

## Credits
Socor Taytay IT (Prince Harold Llego, Christopher Balag)

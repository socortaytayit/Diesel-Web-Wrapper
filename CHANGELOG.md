# Changelog

## 2.0.1

- The window can be resized, moved and restored again: in 2.0.0 the Maximize/Restore button and dragging the top bar did nothing.
- Opening the window from the tray icon keeps the size you gave it. It still starts maximized.

**To update:** close the app from its tray icon (**Quit**), then run `Diesel-Monitoring-Setup-2.0.1.exe`. If you are still on 1.5.2, read the notes of [2.0.0](https://github.com/socortaytayit/Diesel-Web-Wrapper/releases/tag/v2.0.0) first.

## 2.0.0

- Rewritten in C++ (Qt 6 and WebView2). It no longer needs or includes Python on client PCs.
- New top bar, the same design as the SOCOR Helpdesk app: **Refresh**, **Server / IP**, zoom, and a **⋯** menu, in one row with the window buttons.
- Zoom with Ctrl and +, - or 0. The app remembers it. F5 refreshes.
- When the server doesn't answer, the window says why and opens the page by itself once it does.
- "Start with Windows" can be switched on from the ⋯ menu or the tray icon.

**To install or update:** close the app from its tray icon (**Quit**), then run `Diesel-Monitoring-Setup-2.0.0.exe`. It replaces version 1.5.2 and keeps the server address and sign-in.

**Only for a PC that runs the Diesel server through this app** (it has `app.py` beside the program): the app now uses the Python installed on that PC, so first install Python 3 and the server's packages there (`pip install fastapi uvicorn` and whatever else `app.py` needs). `app.py`, `static` and `data` are left as they are.

## 1.5.2

- Last Python version (PySide6 and qtwebview2). Its source is in this repo's history.

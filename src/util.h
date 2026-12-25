// Shared helpers: paths, logging, settings, Windows integration.
#pragma once
#include <QJsonObject>
#include <QString>

inline const QString APP_NAME = QStringLiteral("SOCOR Diesel Monitoring");
inline const QString APP_VERSION = QStringLiteral(SOCOR_VERSION);
inline constexpr int SERVER_PORT = 8002;
inline const QString LOCAL_SERVER = QStringLiteral("http://127.0.0.1:8002");

// ---- paths -----------------------------------------------------------------
// SOCOR_DIESEL_PROFILE_DIR runs the app with a separate, throwaway profile (for
// development and tests): other settings, other browser data, its own
// single-instance lock, and "Start with Windows" is never touched.
bool isolatedProfile();
QString configDir();
QString configPath(const QString &name);
QString logFile();
QString webviewDataDir();

// ---- logging (app.log + 1 backup, 1 MB each) ---------------------------------
void initLogging();
void logInfo(const QString &msg);
void logError(const QString &msg);

// ---- settings ----------------------------------------------------------------
QJsonObject loadConfig();
void saveConfig(const QJsonObject &cfg);

// ---- start with Windows ------------------------------------------------------
bool isAutostartEnabled();
bool setAutostart(bool enabled);

// ---- single instance -----------------------------------------------------------
bool acquireSingleInstanceLock();
bool createShowMainEvent();
bool showMainRequested();
bool askRunningCopyToShow();

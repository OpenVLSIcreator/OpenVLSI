#pragma once

#include <QDialog>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QUrl>

class QCheckBox;
class QLabel;
class QNetworkAccessManager;
class QNetworkReply;
class QProgressBar;
class QPushButton;
class QTextBrowser;

namespace app {

class Session;

struct SemVer {
    int major = 0;
    int minor = 0;
    int patch = 0;
    int build = 0;
    QString prerelease;
    bool valid = false;
};

struct ReleaseInfo {
    bool found = false;
    QString tagName;
    QString version;
    QString title;
    QString notes;
    QString publishedAt;
    QString releaseUrl;
    bool prerelease = false;
    QString assetName;
    QString assetUrl;
    qint64 assetSize = 0;
    QString checksumsName;
    QString checksumsUrl;

    QJsonObject toJson() const;
};

// Self-updater backed by GitHub Releases (OpenVLSIcreator/OpenVLSI) with mandatory SHA-256 verification
// and atomic macOS .app / Linux AppImage replacement. All parsing, version comparison, checksum verification,
// and install script generation are pure static functions for deterministic offline testing.
class Updater : public QObject {
    Q_OBJECT
public:
    static constexpr const char* kDefaultFeedUrl = "https://api.github.com/repos/OpenVLSIcreator/OpenVLSI/releases?per_page=15";
    static constexpr const char* kReleasesPageUrl = "https://github.com/OpenVLSIcreator/OpenVLSI/releases";
    static constexpr qint64 kAutoCheckIntervalSecs = 24 * 60 * 60;

    explicit Updater(QObject* parent = nullptr);

    static QString currentVersion();
    static QString currentPlatform();   // "macos", "linux", "windows"
    static QString currentArch();       // "arm64", "x86_64"
    static QString detectInstallMode(const QString& exePath = {}, const QString& appImageEnv = {});
    static QString detectMacAppBundlePath(const QString& exePath = {});

    static SemVer parseVersion(const QString& v);
    static int compareVersions(const QString& a, const QString& b);
    static bool isNewerVersion(const QString& candidate, const QString& current = currentVersion());

    static bool isAllowedDownloadUrl(const QUrl& url);
    static ReleaseInfo selectRelease(const QByteArray& releasesJson, bool includePrereleases,
                                     const QString& platform = currentPlatform(),
                                     const QString& arch = currentArch(),
                                     QString* errorOut = nullptr);
    static QString parseSha256Sums(const QString& content, const QString& assetName);
    static bool verifyFileSha256(const QString& filePath, const QString& expectedHex, QString* actualHexOut = nullptr);

    static QString buildMacBundleSwapScript(const QString& stagedAppPath, const QString& targetAppPath, qint64 pid);
    static QString buildLinuxAppImageSwapScript(const QString& downloadedFile, const QString& targetAppImage, qint64 pid);

    // Persisted preferences (QSettings under updates/)
    bool autoCheckEnabled() const;
    void setAutoCheckEnabled(bool on);
    bool includePrereleases() const;
    void setIncludePrereleases(bool on);
    QString skippedVersion() const;
    void setSkippedVersion(const QString& version);
    qint64 lastCheckEpoch() const;
    bool shouldAutoCheckNow() const;

    // Last check state
    const ReleaseInfo& latestRelease() const { return latest_; }
    bool updateAvailable() const { return updateAvailable_; }
    QString lastError() const { return lastError_; }
    bool isBusy() const { return busy_; }
    QJsonObject statusJson() const;

    // Synchronous offline evaluation (for CLI/MCP tests or pre-fetched JSON)
    QJsonObject evaluateFeedJson(const QByteArray& json, bool includePrereleases,
                                 const QString& platform = currentPlatform(),
                                 const QString& arch = currentArch());

    // Live network operations
    void checkForUpdates(bool userInitiated = true, const QString& feedUrlOverride = {});
    void downloadAndInstall();
    void cancel();

signals:
    void checkStarted();
    void checkFinished(bool updateAvailable, const ReleaseInfo& release, const QString& error);
    void downloadStarted(const QString& assetName);
    void downloadProgress(qint64 received, qint64 total);
    void statusChanged(const QString& message);
    void installFailed(const QString& error);
    void installReadyToRestart(const QString& message);
    void archiveSaved(const QString& filePath, const QString& sha256);

private:
    void startAssetDownload(const QString& expectedSha256);
    void finalizeDownload(const QString& downloadedPath, const QString& expectedSha256);
    void setBusy(bool b);

    QNetworkAccessManager* net_ = nullptr;
    QNetworkReply* activeReply_ = nullptr;
    ReleaseInfo latest_;
    bool updateAvailable_ = false;
    QString lastError_;
    bool busy_ = false;
    bool userInitiated_ = false;
};

// Clean Update dialog shown from Help > Check for Updates... or the status bar pill.
class UpdateDialog : public QDialog {
    Q_OBJECT
public:
    explicit UpdateDialog(Updater* updater, Session* session = nullptr, QWidget* parent = nullptr);

    void refreshUi();
    void triggerCheck();

private:
    Updater* updater_ = nullptr;
    Session* session_ = nullptr;
    QLabel* heading_ = nullptr;
    QLabel* details_ = nullptr;
    QTextBrowser* notes_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QLabel* status_ = nullptr;
    QCheckBox* autoCheckBox_ = nullptr;
    QCheckBox* prereleaseBox_ = nullptr;
    QPushButton* checkBtn_ = nullptr;
    QPushButton* installBtn_ = nullptr;
    QPushButton* skipBtn_ = nullptr;
    QPushButton* releasePageBtn_ = nullptr;
    QPushButton* closeBtn_ = nullptr;
};

}  // namespace app

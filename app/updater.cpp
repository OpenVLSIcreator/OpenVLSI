#include "app/updater.h"
#include "app/session.h"

#include <QApplication>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QVBoxLayout>

#ifndef OPENVLSI_RELEASE_VERSION
#define OPENVLSI_RELEASE_VERSION "0.1.2"
#endif

namespace app {

namespace {

constexpr const char* kKeyAutoCheck = "updates/auto_check";
constexpr const char* kKeyIncludePre = "updates/include_prereleases";
constexpr const char* kKeySkipped = "updates/skipped_version";
constexpr const char* kKeyLastEpoch = "updates/last_check_epoch";

QString shellQuote(const QString& s) {
    QString out = s;
    out.replace('\'', "'\\''");
    return "'" + out + "'";
}

QString formatBytes(qint64 bytes) {
    if (bytes <= 0) return {};
    if (bytes >= 1024LL * 1024) return QString::number(double(bytes) / (1024.0 * 1024.0), 'f', 1) + " MB";
    if (bytes >= 1024) return QString::number(double(bytes) / 1024.0, 'f', 1) + " KB";
    return QString::number(bytes) + " B";
}

}  // namespace

QJsonObject ReleaseInfo::toJson() const {
    return {
        {"found", found},
        {"tag_name", tagName},
        {"version", version},
        {"title", title},
        {"notes", notes},
        {"published_at", publishedAt},
        {"release_url", releaseUrl},
        {"prerelease", prerelease},
        {"asset_name", assetName},
        {"asset_url", assetUrl},
        {"asset_size", assetSize},
        {"checksums_name", checksumsName},
        {"checksums_url", checksumsUrl},
    };
}

Updater::Updater(QObject* parent) : QObject(parent), net_(new QNetworkAccessManager(this)) {}

QString Updater::currentVersion() {
    QString v = QString::fromUtf8(OPENVLSI_RELEASE_VERSION).trimmed();
    if (v.startsWith('v') || v.startsWith('V')) v = v.mid(1);
    return v;
}

QString Updater::currentPlatform() {
#if defined(Q_OS_MACOS)
    return "macos";
#elif defined(Q_OS_LINUX)
    return "linux";
#elif defined(Q_OS_WIN)
    return "windows";
#else
    return "unknown";
#endif
}

QString Updater::currentArch() {
    const QString arch = QSysInfo::currentCpuArchitecture().toLower();
    if (arch == "aarch64" || arch == "arm64") return "arm64";
    if (arch == "x86_64" || arch == "amd64") return "x86_64";
    return arch;
}

QString Updater::detectMacAppBundlePath(const QString& exePath) {
    const QString p = exePath.isEmpty() ? QCoreApplication::applicationFilePath() : exePath;
    const int idx = p.indexOf(".app/Contents/MacOS/");
    if (idx < 0) return {};
    return p.left(idx + 4);
}

QString Updater::detectInstallMode(const QString& exePath, const QString& appImageEnv) {
    const QString appImg = appImageEnv.isNull() ? qEnvironmentVariable("APPIMAGE") : appImageEnv;
    if (!appImg.isEmpty()) return "linux_appimage";
    const QString bundle = detectMacAppBundlePath(exePath);
    if (!bundle.isEmpty()) {
        // Running from a local build/ directory is treated as a developer source build rather than an installed app.
        const QString norm = QDir::cleanPath(bundle);
        if (!norm.contains("/build/") && !norm.endsWith("/build/OpenVLSI.app")) return "macos_bundle";
    }
    // Windows: the installer leaves its uninstaller beside bin (packaging/windows/openvlsi.nsi)
    if (const QString exe = exePath.isEmpty() ? QCoreApplication::applicationFilePath() : exePath; exe.endsWith(".exe", Qt::CaseInsensitive) && QFileInfo::exists(QFileInfo(exe).path() + "/../uninstall.exe")) return "windows_setup";
    return "source_build";
}

SemVer Updater::parseVersion(const QString& raw) {
    SemVer sv;
    QString s = raw.trimmed();
    if (s.startsWith('v') || s.startsWith('V')) s = s.mid(1);
    static const QRegularExpression rx(R"(^(\d+)\.(\d+)(?:\.(\d+))?(?:\.(\d+))?(?:-([0-9A-Za-z.\-]+))?(?:\+[0-9A-Za-z.\-]+)?$)");
    const auto m = rx.match(s);
    if (!m.hasMatch()) return sv;
    sv.major = m.captured(1).toInt();
    sv.minor = m.captured(2).toInt();
    sv.patch = m.captured(3).isEmpty() ? 0 : m.captured(3).toInt();
    sv.build = m.captured(4).isEmpty() ? 0 : m.captured(4).toInt();
    sv.prerelease = m.captured(5);
    sv.valid = true;
    return sv;
}

int Updater::compareVersions(const QString& a, const QString& b) {
    const SemVer va = parseVersion(a), vb = parseVersion(b);
    if (!va.valid || !vb.valid) return QString::compare(a.trimmed(), b.trimmed(), Qt::CaseInsensitive);
    if (va.major != vb.major) return va.major < vb.major ? -1 : 1;
    if (va.minor != vb.minor) return va.minor < vb.minor ? -1 : 1;
    if (va.patch != vb.patch) return va.patch < vb.patch ? -1 : 1;
    if (va.build != vb.build) return va.build < vb.build ? -1 : 1;
    if (va.prerelease.isEmpty() && vb.prerelease.isEmpty()) return 0;
    if (va.prerelease.isEmpty()) return 1;   // stable > prerelease
    if (vb.prerelease.isEmpty()) return -1;
    const QStringList pa = va.prerelease.split('.');
    const QStringList pb = vb.prerelease.split('.');
    const int n = qMin(pa.size(), pb.size());
    for (int i = 0; i < n; ++i) {
        bool oka = false, okb = false;
        const int ia = pa[i].toInt(&oka), ib = pb[i].toInt(&okb);
        if (oka && okb) {
            if (ia != ib) return ia < ib ? -1 : 1;
        } else if (pa[i] != pb[i]) {
            return pa[i] < pb[i] ? -1 : 1;
        }
    }
    if (pa.size() != pb.size()) return pa.size() < pb.size() ? -1 : 1;
    return 0;
}

bool Updater::isNewerVersion(const QString& candidate, const QString& current) {
    const SemVer vc = parseVersion(candidate), vcur = parseVersion(current);
    if (!vc.valid || !vcur.valid) return false;
    return compareVersions(candidate, current) > 0;
}

bool Updater::isAllowedDownloadUrl(const QUrl& url) {
    if (!url.isValid() || url.scheme().toLower() != "https") return false;
    const QString host = url.host().toLower();
    return host == "github.com" || host == "api.github.com" ||
           host == "objects.githubusercontent.com" || host.endsWith(".githubusercontent.com") ||
           host == "release-assets.githubusercontent.com";
}

ReleaseInfo Updater::selectRelease(const QByteArray& releasesJson, bool includePrereleases,
                                   const QString& platform, const QString& arch, QString* errorOut) {
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(releasesJson, &pe);
    if (pe.error != QJsonParseError::NoError) {
        if (errorOut) *errorOut = "Invalid GitHub releases JSON: " + pe.errorString();
        return {};
    }
    QJsonArray list;
    if (doc.isArray()) list = doc.array();
    else if (doc.isObject()) list.append(doc.object());
    else {
        if (errorOut) *errorOut = "Unexpected GitHub releases payload";
        return {};
    }

    ReleaseInfo best;
    for (const QJsonValue& v : list) {
        const QJsonObject rel = v.toObject();
        if (rel["draft"].toBool()) continue;
        const bool pre = rel["prerelease"].toBool();
        if (pre && !includePrereleases) continue;
        const QString tag = rel["tag_name"].toString().trimmed();
        const SemVer sv = parseVersion(tag);
        if (!sv.valid) continue;
        if (best.found && compareVersions(tag, best.tagName) <= 0) continue;

        ReleaseInfo cur;
        cur.found = true;
        cur.tagName = tag;
        cur.version = tag.startsWith('v') || tag.startsWith('V') ? tag.mid(1) : tag;
        cur.title = rel["name"].toString().trimmed();
        if (cur.title.isEmpty()) cur.title = "OpenVLSI " + tag;
        cur.notes = rel["body"].toString();
        cur.publishedAt = rel["published_at"].toString();
        cur.releaseUrl = rel["html_url"].toString();
        if (cur.releaseUrl.isEmpty()) cur.releaseUrl = QString(kReleasesPageUrl) + "/tag/" + tag;
        cur.prerelease = pre;

        // Match the best asset + checksum file for this platform & architecture.
        const QJsonArray assets = rel["assets"].toArray();
        int bestAssetScore = -1;
        int bestSumScore = -1;
        for (const QJsonValue& av : assets) {
            const QJsonObject a = av.toObject();
            const QString name = a["name"].toString();
            const QString low = name.toLower();
            const QString url = a["browser_download_url"].toString();
            const qint64 sz = a["size"].toInteger();

            if (low.contains("sha256sum")) {
                int sScore = 1;
                if (platform == "linux" && low.contains("linux")) sScore = 10;
                else if (platform == "windows" && low.contains("windows")) sScore = 10;
                else if (platform == "macos" && !low.contains("linux") && !low.contains("win")) sScore = 10;
                if (sScore > bestSumScore) {
                    bestSumScore = sScore;
                    cur.checksumsName = name;
                    cur.checksumsUrl = url;
                }
                continue;
            }

            int score = -1;
            if (platform == "macos") {
                if (low.contains("macos") && (arch.isEmpty() || low.contains(arch))) {
                    if (low.endsWith(".zip")) score = 100;       // preferred for atomic in-place .app swap
                    else if (low.endsWith(".dmg")) score = 80;
                }
            } else if (platform == "linux") {
                if (low.contains("linux") && (arch.isEmpty() || low.contains(arch))) {
                    if (low.endsWith(".appimage")) score = 100;  // preferred for atomic in-place AppImage swap
                    else if (low.endsWith(".tar.gz")) score = 70;
                }
            } else if (platform == "windows") {
                if (low.contains("windows") && (arch.isEmpty() || low.contains(arch))) {
                    if (low.endsWith("-setup.exe")) score = 100;  // it replaces what it installed
                    else if (low.endsWith(".zip")) score = 70;
                }
            }
            if (score > bestAssetScore) {
                bestAssetScore = score;
                cur.assetName = name;
                cur.assetUrl = url;
                cur.assetSize = sz;
            }
        }
        best = cur;
    }

    if (!best.found && errorOut) *errorOut = "No matching release found.";
    return best;
}

QString Updater::parseSha256Sums(const QString& content, const QString& assetName) {
    static const QRegularExpression rx(R"(^([0-9a-fA-F]{64})\s+\*?(.+?)\s*$)");
    for (const QString& line : content.split('\n')) {
        const auto m = rx.match(line.trimmed());
        if (!m.hasMatch()) continue;
        const QString file = QFileInfo(m.captured(2).trimmed()).fileName();
        if (file == assetName) return m.captured(1).toLower();
    }
    return {};
}

bool Updater::verifyFileSha256(const QString& filePath, const QString& expectedHex, QString* actualHexOut) {
    const QString exp = expectedHex.trimmed().toLower();
    if (exp.size() != 64) return false;
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&f)) return false;
    const QString actual = QString::fromLatin1(hash.result().toHex()).toLower();
    if (actualHexOut) *actualHexOut = actual;
    return actual == exp;
}

QString Updater::buildMacBundleSwapScript(const QString& stagedAppPath, const QString& targetAppPath, qint64 pid) {
    const QString staged = shellQuote(stagedAppPath);
    const QString target = shellQuote(targetAppPath);
    const QString backup = shellQuote(targetAppPath + ".bak");
    const QString stageParent = shellQuote(QFileInfo(stagedAppPath).absolutePath());
    return QString(
        "#!/bin/sh\n"
        "set -eu\n"
        "PID=%1\n"
        "i=0\n"
        "while kill -0 \"$PID\" 2>/dev/null; do\n"
        "  sleep 0.25\n"
        "  i=$((i + 1))\n"
        "  [ \"$i\" -gt 120 ] && break\n"
        "done\n"
        "TARGET=%2\n"
        "STAGED=%3\n"
        "BACKUP=%4\n"
        "rm -rf \"$BACKUP\"\n"
        "mv \"$TARGET\" \"$BACKUP\"\n"
        "if ! mv \"$STAGED\" \"$TARGET\"; then\n"
        "  mv \"$BACKUP\" \"$TARGET\" 2>/dev/null || true\n"
        "  exit 1\n"
        "fi\n"
        "xattr -dr com.apple.quarantine \"$TARGET\" 2>/dev/null || true\n"
        "rm -rf \"$BACKUP\" %5\n"
        "open -n \"$TARGET\"\n"
    ).arg(pid).arg(target, staged, backup, stageParent);
}

QString Updater::buildLinuxAppImageSwapScript(const QString& downloadedFile, const QString& targetAppImage, qint64 pid) {
    const QString src = shellQuote(downloadedFile);
    const QString target = shellQuote(targetAppImage);
    const QString next = shellQuote(targetAppImage + ".new");
    const QString backup = shellQuote(targetAppImage + ".bak");
    return QString(
        "#!/bin/sh\n"
        "set -eu\n"
        "PID=%1\n"
        "i=0\n"
        "while kill -0 \"$PID\" 2>/dev/null; do\n"
        "  sleep 0.25\n"
        "  i=$((i + 1))\n"
        "  [ \"$i\" -gt 120 ] && break\n"
        "done\n"
        "cp -f %2 %3\n"
        "chmod +x %3\n"
        "cp -f %4 %5 2>/dev/null || true\n"
        "if ! mv -f %3 %4; then\n"
        "  mv -f %5 %4 2>/dev/null || true\n"
        "  exit 1\n"
        "fi\n"
        "rm -f %5 %2\n"
        "exec %4 &\n"
    ).arg(pid).arg(src, next, target, backup);
}

bool Updater::autoCheckEnabled() const { return QSettings().value(kKeyAutoCheck, true).toBool(); }
void Updater::setAutoCheckEnabled(bool on) { QSettings().setValue(kKeyAutoCheck, on); }
bool Updater::includePrereleases() const { return QSettings().value(kKeyIncludePre, true).toBool(); }
void Updater::setIncludePrereleases(bool on) { QSettings().setValue(kKeyIncludePre, on); }
QString Updater::skippedVersion() const { return QSettings().value(kKeySkipped).toString(); }
void Updater::setSkippedVersion(const QString& version) { QSettings().setValue(kKeySkipped, version.trimmed()); }
qint64 Updater::lastCheckEpoch() const { return QSettings().value(kKeyLastEpoch, 0).toLongLong(); }

bool Updater::shouldAutoCheckNow() const {
    if (!autoCheckEnabled()) return false;
    if (qEnvironmentVariable("QT_QPA_PLATFORM") == "offscreen") return false;
    if (!qEnvironmentVariable("OPENVLSI_SETTINGS").isEmpty()) return false;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    return (now - lastCheckEpoch()) >= kAutoCheckIntervalSecs;
}

QJsonObject Updater::statusJson() const {
    return {
        {"current_version", currentVersion()},
        {"platform", currentPlatform()},
        {"arch", currentArch()},
        {"install_mode", detectInstallMode()},
        {"auto_check", autoCheckEnabled()},
        {"include_prereleases", includePrereleases()},
        {"skipped_version", skippedVersion()},
        {"last_check_epoch", lastCheckEpoch()},
        {"busy", busy_},
        {"update_available", updateAvailable_},
        {"last_error", lastError_},
        {"latest", latest_.toJson()},
    };
}

QJsonObject Updater::evaluateFeedJson(const QByteArray& json, bool includePre,
                                      const QString& platform, const QString& arch) {
    QString err;
    const ReleaseInfo rel = selectRelease(json, includePre, platform, arch, &err);
    latest_ = rel;
    lastError_ = err;
    updateAvailable_ = rel.found && isNewerVersion(rel.version, currentVersion());
    QSettings().setValue(kKeyLastEpoch, QDateTime::currentSecsSinceEpoch());
    emit checkFinished(updateAvailable_, latest_, lastError_);
    return statusJson();
}

void Updater::setBusy(bool b) { busy_ = b; }

void Updater::cancel() {
    if (activeReply_) {
        activeReply_->abort();
        activeReply_->deleteLater();
        activeReply_ = nullptr;
    }
    setBusy(false);
}

void Updater::checkForUpdates(bool userInitiated, const QString& feedUrlOverride) {
    if (busy_) return;
    const QUrl url(feedUrlOverride.isEmpty() ? QString::fromLatin1(kDefaultFeedUrl) : feedUrlOverride);
    if (!isAllowedDownloadUrl(url)) {
        lastError_ = "Refused untrusted update feed URL: " + url.toString();
        emit checkFinished(false, {}, lastError_);
        return;
    }
    userInitiated_ = userInitiated;
    setBusy(true);
    lastError_.clear();
    emit checkStarted();
    emit statusChanged("Checking GitHub Releases for updates…");

    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", ("OpenVLSI/" + currentVersion()).toUtf8());
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setTransferTimeout(15000);
    activeReply_ = net_->get(req);
    connect(activeReply_, &QNetworkReply::finished, this, [this] {
        QNetworkReply* reply = activeReply_;
        activeReply_ = nullptr;
        setBusy(false);
        if (!reply) return;
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            lastError_ = "Update check failed: " + reply->errorString();
            emit statusChanged(lastError_);
            emit checkFinished(false, latest_, lastError_);
            return;
        }
        const QByteArray payload = reply->readAll();
        evaluateFeedJson(payload, includePrereleases());
        if (!lastError_.isEmpty()) {
            emit statusChanged(lastError_);
        } else if (updateAvailable_) {
            emit statusChanged("Update " + latest_.tagName + " is available.");
        } else {
            emit statusChanged("OpenVLSI v" + currentVersion() + " is up to date.");
        }
    });
}

void Updater::downloadAndInstall() {
    if (busy_) return;
    if (!latest_.found || latest_.assetUrl.isEmpty()) {
        emit installFailed("No downloadable asset found for " + currentPlatform() + "/" + currentArch() + ".");
        return;
    }
    if (!isAllowedDownloadUrl(QUrl(latest_.assetUrl))) {
        emit installFailed("Refused untrusted asset download URL.");
        return;
    }
    if (latest_.checksumsUrl.isEmpty() || !isAllowedDownloadUrl(QUrl(latest_.checksumsUrl))) {
        emit installFailed("Release is missing a trusted SHA256SUMS manifest; refusing unverified download.");
        return;
    }

    setBusy(true);
    emit downloadStarted(latest_.assetName);
    emit statusChanged("Fetching SHA-256 manifest (" + latest_.checksumsName + ")…");

    QNetworkRequest req{QUrl(latest_.checksumsUrl)};
    req.setRawHeader("User-Agent", ("OpenVLSI/" + currentVersion()).toUtf8());
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(20000);
    activeReply_ = net_->get(req);
    connect(activeReply_, &QNetworkReply::finished, this, [this] {
        QNetworkReply* reply = activeReply_;
        activeReply_ = nullptr;
        if (!reply) { setBusy(false); return; }
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            setBusy(false);
            const QString msg = "Could not fetch SHA-256 checksums: " + reply->errorString();
            emit statusChanged(msg);
            emit installFailed(msg);
            return;
        }
        const QString text = QString::fromUtf8(reply->readAll());
        const QString expected = parseSha256Sums(text, latest_.assetName);
        if (expected.isEmpty()) {
            setBusy(false);
            const QString msg = "No SHA-256 entry found for " + latest_.assetName + " in " + latest_.checksumsName + ".";
            emit statusChanged(msg);
            emit installFailed(msg);
            return;
        }
        startAssetDownload(expected);
    });
}

void Updater::startAssetDownload(const QString& expectedSha256) {
    const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/updates";
    QDir().mkpath(cacheDir);
    const QString destPath = cacheDir + "/" + latest_.assetName;
    QFile::remove(destPath);

    auto* outFile = new QFile(destPath, this);
    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        outFile->deleteLater();
        setBusy(false);
        emit installFailed("Cannot write update file: " + destPath);
        return;
    }

    emit statusChanged("Downloading " + latest_.assetName + "…");
    QNetworkRequest req{QUrl(latest_.assetUrl)};
    req.setRawHeader("User-Agent", ("OpenVLSI/" + currentVersion()).toUtf8());
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(120000);
    activeReply_ = net_->get(req);
    connect(activeReply_, &QNetworkReply::readyRead, this, [this, outFile] {
        if (activeReply_) outFile->write(activeReply_->readAll());
    });
    connect(activeReply_, &QNetworkReply::downloadProgress, this, [this](qint64 rec, qint64 tot) {
        emit downloadProgress(rec, tot);
    });
    connect(activeReply_, &QNetworkReply::finished, this, [this, outFile, destPath, expectedSha256] {
        QNetworkReply* reply = activeReply_;
        activeReply_ = nullptr;
        if (reply) outFile->write(reply->readAll());
        outFile->flush();
        outFile->close();
        outFile->deleteLater();
        if (!reply || reply->error() != QNetworkReply::NoError) {
            const QString err = reply ? reply->errorString() : "cancelled";
            if (reply) reply->deleteLater();
            QFile::remove(destPath);
            setBusy(false);
            const QString msg = "Download failed: " + err;
            emit statusChanged(msg);
            emit installFailed(msg);
            return;
        }
        reply->deleteLater();
        finalizeDownload(destPath, expectedSha256);
    });
}

void Updater::finalizeDownload(const QString& downloadedPath, const QString& expectedSha256) {
    emit statusChanged("Verifying SHA-256 checksum…");
    QString actualHex;
    if (!verifyFileSha256(downloadedPath, expectedSha256, &actualHex)) {
        QFile::remove(downloadedPath);
        setBusy(false);
        const QString msg = QString("SHA-256 mismatch for %1 (expected %2, got %3). Download removed.")
                                .arg(latest_.assetName, expectedSha256.left(16), actualHex.left(16));
        emit statusChanged(msg);
        emit installFailed(msg);
        return;
    }

    const QString mode = detectInstallMode();
    if (mode == "macos_bundle" && downloadedPath.endsWith(".zip", Qt::CaseInsensitive)) {
        const QString targetApp = detectMacAppBundlePath();
        const QString stageDir = QDir::tempPath() + "/openvlsi-update-" + QString::number(QCoreApplication::applicationPid());
        QDir(stageDir).removeRecursively();
        QDir().mkpath(stageDir);

        emit statusChanged("Extracting OpenVLSI.app…");
        QProcess ditto;
        ditto.start("/usr/bin/ditto", {"-x", "-k", downloadedPath, stageDir});
        if (!ditto.waitForFinished(120000) || ditto.exitCode() != 0) {
            setBusy(false);
            emit installFailed("Failed to extract " + latest_.assetName + ": " + QString::fromUtf8(ditto.readAllStandardError()));
            return;
        }
        const QString stagedApp = stageDir + "/OpenVLSI.app";
        if (!QFileInfo::exists(stagedApp + "/Contents/MacOS/OpenVLSI")) {
            setBusy(false);
            emit installFailed("Downloaded archive does not contain a valid OpenVLSI.app bundle.");
            return;
        }
        const QString scriptPath = stageDir + "/apply_update.sh";
        QFile sf(scriptPath);
        if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            setBusy(false);
            emit installFailed("Could not write updater helper script.");
            return;
        }
        sf.write(buildMacBundleSwapScript(stagedApp, targetApp, QCoreApplication::applicationPid()).toUtf8());
        sf.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        sf.close();

        if (!QProcess::startDetached("/bin/sh", {scriptPath})) {
            setBusy(false);
            emit installFailed("Failed to launch detached macOS updater script.");
            return;
        }
        setBusy(false);
        emit installReadyToRestart("Verified " + latest_.tagName + " (SHA-256 OK). Relaunching OpenVLSI…");
        return;
    }

    if (mode == "linux_appimage" && downloadedPath.endsWith(".appimage", Qt::CaseInsensitive)) {
        const QString targetAppImage = qEnvironmentVariable("APPIMAGE");
        const QString scriptPath = QDir::tempPath() + "/openvlsi-update-" + QString::number(QCoreApplication::applicationPid()) + ".sh";
        QFile sf(scriptPath);
        if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            setBusy(false);
            emit installFailed("Could not write Linux updater helper script.");
            return;
        }
        sf.write(buildLinuxAppImageSwapScript(downloadedPath, targetAppImage, QCoreApplication::applicationPid()).toUtf8());
        sf.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        sf.close();

        if (!QProcess::startDetached("/bin/sh", {scriptPath})) {
            setBusy(false);
            emit installFailed("Failed to launch detached Linux updater script.");
            return;
        }
        setBusy(false);
        emit installReadyToRestart("Verified " + latest_.tagName + " (SHA-256 OK). Relaunching OpenVLSI…");
        return;
    }

    if (mode == "windows_setup" && downloadedPath.endsWith("-setup.exe", Qt::CaseInsensitive)) {
        // it waits for this app to end, replaces it and starts it again
        if (!QProcess::startDetached(downloadedPath, {"/S", "/RELAUNCH"})) {
            setBusy(false);
            emit installFailed("Failed to start the installer of " + latest_.tagName + ".");
            return;
        }
        setBusy(false);
        emit installReadyToRestart("Verified " + latest_.tagName + " (SHA-256 OK). Relaunching OpenVLSI…");
        return;
    }

    // Source / developer build (or .dmg fallback): copy verified archive into Downloads and notify cleanly.
    const QString dlDir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    QString finalPath = downloadedPath;
    if (!dlDir.isEmpty()) {
        QDir().mkpath(dlDir);
        const QString candidate = dlDir + "/" + latest_.assetName;
        QFile::remove(candidate);
        if (QFile::copy(downloadedPath, candidate)) finalPath = candidate;
    }
    setBusy(false);
    const QString msg = QString("Verified %1 (SHA-256 %2…) saved to %3").arg(latest_.assetName, actualHex.left(12), finalPath);
    emit statusChanged(msg);
    emit archiveSaved(finalPath, actualHex);
}

// ── UpdateDialog ─────────────────────────────────────────────────────────────────────────────────────────────────

UpdateDialog::UpdateDialog(Updater* updater, Session* session, QWidget* parent)
    : QDialog(parent), updater_(updater), session_(session) {
    setWindowTitle("Check for Updates");
    resize(580, 440);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(10);

    heading_ = new QLabel(this);
    heading_->setStyleSheet("font-size: 15px; font-weight: 600;");
    heading_->setWordWrap(true);
    root->addWidget(heading_);

    details_ = new QLabel(this);
    details_->setWordWrap(true);
    root->addWidget(details_);

    notes_ = new QTextBrowser(this);
    notes_->setOpenExternalLinks(true);
    notes_->setAccessibleName("Release notes");
    root->addWidget(notes_, 1);

    progress_ = new QProgressBar(this);
    progress_->setRange(0, 100);
    progress_->setVisible(false);
    progress_->setAccessibleName("Update download progress");
    root->addWidget(progress_);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    root->addWidget(status_);

    auto* prefs = new QHBoxLayout;
    autoCheckBox_ = new QCheckBox("Check automatically on startup", this);
    autoCheckBox_->setProperty("api", "update_prefs");
    autoCheckBox_->setAccessibleName("Check automatically on startup");
    prereleaseBox_ = new QCheckBox("Include pre-releases", this);
    prereleaseBox_->setProperty("api", "update_prefs");
    prereleaseBox_->setAccessibleName("Include pre-releases");
    prefs->addWidget(autoCheckBox_);
    prefs->addWidget(prereleaseBox_);
    prefs->addStretch(1);
    root->addLayout(prefs);

    auto* buttons = new QHBoxLayout;
    checkBtn_ = new QPushButton("Check Now", this);
    checkBtn_->setProperty("api", "update_check");
    checkBtn_->setAccessibleName("Check Now");
    skipBtn_ = new QPushButton("Skip Version", this);
    skipBtn_->setProperty("api", "update_prefs");
    skipBtn_->setAccessibleName("Skip Version");
    releasePageBtn_ = new QPushButton("Open Release Page", this);
    releasePageBtn_->setProperty("api", "ui_update_check");
    releasePageBtn_->setAccessibleName("Open Release Page");
    installBtn_ = new QPushButton("Download && Install", this);
    installBtn_->setProperty("api", "ui_update_check");
    installBtn_->setAccessibleName("Download and Install");
    installBtn_->setDefault(true);
    closeBtn_ = new QPushButton("Close", this);
    closeBtn_->setProperty("api", "ui_update_check");
    closeBtn_->setAccessibleName("Close");

    buttons->addWidget(checkBtn_);
    buttons->addWidget(skipBtn_);
    buttons->addWidget(releasePageBtn_);
    buttons->addStretch(1);
    buttons->addWidget(installBtn_);
    buttons->addWidget(closeBtn_);
    root->addLayout(buttons);

    connect(autoCheckBox_, &QCheckBox::toggled, this, [this](bool on) {
        if (updater_) updater_->setAutoCheckEnabled(on);
    });
    connect(prereleaseBox_, &QCheckBox::toggled, this, [this](bool on) {
        if (updater_) updater_->setIncludePrereleases(on);
    });
    connect(checkBtn_, &QPushButton::clicked, this, [this] { triggerCheck(); });
    connect(skipBtn_, &QPushButton::clicked, this, [this] {
        if (!updater_ || !updater_->latestRelease().found) return;
        updater_->setSkippedVersion(updater_->latestRelease().version);
        status_->setText("Skipped version " + updater_->latestRelease().tagName + ".");
        refreshUi();
    });
    connect(releasePageBtn_, &QPushButton::clicked, this, [this] {
        const QString u = (updater_ && updater_->latestRelease().found && !updater_->latestRelease().releaseUrl.isEmpty())
                              ? updater_->latestRelease().releaseUrl
                              : QString::fromLatin1(Updater::kReleasesPageUrl);
        QDesktopServices::openUrl(QUrl(u));
    });
    connect(installBtn_, &QPushButton::clicked, this, [this] {
        if (updater_) updater_->downloadAndInstall();
    });
    connect(closeBtn_, &QPushButton::clicked, this, &QDialog::hide);

    if (updater_) {
        connect(updater_, &Updater::checkStarted, this, [this] {
            progress_->setVisible(true);
            progress_->setRange(0, 0);
            refreshUi();
        });
        connect(updater_, &Updater::checkFinished, this, [this](bool, const ReleaseInfo&, const QString&) {
            progress_->setVisible(false);
            progress_->setRange(0, 100);
            refreshUi();
        });
        connect(updater_, &Updater::downloadStarted, this, [this](const QString&) {
            progress_->setVisible(true);
            progress_->setRange(0, 100);
            progress_->setValue(0);
            refreshUi();
        });
        connect(updater_, &Updater::downloadProgress, this, [this](qint64 rec, qint64 tot) {
            if (tot > 0) {
                progress_->setRange(0, 100);
                progress_->setValue(int((rec * 100) / tot));
            } else {
                progress_->setRange(0, 0);
            }
        });
        connect(updater_, &Updater::statusChanged, this, [this](const QString& msg) { status_->setText(msg); });
        connect(updater_, &Updater::installFailed, this, [this](const QString& err) {
            progress_->setVisible(false);
            status_->setText("✗ " + err);
            refreshUi();
        });
        connect(updater_, &Updater::archiveSaved, this, [this](const QString& path, const QString&) {
            progress_->setVisible(false);
            status_->setText("Saved verified release archive to: " + path);
            refreshUi();
        });
        connect(updater_, &Updater::installReadyToRestart, this, [this](const QString& msg) {
            progress_->setVisible(false);
            status_->setText(msg);
            QApplication::quit();
        });
    }
    refreshUi();
}

void UpdateDialog::triggerCheck() {
    if (updater_) updater_->checkForUpdates(true);
}

void UpdateDialog::refreshUi() {
    if (!updater_) return;
    autoCheckBox_->blockSignals(true);
    autoCheckBox_->setChecked(updater_->autoCheckEnabled());
    autoCheckBox_->blockSignals(false);
    prereleaseBox_->blockSignals(true);
    prereleaseBox_->setChecked(updater_->includePrereleases());
    prereleaseBox_->blockSignals(false);

    const ReleaseInfo& rel = updater_->latestRelease();
    const QString cur = Updater::currentVersion();
    const QString mode = Updater::detectInstallMode();
    const bool busy = updater_->isBusy();

    if (updater_->updateAvailable() && rel.found) {
        heading_->setText(QString("OpenVLSI %1 is available (installed: v%2)").arg(rel.tagName, cur));
        QString assetLine = rel.assetName.isEmpty()
                                ? QString("No prebuilt binary for %1/%2 on this release.").arg(Updater::currentPlatform(), Updater::currentArch())
                                : QString("Package: %1 (%2) | Verified via %3")
                                      .arg(rel.assetName, formatBytes(rel.assetSize), rel.checksumsName.isEmpty() ? "none" : rel.checksumsName);
        if (mode == "source_build") assetLine += " | Source build: downloads verified archive to Downloads";
        details_->setText(assetLine);
        notes_->setMarkdown(rel.notes.isEmpty() ? QString("No release notes provided.") : rel.notes);
        installBtn_->setText(mode == "source_build" ? "Download Archive" : "Download && Install");
        installBtn_->setEnabled(!busy && !rel.assetUrl.isEmpty() && !rel.checksumsUrl.isEmpty());
        skipBtn_->setEnabled(!busy);
    } else if (rel.found) {
        heading_->setText(QString("OpenVLSI v%1 is up to date").arg(cur));
        details_->setText(QString("Latest release on GitHub: %1 (%2/%3, mode: %4)")
                              .arg(rel.tagName, Updater::currentPlatform(), Updater::currentArch(), mode));
        notes_->setMarkdown(rel.notes.isEmpty() ? QString("You are running the latest release.") : rel.notes);
        installBtn_->setText("Download && Install");
        installBtn_->setEnabled(false);
        skipBtn_->setEnabled(false);
    } else {
        heading_->setText(QString("OpenVLSI v%1").arg(cur));
        details_->setText(QString("Platform: %1/%2 | Install mode: %3").arg(Updater::currentPlatform(), Updater::currentArch(), mode));
        if (notes_->toPlainText().isEmpty()) {
            notes_->setMarkdown("Click **Check Now** to check GitHub Releases (`OpenVLSIcreator/OpenVLSI`) for newer versions.");
        }
        installBtn_->setEnabled(false);
        skipBtn_->setEnabled(false);
    }
    checkBtn_->setEnabled(!busy);
}

}  // namespace app

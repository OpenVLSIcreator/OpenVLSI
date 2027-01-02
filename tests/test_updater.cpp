// test_updater: offline verification of semver parsing, GitHub Releases selection, SHA-256 verification,
// macOS .app & Linux AppImage swap script generation, URL trust policy, and Shell command wiring.
#include "app/shell.h"
#include "app/updater.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>

#include <cstdio>
#include <string>

namespace {
int fails = 0;
void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++fails;
}
}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QTemporaryDir settingsDir;
    qputenv("OPENVLSI_SETTINGS", settingsDir.path().toUtf8());
    QApplication qapp(argc, argv);
    QApplication::setOrganizationName("OpenVLSI");
    QApplication::setApplicationName("OpenVLSI");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());

    using app::Updater;

    // 1. Semver parsing & comparison
    check(Updater::parseVersion("v0.1.2").valid && Updater::parseVersion("0.1.2").patch == 2,
          "parseVersion parses v0.1.2 and 0.1.2");
    check(!Updater::parseVersion("not-a-version").valid, "parseVersion rejects invalid strings");
    check(Updater::compareVersions("v0.1.3", "v0.1.2") > 0, "0.1.3 > 0.1.2");
    check(Updater::compareVersions("0.2.0", "v0.1.9") > 0, "0.2.0 > 0.1.9");
    check(Updater::compareVersions("v0.1.3", "v0.1.3-rc1") > 0, "stable 0.1.3 > prerelease 0.1.3-rc1");
    check(Updater::compareVersions("v0.1.2", "0.1.2") == 0, "v0.1.2 == 0.1.2");
    check(Updater::isNewerVersion("v9.9.9") && !Updater::isNewerVersion("v0.0.1"),
          "isNewerVersion compares against embedded currentVersion");

    // 2. Install mode detection
    check(Updater::detectInstallMode("/Applications/OpenVLSI.app/Contents/MacOS/OpenVLSI", "") == "macos_bundle",
          "detectInstallMode recognizes installed macOS .app bundle");
    check(Updater::detectInstallMode("/tmp/OpenVLSI/build/OpenVLSI.app/Contents/MacOS/OpenVLSI", "") == "source_build",
          "detectInstallMode treats build/OpenVLSI.app as source_build");
    check(Updater::detectInstallMode("/usr/bin/OpenVLSI", "/home/user/OpenVLSI-v0.1.2-linux-x86_64.AppImage") == "linux_appimage",
          "detectInstallMode recognizes Linux APPIMAGE");

    // 3. Trusted URL policy
    check(Updater::isAllowedDownloadUrl(QUrl("https://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.1.3/a.zip")),
          "allows https://github.com release URL");
    check(Updater::isAllowedDownloadUrl(QUrl("https://objects.githubusercontent.com/github-production-release-asset/foo")),
          "allows https://objects.githubusercontent.com CDN URL");
    check(!Updater::isAllowedDownloadUrl(QUrl("http://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.1.3/a.zip")),
          "rejects plain HTTP download URL");
    check(!Updater::isAllowedDownloadUrl(QUrl("https://evil.example.com/OpenVLSI.zip")),
          "rejects untrusted HTTPS host");

    // 4. GitHub Releases JSON selection (draft skip, prerelease filter, macOS .zip preference, Linux .AppImage preference)
    const QByteArray sampleFeed = R"json([
      {
        "tag_name": "v0.9.9",
        "name": "Draft Release",
        "draft": true,
        "prerelease": false,
        "assets": []
      },
      {
        "tag_name": "v0.2.0-rc1",
        "name": "OpenVLSI v0.2.0-rc1",
        "draft": false,
        "prerelease": true,
        "body": "Pre-release notes",
        "html_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/tag/v0.2.0-rc1",
        "assets": [
          {"name": "OpenVLSI-v0.2.0-rc1-macos-arm64.dmg", "size": 52000000, "browser_download_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.2.0-rc1/OpenVLSI-v0.2.0-rc1-macos-arm64.dmg"},
          {"name": "OpenVLSI-v0.2.0-rc1-macos-arm64.zip", "size": 47000000, "browser_download_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.2.0-rc1/OpenVLSI-v0.2.0-rc1-macos-arm64.zip"},
          {"name": "SHA256SUMS.txt", "size": 200, "browser_download_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.2.0-rc1/SHA256SUMS.txt"},
          {"name": "OpenVLSI-v0.2.0-rc1-linux-x86_64.tar.gz", "size": 49000000, "browser_download_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.2.0-rc1/OpenVLSI-v0.2.0-rc1-linux-x86_64.tar.gz"},
          {"name": "OpenVLSI-v0.2.0-rc1-linux-x86_64.AppImage", "size": 51000000, "browser_download_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.2.0-rc1/OpenVLSI-v0.2.0-rc1-linux-x86_64.AppImage"},
          {"name": "OpenVLSI-v0.2.0-rc1-windows-x86_64.zip", "size": 90000000, "browser_download_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.2.0-rc1/OpenVLSI-v0.2.0-rc1-windows-x86_64.zip"},
          {"name": "OpenVLSI-v0.2.0-rc1-windows-x86_64-setup.exe", "size": 60000000, "browser_download_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.2.0-rc1/OpenVLSI-v0.2.0-rc1-windows-x86_64-setup.exe"},
          {"name": "SHA256SUMS-windows.txt", "size": 210, "browser_download_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.2.0-rc1/SHA256SUMS-windows.txt"},
          {"name": "SHA256SUMS-linux.txt", "size": 210, "browser_download_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.2.0-rc1/SHA256SUMS-linux.txt"}
        ]
      },
      {
        "tag_name": "v0.1.5",
        "name": "OpenVLSI v0.1.5 Stable",
        "draft": false,
        "prerelease": false,
        "body": "Stable notes",
        "html_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/tag/v0.1.5",
        "assets": [
          {"name": "OpenVLSI-v0.1.5-macos-arm64.zip", "size": 46000000, "browser_download_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.1.5/OpenVLSI-v0.1.5-macos-arm64.zip"},
          {"name": "SHA256SUMS.txt", "size": 190, "browser_download_url": "https://github.com/OpenVLSIcreator/OpenVLSI/releases/download/v0.1.5/SHA256SUMS.txt"}
        ]
      }
    ])json";

    const auto macPre = Updater::selectRelease(sampleFeed, true, "macos", "arm64");
    check(macPre.found && macPre.tagName == "v0.2.0-rc1" &&
              macPre.assetName == "OpenVLSI-v0.2.0-rc1-macos-arm64.zip" &&
              macPre.checksumsName == "SHA256SUMS.txt",
          "selectRelease picks newest non-draft prerelease .zip + SHA256SUMS.txt on macOS arm64");

    const auto macStable = Updater::selectRelease(sampleFeed, false, "macos", "arm64");
    check(macStable.found && macStable.tagName == "v0.1.5" && !macStable.prerelease,
          "selectRelease skips prereleases when includePrereleases=false");

    const auto linPre = Updater::selectRelease(sampleFeed, true, "linux", "x86_64");
    check(linPre.found && linPre.assetName == "OpenVLSI-v0.2.0-rc1-linux-x86_64.AppImage" &&
              linPre.checksumsName == "SHA256SUMS-linux.txt",
          "selectRelease prefers .AppImage + SHA256SUMS-linux.txt on Linux x86_64");
    const auto winPre = Updater::selectRelease(sampleFeed, true, "windows", "x86_64");
    check(winPre.found && winPre.assetName == "OpenVLSI-v0.2.0-rc1-windows-x86_64-setup.exe" && winPre.checksumsName == "SHA256SUMS-windows.txt",
          "and the installer + SHA256SUMS-windows.txt on Windows");

    // 5. SHA-256 manifest parsing and file verification
    QTemporaryDir tmp;
    const QString payloadPath = tmp.filePath("OpenVLSI-v0.2.0-rc1-macos-arm64.zip");
    {
        QFile f(payloadPath);
        f.open(QIODevice::WriteOnly);
        f.write("openvlsi-verified-payload-bytes");
    }
    const QString goodHash = QString::fromLatin1(
        QCryptographicHash::hash("openvlsi-verified-payload-bytes", QCryptographicHash::Sha256).toHex());
    const QString sums = goodHash + "  OpenVLSI-v0.2.0-rc1-macos-arm64.zip\n"
                         "0000000000000000000000000000000000000000000000000000000000000000  other.dmg\n";
    check(Updater::parseSha256Sums(sums, "OpenVLSI-v0.2.0-rc1-macos-arm64.zip") == goodHash,
          "parseSha256Sums matches asset filename");
    QString actualHex;
    check(Updater::verifyFileSha256(payloadPath, goodHash, &actualHex) && actualHex == goodHash,
          "verifyFileSha256 succeeds on exact match");
    check(!Updater::verifyFileSha256(payloadPath, QString(64, 'a')),
          "verifyFileSha256 rejects tampered/wrong digest");

    // 6. Swap scripts include PID wait, rollback, and proper quoting for paths with spaces
    const QString macScript = Updater::buildMacBundleSwapScript("/tmp/stage dir/OpenVLSI.app", "/Applications/OpenVLSI.app", 4242);
    check(macScript.contains("PID=4242") && macScript.contains("xattr -dr com.apple.quarantine") &&
              macScript.contains("mv \"$BACKUP\" \"$TARGET\"") && macScript.contains("'/tmp/stage dir/OpenVLSI.app'"),
          "macOS bundle swap script waits on PID, backs up with rollback, clears quarantine, quotes spaces");
    const QString linScript = Updater::buildLinuxAppImageSwapScript("/tmp/dl/new.AppImage", "/home/user/My Apps/OpenVLSI.AppImage", 5151);
    check(linScript.contains("PID=5151") && linScript.contains("chmod +x") &&
              linScript.contains("'/home/user/My Apps/OpenVLSI.AppImage'"),
          "Linux AppImage swap script waits on PID, sets executable bit, quotes spaces");

    // 7. Live Shell + Session MCP command wiring (offline)
    const QString wsFile = tmp.filePath("ws.libs");
    app::Session session(wsFile);
    app::Shell shell(session);
    const QJsonObject st0 = session.call("update_status").value.toObject();
    check(st0["current_version"].toString() == Updater::currentVersion() &&
              st0["install_mode"].toString() == "source_build",
          "update_status reports current_version and install_mode");

    const QJsonObject checked = session.call("update_check", {
        {"releases_json", QString::fromUtf8(sampleFeed)},
        {"include_prereleases", true},
        {"platform", "macos"},
        {"arch", "arm64"},
    }).value.toObject();
    check(checked["update_available"].toBool() &&
              checked["latest"].toObject()["tag_name"].toString() == "v0.2.0-rc1",
          "update_check offline evaluation detects newer release");

    auto* pill = shell.findChild<QToolButton*>();
    bool pillVisible = false;
    for (QToolButton* b : shell.findChildren<QToolButton*>()) {
        if (b->accessibleName() == "Update available") {
            pill = b;
            pillVisible = !b->isHidden() && b->text().contains("v0.2.0-rc1");
        }
    }
    check(pill && pillVisible, "status bar Update pill appears when a newer version is detected");

    session.call("update_prefs", {{"skipped_version", "0.2.0-rc1"}, {"auto_check", false}});
    check(pill && pill->isHidden(), "skipping version hides the status bar Update pill");
    const QJsonObject st1 = session.call("update_status").value.toObject();
    check(!st1["auto_check"].toBool() && st1["skipped_version"].toString() == "0.2.0-rc1",
          "update_prefs persists auto_check and skipped_version");

    const auto dlgOpen = session.call("ui_update_check", {{"visible", true}, {"check", false}});
    const auto dlgClose = session.call("ui_update_check", {{"visible", false}});
    check(dlgOpen.ok && dlgClose.ok, "ui_update_check opens and hides UpdateDialog cleanly");

    std::printf("%s (%d failure%s)\n", fails == 0 ? "ALL PASSED" : "FAILED", fails, fails == 1 ? "" : "s");
    return fails == 0 ? 0 : 1;
}

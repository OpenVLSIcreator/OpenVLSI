#pragma once
// Tiny Tapeout-compatible external pipeline wrapper (Apache-2.0).
// Drives an external TinyTapeout/tt-support-tools checkout (tt_tool.py, precheck/precheck.py)
// and optional LibreLane/Docker hardening, or exports a free GitHub Actions gds.yaml workflow
// referencing TinyTapeout/tt-gds-action.
// Note: Not affiliated with or endorsed by Tiny Tapeout (Apache-2.0 Section 6).
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace flow {

struct TtInfoYaml {
    bool valid = false;
    QString title;
    QString author;
    QString topModule;
    QString tiles;       // e.g. "1x1", "1x2", "2x2"
    QString clockHz;
    QStringList sourceFiles;
    QStringList errors;

    QJsonObject toJson() const;
};

struct TtEnvironment {
    bool hasDocker = false;
    bool dockerRunning = false;
    QString dockerPath;
    bool hasGit = false;
    QString gitPath;
    bool hasPython3 = false;
    QString python3Path;
    bool hasTtTools = false;
    QString ttToolsDir;
    bool hasPrecheckScript = false;

    QJsonObject toJson() const;
};

struct TtCommandSpec {
    QString step;        // "clone_tools" | "create_user_config" | "harden" | "create_png" | "precheck"
    QString program;
    QStringList args;
    QString workDir;

    QString displayLine() const;
    QJsonObject toJson() const;
};

struct TtCheckItem {
    QString name;
    bool pass = false;
    QString detail;
    double seconds = -1;  // how long it took; less than 0: not said

    QJsonObject toJson() const;
};

// Where the shuttle's own check finds what it needs; what is left empty is looked for
struct TtPlaces {
    QString tools;     // the TinyTapeout/tt-support-tools folder
    QString python;    // a Python that has precheck/requirements.txt installed
    QString pdkRoot;   // the folder that holds sky130A or ihp-sg13g2
    QString programs;  // a folder with klayout and magic, where they are not on the PATH
};

// The shuttle's own check (precheck/precheck.py), ready to be started: what it needs and whether that is there, of this computer and of the project
struct TtPrecheck {
    QList<TtCheckItem> computer, project;
    TtPlaces found;
    TtCommandSpec command;
    QMap<QString, QString> env;  // on top of this process's own
    QString results;             // the file its verdicts are written to, check by check
    bool ready() const;
};
TtPrecheck planTtPrecheck(const QString& projectDir, const QString& pdk, const TtPlaces& given = {});
// The verdicts of a finished check; none when the file is not there, does not read, or is older than `since` (another run's)
QList<TtCheckItem> readTtResults(const QString& file, const QDateTime& since = {});

struct TtRunResult {
    bool ok = false;
    bool dryRun = false;
    int exitCode = -1;
    QString mode;        // "local_native" | "local_docker" | "dry_run"
    QString summary;
    TtInfoYaml info;
    QList<TtCommandSpec> commands;
    QList<TtCheckItem> checks;
    QString rawOutput;

    QJsonObject toJson() const;
};

TtInfoYaml parseTtInfoYaml(const QString& yamlText);
TtEnvironment detectTtEnvironment(const QString& projectDir, const QString& ttToolsDirOverride = {}, bool probeDockerDaemon = true);
QList<TtCommandSpec> buildTtCommands(const QString& projectDir, const QString& pdk, const QString& ttToolsDir,
                                     bool includeHarden = true, bool includePng = false, bool useDocker = false,
                                     const QString& dockerImage = {});
QList<TtCheckItem> parseTtPrecheckOutput(const QString& output);
QString generateTtGdsWorkflowYaml(const QString& shuttleTag = QStringLiteral("ttsky27a"),
                                  const QString& pdk = QStringLiteral("sky130A"));
bool writeTtGdsWorkflow(const QString& projectDir, const QString& shuttleTag, const QString& pdk,
                        QString* outPath = nullptr, QString* error = nullptr);
TtRunResult runTtPipeline(const QString& projectDir, const QString& pdk = QStringLiteral("sky130A"),
                          const QString& ttToolsDirOverride = {}, bool includeHarden = false,
                          bool useDocker = false, bool dryRun = true, const QString& dockerImage = {},
                          int timeoutMs = 600000, const TtPlaces& places = {});

}  // namespace flow

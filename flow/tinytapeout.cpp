#include "flow/tinytapeout.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QXmlStreamReader>

#include <algorithm>

namespace flow {

namespace {

constexpr const char* kTtSupportRepo = "https://github.com/TinyTapeout/tt-support-tools.git";
constexpr const char* kDefaultDockerImage = "ghcr.io/librelane/librelane:latest";

QString stripQuotes(const QString& s) {
    QString t = s.trimmed();
    if (t.size() >= 2 && ((t.front() == '"' && t.back() == '"') || (t.front() == '\'' && t.back() == '\''))) {
        t = t.mid(1, t.size() - 2);
    }
    return t.trimmed();
}

QString stripInlineComment(const QString& line) {
    bool inSingle = false, inDouble = false;
    for (int i = 0; i < line.size(); ++i) {
        const QChar c = line[i];
        if (c == '\'' && !inDouble) inSingle = !inSingle;
        else if (c == '"' && !inSingle) inDouble = !inDouble;
        else if (c == '#' && !inSingle && !inDouble) return line.left(i);
    }
    return line;
}

QString findExe(const QString& name) {
    QString p = QStandardPaths::findExecutable(name);
    if (p.isEmpty()) p = QStandardPaths::findExecutable(name, {"/opt/homebrew/bin", "/usr/local/bin", "/usr/bin"});
    return p;
}

QString shellDisplayArg(const QString& a) {
    if (a.contains(' ') || a.contains('\t') || a.contains('"')) return "\"" + a + "\"";
    return a;
}

}  // namespace

QJsonObject TtInfoYaml::toJson() const {
    QJsonArray src, err;
    for (const QString& f : sourceFiles) src.append(f);
    for (const QString& e : errors) err.append(e);
    return {
        {"valid", valid},
        {"title", title},
        {"author", author},
        {"top_module", topModule},
        {"tiles", tiles},
        {"clock_hz", clockHz},
        {"source_files", src},
        {"errors", err},
    };
}

QJsonObject TtEnvironment::toJson() const {
    return {
        {"has_docker", hasDocker},
        {"docker_running", dockerRunning},
        {"docker_path", dockerPath},
        {"has_git", hasGit},
        {"git_path", gitPath},
        {"has_python3", hasPython3},
        {"python3_path", python3Path},
        {"has_tt_tools", hasTtTools},
        {"tt_tools_dir", ttToolsDir},
        {"has_precheck_script", hasPrecheckScript},
        {"tools_repo", QString::fromLatin1(kTtSupportRepo)},
        {"license", QStringLiteral("Apache-2.0")},
    };
}

QString TtCommandSpec::displayLine() const {
    QStringList parts;
    parts << shellDisplayArg(program);
    for (const QString& a : args) parts << shellDisplayArg(a);
    return parts.join(' ');
}

QJsonObject TtCommandSpec::toJson() const {
    QJsonArray arr;
    for (const QString& a : args) arr.append(a);
    return {
        {"step", step},
        {"program", program},
        {"args", arr},
        {"work_dir", workDir},
        {"command", displayLine()},
    };
}

QJsonObject TtRunResult::toJson() const {
    QJsonArray cmds, chks;
    for (const auto& c : commands) cmds.append(c.toJson());
    for (const auto& k : checks) chks.append(k.toJson());
    return {
        {"ok", ok},
        {"dry_run", dryRun},
        {"exit_code", exitCode},
        {"mode", mode},
        {"summary", summary},
        {"info", info.toJson()},
        {"commands", cmds},
        {"checks", chks},
        {"raw_output", rawOutput},
        {"attribution", QStringLiteral("Compatible with Tiny Tapeout tt-support-tools (Apache-2.0); not affiliated with or endorsed by Tiny Tapeout.")},
    };
}

TtInfoYaml parseTtInfoYaml(const QString& yamlText) {
    TtInfoYaml info;
    bool inSourceFiles = false;
    int sourceIndent = -1;

    for (const QString& rawLine : yamlText.split('\n')) {
        const QString noComment = stripInlineComment(rawLine);
        if (noComment.trimmed().isEmpty()) continue;

        int indent = 0;
        while (indent < noComment.size() && noComment[indent] == ' ') ++indent;
        const QString trimmed = noComment.trimmed();

        if (inSourceFiles) {
            if (trimmed.startsWith('-')) {
                const QString item = stripQuotes(trimmed.mid(1));
                if (!item.isEmpty()) info.sourceFiles.append(item);
                continue;
            }
            if (indent <= sourceIndent) inSourceFiles = false;
        }

        const int colon = trimmed.indexOf(':');
        if (colon <= 0) continue;
        const QString key = trimmed.left(colon).trimmed();
        const QString val = trimmed.mid(colon + 1).trimmed();

        if (key == "title" && info.title.isEmpty()) info.title = stripQuotes(val);
        else if (key == "author" && info.author.isEmpty()) info.author = stripQuotes(val);
        else if (key == "top_module") info.topModule = stripQuotes(val);
        else if (key == "tiles") info.tiles = stripQuotes(val);
        else if (key == "clock_hz") info.clockHz = stripQuotes(val);
        else if (key == "source_files") {
            if (val.startsWith('[') && val.endsWith(']')) {
                const QString inside = val.mid(1, val.size() - 2);
                for (const QString& part : inside.split(',')) {
                    const QString item = stripQuotes(part);
                    if (!item.isEmpty()) info.sourceFiles.append(item);
                }
            } else {
                inSourceFiles = true;
                sourceIndent = indent;
            }
        }
    }

    static const QRegularExpression topRx(QStringLiteral("^tt_um_[A-Za-z0-9_]+$"));
    static const QRegularExpression tilesRx(QStringLiteral("^[1-9][0-9]*x[1-9][0-9]*$"));
    if (info.topModule.isEmpty()) info.errors.append("missing top_module");
    else if (!topRx.match(info.topModule).hasMatch()) info.errors.append("top_module must start with tt_um_ (got '" + info.topModule + "')");

    if (info.tiles.isEmpty()) info.errors.append("missing tiles");
    else if (!tilesRx.match(info.tiles).hasMatch()) info.errors.append("invalid tiles spec '" + info.tiles + "' (expected e.g. 1x1, 1x2)");

    if (info.sourceFiles.isEmpty()) info.errors.append("missing source_files");
    for (const QString& sf : info.sourceFiles) {
        if (sf.contains("..") || QDir::isAbsolutePath(sf)) {
            info.errors.append("source_files entry must be a safe relative path: " + sf);
        }
    }

    info.valid = info.errors.isEmpty();
    return info;
}

TtEnvironment detectTtEnvironment(const QString& projectDir, const QString& ttToolsDirOverride, bool probeDockerDaemon) {
    TtEnvironment env;
    env.dockerPath = findExe("docker");
    env.hasDocker = !env.dockerPath.isEmpty();
#if QT_CONFIG(process)
    if (env.hasDocker && probeDockerDaemon) {
        QProcess p;
        p.start(env.dockerPath, {"info", "--format", "{{.ServerVersion}}"});
        env.dockerRunning = p.waitForFinished(3000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    }
#endif
    env.gitPath = findExe("git");
    env.hasGit = !env.gitPath.isEmpty();
    env.python3Path = findExe("python3");
    env.hasPython3 = !env.python3Path.isEmpty();

    QString toolsDir = ttToolsDirOverride.trimmed();
    if (toolsDir.isEmpty() && !projectDir.trimmed().isEmpty()) {
        toolsDir = QDir(projectDir).filePath("tt");
    }
    env.ttToolsDir = toolsDir;
    if (!toolsDir.isEmpty()) {
        env.hasTtTools = QFileInfo::exists(QDir(toolsDir).filePath("tt_tool.py"));
        env.hasPrecheckScript = QFileInfo::exists(QDir(toolsDir).filePath("precheck/precheck.py"));
    }
    return env;
}

QList<TtCommandSpec> buildTtCommands(const QString& projectDir, const QString& pdk, const QString& ttToolsDir,
                                     bool includeHarden, bool includePng, bool useDocker, const QString& dockerImage) {
    QList<TtCommandSpec> cmds;
    const QString absProj = QFileInfo(projectDir).absoluteFilePath();
    const QString tools = ttToolsDir.trimmed().isEmpty() ? QDir(absProj).filePath("tt") : QFileInfo(ttToolsDir).absoluteFilePath();
    const QString safePdk = pdk.trimmed().isEmpty() ? QStringLiteral("sky130A") : pdk.trimmed();
    const QString img = dockerImage.trimmed().isEmpty() ? QString::fromLatin1(kDefaultDockerImage) : dockerImage.trimmed();

    if (!QFileInfo::exists(QDir(tools).filePath("tt_tool.py"))) {
        cmds.append({"clone_tools", "git", {"clone", "--depth", "1", QString::fromLatin1(kTtSupportRepo), tools}, absProj});
    }

    const auto toolCmd = [&](const QString& step, const QStringList& toolArgs) -> TtCommandSpec {
        if (useDocker) {
            QStringList dargs = {"run", "--rm", "-v", absProj + ":/work", "-w", "/work"};
            if (!tools.startsWith(absProj + "/")) dargs << "-v" << (tools + ":/work/tt:ro");
            dargs << img << "python3" << "/work/tt/tt_tool.py";
            dargs << toolArgs;
            return {step, "docker", dargs, absProj};
        }
        QStringList args;
        args << QDir(tools).filePath("tt_tool.py");
        args << toolArgs;
        return {step, "python3", args, absProj};
    };

    if (includeHarden) cmds.append(toolCmd("create_user_config", {"--pdk", safePdk, "--create-user-config"}));  // (it writes into src: the check alone leaves the project as it is)
    if (includeHarden) cmds.append(toolCmd("harden", {"--pdk", safePdk, "--harden"}));
    if (includePng) cmds.append(toolCmd("create_png", {"--pdk", safePdk, "--create-png"}));

    // Official precheck.py expects --gds <file.gds> --tech <pdk> run from tt/precheck so ../tech/<pdk> resolves.
    QString gdsPath = QDir(absProj).filePath("tt_submission/project.gds");
    QFile infoFile(QDir(absProj).filePath("info.yaml"));
    if (infoFile.open(QIODevice::ReadOnly)) {
        const TtInfoYaml parsed = parseTtInfoYaml(QString::fromUtf8(infoFile.readAll()));
        if (!parsed.topModule.isEmpty()) gdsPath = QDir(absProj).filePath("tt_submission/" + parsed.topModule + ".gds");
    }
    const QString precheckDir = QDir(tools).filePath("precheck");
    if (useDocker) {
        const QString gdsInDocker = "/work/tt_submission/" + QFileInfo(gdsPath).fileName();
        QStringList dargs = {"run", "--rm", "-v", absProj + ":/work", "-w", "/work/tt/precheck"};
        if (!tools.startsWith(absProj + "/")) dargs << "-v" << (tools + ":/work/tt:ro");
        dargs << img << "python3" << "/work/tt/precheck/precheck.py" << "--gds" << gdsInDocker << "--tech" << safePdk;
        cmds.append({"precheck", "docker", dargs, precheckDir});
    } else {
        cmds.append({"precheck", "python3", {QDir(precheckDir).filePath("precheck.py"), "--gds", gdsPath, "--tech", safePdk}, precheckDir});
    }
    return cmds;
}

QList<TtCheckItem> parseTtPrecheckOutput(const QString& output) {
    QList<TtCheckItem> items;
    static const QRegularExpression passRx(R"(^\s*(?:PASS|OK|\[PASS\]|\[OK\]|✓)\s+[:\-]?\s*([A-Za-z0-9_.\- /]+?)(?:\s*[:\-]\s*(.*))?$)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression failRx(R"(^\s*(?:FAIL|ERROR|\[FAIL\]|\[ERROR\]|✗)\s+[:\-]?\s*([A-Za-z0-9_.\- /]+?)(?:\s*[:\-]\s*(.*))?$)", QRegularExpression::CaseInsensitiveOption);

    for (const QString& line : output.split('\n')) {
        const QString s = line.trimmed();
        if (s.isEmpty()) continue;
        if (auto m = passRx.match(s); m.hasMatch()) {
            items.append({m.captured(1).trimmed(), true, m.captured(2).trimmed()});
        } else if (auto m = failRx.match(s); m.hasMatch()) {
            items.append({m.captured(1).trimmed(), false, m.captured(2).trimmed()});
        }
    }

    // Fallback: JSON report if precheck emits one
    if (items.isEmpty()) {
        const int brace = output.indexOf('{');
        const int endBrace = output.lastIndexOf('}');
        if (brace >= 0 && endBrace > brace) {
            const QJsonDocument doc = QJsonDocument::fromJson(output.mid(brace, endBrace - brace + 1).toUtf8());
            if (doc.isObject()) {
                const QJsonObject obj = doc.object();
                for (auto it = obj.begin(); it != obj.end(); ++it) {
                    if (it.value().isBool()) items.append({it.key(), it.value().toBool(), it.value().toBool() ? "pass" : "fail"});
                }
            }
        }
    }
    return items;
}

QString generateTtGdsWorkflowYaml(const QString& shuttleTag, const QString& pdk) {
    const QString tag = shuttleTag.trimmed().isEmpty()
                            ? (pdk.contains("ihp", Qt::CaseInsensitive) ? QStringLiteral("ttihp26a") : QStringLiteral("ttsky27a"))
                            : shuttleTag.trimmed();
    return QString(
        "# Free GitHub Actions workflow compatible with Tiny Tapeout (Apache-2.0).\n"
        "# Runs GDS generation and precheck at $0 on public GitHub repos; no shuttle payment required.\n"
        "# Not affiliated with or endorsed by Tiny Tapeout.\n"
        "name: gds\n"
        "\n"
        "on:\n"
        "  push:\n"
        "  workflow_dispatch:\n"
        "\n"
        "jobs:\n"
        "  gds:\n"
        "    name: Generate GDS & Precheck\n"
        "    runs-on: ubuntu-latest\n"
        "    steps:\n"
        "      - name: Checkout repository\n"
        "        uses: actions/checkout@v4\n"
        "\n"
        "      - name: Generate GDS and run precheck\n"
        "        uses: TinyTapeout/tt-gds-action@%1\n"
    ).arg(tag);
}

bool writeTtGdsWorkflow(const QString& projectDir, const QString& shuttleTag, const QString& pdk,
                        QString* outPath, QString* error) {
    if (projectDir.trimmed().isEmpty() || !QDir(projectDir).exists()) {
        if (error) *error = "project directory does not exist: " + projectDir;
        return false;
    }
    const QString wfDir = QDir(projectDir).filePath(".github/workflows");
    if (!QDir().mkpath(wfDir)) {
        if (error) *error = "cannot create workflow directory: " + wfDir;
        return false;
    }
    const QString path = QDir(wfDir).filePath("gds.yaml");
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = "cannot write workflow file: " + path;
        return false;
    }
    f.write(generateTtGdsWorkflowYaml(shuttleTag, pdk).toUtf8());
    f.close();
    if (outPath) *outPath = path;
    return true;
}

QJsonObject TtCheckItem::toJson() const {
    QJsonObject o{{"name", name}, {"pass", pass}, {"detail", detail}};
    if (seconds >= 0) o["seconds"] = seconds;
    return o;
}

bool TtPrecheck::ready() const {
    const auto there = [](const TtCheckItem& i) { return i.pass; };
    return std::all_of(computer.begin(), computer.end(), there) && std::all_of(project.begin(), project.end(), there);
}

TtPrecheck planTtPrecheck(const QString& projectDir, const QString& pdk, const TtPlaces& given) {
    TtPrecheck out;
    const QString tech = pdk.trimmed().isEmpty() ? QStringLiteral("sky130A") : pdk.trimmed(), project = QFileInfo(projectDir).absoluteFilePath(), home = QDir::homePath();
    const auto firstWith = [](const QStringList& folders, const QString& file) {
        for (const QString& f : folders) if (!f.isEmpty() && QFileInfo::exists(QDir(f).filePath(file))) return QDir(f).absolutePath();
        return QString();
    };
    // this computer
    const QString tools = firstWith(given.tools.isEmpty() ? QStringList{projectDir.isEmpty() ? QString() : project + "/tt", qEnvironmentVariable("TT_TOOLS")} : QStringList{given.tools}, "precheck/precheck.py");
    out.found.tools = tools;
    out.computer.append({"Tiny Tapeout's own tools", !tools.isEmpty(), !tools.isEmpty() ? tools : "Not found" + (given.tools.isEmpty() ? QString() : " in " + given.tools) +
                         ". Get them with: git clone https://github.com/TinyTapeout/tt-support-tools"});
    QString python = given.python;
    if (python.isEmpty() && !tools.isEmpty())
        for (const QString& at : {tools + "/venv", tools + "/.venv", tools + "/../venv", tools + "/../../venv"})
            for (const char* there : {"/bin/python3", "/Scripts/python.exe"})  // (the second is Windows')
                if (python.isEmpty() && QFileInfo(at + there).isExecutable()) python = QDir::cleanPath(at + there);
    if (python.isEmpty()) python = findExe("python3");
    out.found.python = python;
    bool has = false;
#if QT_CONFIG(process)
    if (!python.isEmpty()) {
        QProcess p;
        p.start(python, {"-c", "import gdstk, klayout.db, yaml"});
        has = p.waitForFinished(15000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    }
#endif
    out.computer.append({"Python, with the packages they use", has, has ? python : (python.isEmpty() ? QString("no python3") : python + " lacks them") + ". Get them with: python3 -m venv venv, then venv/bin/pip install -r " +
                         (tools.isEmpty() ? QString("tt-support-tools") : tools) + "/precheck/requirements.txt"});
    const auto program = [&](const QString& name) {
        const QString own = given.programs.isEmpty() ? QString() : QDir(given.programs).filePath(name);
        return !own.isEmpty() && QFileInfo(own).isExecutable() ? own : findExe(name);
    };
    QStringList path;
    if (!python.isEmpty()) path << QFileInfo(python).absolutePath();
    for (const auto& [name, title] : {std::pair{"klayout", "KLayout"}, {"magic", "Magic"}}) {
        if (QString(name) == "magic" && tech != "sky130A" && !tech.startsWith("gf180")) continue;  // (its rules are checked for SkyWater's process)
        const QString at = program(name);
        out.computer.append({title, !at.isEmpty(), !at.isEmpty() ? at : QString(name) + " is not on the PATH: install it, or say which folder it is in"});
        if (!at.isEmpty()) path << QFileInfo(at).absolutePath();
    }
    QStringList roots = given.pdkRoot.isEmpty() ? QStringList{qEnvironmentVariable("PDK_ROOT"), home + "/.ciel", home + "/.volare"} : QStringList{given.pdkRoot};
    if (given.pdkRoot.isEmpty())
        for (const QString& kept : {home + "/.ciel/ciel/", home + "/.volare/volare/"}) {
            const QDir versions(kept + (tech.startsWith("sky130") ? QString("sky130") : tech) + "/versions");
            for (const QString& v : versions.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time)) roots << versions.filePath(v);
        }
    const QString root = firstWith(roots, tech + "/libs.tech");
    out.found.pdkRoot = root;
    out.found.programs = given.programs;
    out.computer.append({"The process's files (" + tech + ")", !root.isEmpty(), !root.isEmpty() ? root : "no folder holds " + tech + "/libs.tech. Get them with: pip install ciel, then ciel enable --pdk-family " +
                         (tech.startsWith("sky130") ? QString("sky130") : tech) + " and the version Tiny Tapeout names"});
    // the project
    QFile file(project + "/info.yaml");
    const TtInfoYaml info = !projectDir.isEmpty() && file.open(QIODevice::ReadOnly) ? parseTtInfoYaml(QString::fromUtf8(file.readAll())) : TtInfoYaml{};
    const bool read = file.isOpen();
    out.project.append({"info.yaml", info.valid, info.valid ? info.title + ", " + info.tiles + " tiles" : read ? info.errors.join("; ") : "there is none in " + (projectDir.isEmpty() ? QString("the project") : project)});
    const QString top = info.topModule;
    const QString folder = top.isEmpty() ? QString() : firstWith({project + "/tt_submission", project + "/gds"}, top + ".gds");
    const QString gds = folder.isEmpty() ? QString() : folder + "/" + top + ".gds";
    const auto named = [&](const QString& title, const QStringList& at, const QString& none) {
        for (const QString& f : at) if (!folder.isEmpty() && QFileInfo::exists(f)) return out.project.append({title, true, QDir::cleanPath(f)});
        out.project.append({title, false, none});
    };
    const QString what = top.isEmpty() ? QString("the top module") : top;
    named("The layout", {gds}, "no " + what + ".gds in tt_submission or gds");
    named("Its outline and pins", {folder + "/" + top + ".lef", folder + "/../lef/" + top + ".lef"}, "no " + what + ".lef beside the layout, or in lef");
    named("Its netlist", {folder + "/" + top + ".v"}, "no " + what + ".v beside the layout");

    out.command = {"precheck", python, {tools + "/precheck/precheck.py", "--gds", gds, "--tech", tech}, tools + "/precheck"};
    out.env["PDK_ROOT"] = root;
    out.env["PDK"] = tech;
    path.removeDuplicates();
    out.env["PATH"] = (path << qEnvironmentVariable("PATH")).join(QDir::listSeparator());
    out.env["PYTHONUNBUFFERED"] = "1";  // (what it does is seen as it does it)
    out.results = tools + "/precheck/reports/results.xml";
    return out;
}

QList<TtCheckItem> readTtResults(const QString& file, const QDateTime& since) {
    QList<TtCheckItem> out;
    QFile f(file);
    if ((since.isValid() && QFileInfo(file).lastModified() < since) || !f.open(QIODevice::ReadOnly)) return out;
    QXmlStreamReader xml(&f);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == u"testcase") {
            bool said = false;
            const double took = xml.attributes().value("time").toDouble(&said);
            out.append({xml.attributes().value("name").toString(), true, QString(), said ? took : -1});
        } else if (xml.isStartElement() && (xml.name() == u"error" || xml.name() == u"failure") && !out.isEmpty()) {
            out.last().pass = false;
            out.last().detail = xml.attributes().value("message").toString();
        }
    }
    return xml.hasError() ? QList<TtCheckItem>() : out;
}

TtRunResult runTtPipeline(const QString& projectDir, const QString& pdk, const QString& ttToolsDirOverride,
                          bool includeHarden, bool useDocker, bool dryRun, const QString& dockerImage, int timeoutMs, const TtPlaces& places) {
    TtRunResult res;
    res.dryRun = dryRun;
    res.mode = dryRun ? QStringLiteral("dry_run") : (useDocker ? QStringLiteral("local_docker") : QStringLiteral("local_native"));

    const QString infoPath = QDir(projectDir).filePath("info.yaml");
    QFile infoFile(infoPath);
    if (infoFile.open(QIODevice::ReadOnly)) {
        res.info = parseTtInfoYaml(QString::fromUtf8(infoFile.readAll()));
    } else {
        res.info.errors.append("missing info.yaml at " + infoPath);
    }

    const TtEnvironment env = detectTtEnvironment(projectDir, ttToolsDirOverride, !dryRun);
    res.commands = buildTtCommands(projectDir, pdk, env.ttToolsDir, includeHarden, false, useDocker, dockerImage);

    if (!res.info.valid) {
        res.ok = false;
        res.summary = "info.yaml validation failed: " + res.info.errors.join("; ");
        return res;
    }

    if (dryRun) {
        res.ok = true;
        res.exitCode = 0;
        res.checks.append({"info_yaml", true, res.info.topModule + " (" + res.info.tiles + ")"});
        res.summary = QString("Dry-run plan ready (%1 step(s)) for %2 (%3, %4).")
                          .arg(res.commands.size()).arg(res.info.topModule, res.info.tiles, pdk);
        return res;
    }

    if (useDocker && (!env.hasDocker || !env.dockerRunning)) {
        res.ok = false;
        res.summary = env.hasDocker ? "Docker is installed but daemon is not running; start Docker Desktop or pass dry_run=true."
                                    : "Docker is not installed; install Docker or export free GitHub Actions gds.yaml.";
        return res;
    }

#if !QT_CONFIG(process)
    (void)timeoutMs;
    res.ok = false;
    res.summary = "Programs do not run in the browser: export the free GitHub Actions gds.yaml, or use the desktop app.";
    return res;
#else
    QString combined;
    TtPlaces where = places;
    if (where.tools.isEmpty()) where.tools = ttToolsDirOverride;
    const TtPrecheck plan = planTtPrecheck(projectDir, pdk, where);
    const QDateTime since = QDateTime::currentDateTime().addSecs(-1);
    for (TtCommandSpec cmd : res.commands) {
        if (cmd.step == "clone_tools") {  // (a download is asked for, not made on the way)
            res.summary = plan.computer.first().detail;
            return res;
        }
        QProcess proc;
        if (cmd.step == "precheck" && !useDocker) {
            QStringList lacks;
            for (const auto& i : plan.computer + plan.project) if (!i.pass) lacks << i.name + ": " + i.detail;
            if (!lacks.isEmpty()) {
                res.summary = "The check cannot run yet. " + lacks.join("; ");
                res.rawOutput = combined;
                return res;
            }
            cmd = plan.command;
            QProcessEnvironment e = QProcessEnvironment::systemEnvironment();
            for (auto it = plan.env.begin(); it != plan.env.end(); ++it) e.insert(it.key(), it.value());
            proc.setProcessEnvironment(e);
        }
        proc.setWorkingDirectory(cmd.workDir);
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(cmd.program, cmd.args);
        if (!proc.waitForStarted(10000)) {
            res.ok = false;
            res.summary = "failed to start " + cmd.program + " (" + cmd.step + ")";
            res.rawOutput = combined;
            return res;
        }
        if (!proc.waitForFinished(timeoutMs)) {
            proc.kill();
            res.ok = false;
            res.summary = cmd.step + " timed out";
            res.rawOutput = combined + QString::fromUtf8(proc.readAll());
            return res;
        }
        const QString out = QString::fromUtf8(proc.readAll());
        combined += "=== " + cmd.step + " ===\n" + out + "\n";
        res.exitCode = proc.exitCode();
        if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
            res.ok = false;
            res.checks = useDocker ? QList<TtCheckItem>() : readTtResults(plan.results, since);
            if (res.checks.isEmpty()) res.checks = parseTtPrecheckOutput(combined);
            res.summary = QString("%1 failed (exit %2)").arg(cmd.step).arg(proc.exitCode());
            res.rawOutput = combined;
            return res;
        }
    }

    res.checks = readTtResults(useDocker ? QDir(env.ttToolsDir).filePath("precheck/reports/results.xml") : plan.results, since);
    if (res.checks.isEmpty()) res.checks = parseTtPrecheckOutput(combined);
    res.rawOutput = combined;
    bool anyFail = false;
    for (const TtCheckItem& k : res.checks) if (!k.pass) anyFail = true;
    if (res.checks.isEmpty()) {  // nothing read is nothing passed
        res.summary = "The check ended without saying what it found.";
        return res;
    }
    res.ok = !anyFail;
    res.summary = res.ok ? QString("Tiny Tapeout pipeline passed for %1 (%2 checks parsed).").arg(res.info.topModule).arg(res.checks.size())
                         : QString("Tiny Tapeout precheck reported failures for %1.").arg(res.info.topModule);
    return res;
#endif
}

}  // namespace flow

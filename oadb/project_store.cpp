#include "oadb/project_store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTimeZone>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace oadb {

namespace {

namespace fs = std::filesystem;

constexpr const char* kManifestFileName = "project.index.json";
constexpr const char* kKnownLibProps[] = {"tech", "metersPerDbu", "layers", "kit", "lesson", "role"};

QString qs(const std::string& s) { return QString::fromStdString(s); }
std::string ss(const QString& s) { return s.toStdString(); }

std::string unquoteJsonString(const std::string& jsonText) {
    const QByteArray wrapped = "[" + QByteArray::fromStdString(jsonText) + "]";
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(wrapped, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray() || doc.array().isEmpty()) return {};
    const QJsonValue v = doc.array().at(0);
    return v.isString() ? ss(v.toString()) : std::string();
}

std::map<std::string, std::string> readDefinePaths(const QString& workspaceFile) {
    std::map<std::string, std::string> out;
    const QFileInfo wsInfo(workspaceFile);
    const QDir baseDir(wsInfo.absolutePath());
    std::ifstream in(wsInfo.absoluteFilePath().toStdString());
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream iss(line);
        std::string kw, name, path;
        if (!(iss >> kw >> name >> path)) continue;
        if (kw != "DEFINE") continue;
        const QString qp = qs(path);
        const QString resolved = QFileInfo(qp).isAbsolute() ? QDir::cleanPath(qp) : QDir::cleanPath(baseDir.filePath(qp));
        out[name] = ss(resolved);
    }
    return out;
}

std::string normalizeRelativeOrAbsolute(const fs::path& wsDir, const fs::path& p) {
    std::error_code ec;
    const fs::path abs = fs::weakly_canonical(p, ec);
    const fs::path base = fs::weakly_canonical(wsDir, ec);
    const fs::path rel = fs::relative(abs.empty() ? p : abs, base.empty() ? wsDir : base, ec);
    if (!ec && !rel.empty() && rel.native().find("..") != 0) return rel.generic_string();
    return (abs.empty() ? p : abs).generic_string();
}

std::string formatTimestamp(const QJsonObject& rec) {
    for (const char* key : {"finished", "started", "timestamp", "date", "created"}) {
        const QJsonValue v = rec.value(key);
        if (v.isString() && !v.toString().isEmpty()) {
            const QDateTime dt = QDateTime::fromString(v.toString(), Qt::ISODate);
            return ss(dt.isValid() ? dt.toUTC().toString(Qt::ISODate) : v.toString());
        }
        if (v.isDouble() && v.toDouble() > 0) {
            const qint64 secs = static_cast<qint64>(v.toDouble());
            return ss(QDateTime::fromSecsSinceEpoch(secs, QTimeZone::utc()).toString(Qt::ISODate));
        }
    }
    return {};
}

std::string buildRunSummary(const std::string& category, const QJsonObject& rec) {
    if (category == "implementation") {
        QStringList parts;
        if (const QString d = rec.value("design").toString(); !d.isEmpty()) parts << d;
        if (const QString p = rec.value("platform").toString(); !p.isEmpty()) parts << ("on " + p);
        for (const auto& sv : rec.value("stages").toArray()) {
            const QJsonObject st = sv.toObject();
            if (st.value("state").toString() == "running") {
                parts << ("stage " + st.value("name").toString());
                break;
            }
        }
        if (const QString s = rec.value("summary").toString(); !s.isEmpty()) parts << s;
        return ss(parts.join(" "));
    }
    if (category == "simulation") {
        const QJsonArray points = rec.value("points").toArray();
        if (!points.isEmpty()) {
            int done = 0;
            for (const auto& pv : points) {
                const QString st = pv.toObject().value("status").toString();
                if (st != "pending" && st != "running") ++done;
            }
            return std::to_string(done) + " of " + std::to_string(points.size()) + " points";
        }
        if (const QString mode = rec.value("mode").toString(); !mode.isEmpty()) return ss(mode);
    }
    if (category == "testing") {
        if (rec.contains("passed")) return rec.value("passed").toBool() ? "passed" : "failed";
        if (const QString n = rec.value("name").toString(); !n.isEmpty()) return ss(n);
    }
    if (category == "verification") {
        if (rec.contains("violations")) return std::to_string(rec.value("violations").toInt()) + " violations";
        if (rec.contains("matched")) return rec.value("matched").toBool() ? "matched" : "does not match";
        if (const QString k = rec.value("kind").toString(); !k.isEmpty()) return ss(k.toUpper());
    }
    return ss(rec.value("summary").toString());
}

bool isKnownRunDirName(const std::string& category, const std::string& leaf) {
    if (category == "implementation") return leaf.rfind("run.", 0) == 0 || leaf.rfind("explore.", 0) == 0;
    if (category == "simulation") return leaf.rfind("Interactive.", 0) == 0 || leaf.rfind("run", 0) == 0;
    if (category == "testing") return leaf.rfind("run.", 0) == 0;
    if (category == "verification") return leaf.rfind("drc.", 0) == 0 || leaf.rfind("lvs.", 0) == 0 || leaf.rfind("run.", 0) == 0;
    return false;
}

DesignRunEntry readRunEntry(const fs::path& wsDir, const std::string& category, const std::string& design, const fs::path& runDir) {
    DesignRunEntry entry;
    entry.category = category;
    entry.design = design;
    entry.name = runDir.filename().string();
    entry.path = normalizeRelativeOrAbsolute(wsDir, runDir);
    entry.id = entry.path;

    const fs::path historyFile = runDir / "history.json";
    const fs::path runFile = runDir / "run.json";
    fs::path metaFile;
    if (category == "simulation" && fs::exists(historyFile)) metaFile = historyFile;
    else if (fs::exists(runFile)) metaFile = runFile;
    else if (fs::exists(historyFile)) metaFile = historyFile;

    if (metaFile.empty()) {
        entry.state = "error";
        entry.error = category == "simulation" ? "Missing run metadata (history.json or run.json)" : "Missing run metadata (run.json)";
        return entry;
    }

    QFile f(qs(metaFile.string()));
    if (!f.open(QIODevice::ReadOnly)) {
        entry.state = "error";
        entry.error = "Cannot read metadata file " + metaFile.filename().string() + ": " + ss(f.errorString());
        return entry;
    }
    const QByteArray raw = f.readAll();
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        entry.state = "error";
        entry.error = "Corrupt JSON in " + metaFile.filename().string() + ": " +
                      (err.error != QJsonParseError::NoError ? ss(err.errorString()) : std::string("expected a JSON object"));
        return entry;
    }

    const QJsonObject rec = doc.object();
    const QString state = rec.value("state").toString(rec.value("status").toString()).trimmed();
    if (state.isEmpty()) {
        entry.state = "error";
        entry.error = "Run metadata " + metaFile.filename().string() + " is missing a state/status field";
    } else {
        entry.state = ss(state);
    }
    if (const QString e = rec.value("error").toString(); !e.isEmpty()) entry.error = ss(e);
    entry.timestamp = formatTimestamp(rec);
    entry.summary = buildRunSummary(category, rec);
    return entry;
}

bool isHdlExtension(const std::string& extLower) {
    return extLower == ".v" || extLower == ".sv" || extLower == ".vh" || extLower == ".svh" ||
           extLower == ".vhd" || extLower == ".vhdl" || extLower == ".va" || extLower == ".vams";
}

std::string lowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string classifyHdlRole(const fs::path& file, bool listedAsTestbench) {
    if (listedAsTestbench) return "testbench";
    const std::string ext = lowerAscii(file.extension().string());
    if (ext == ".vh" || ext == ".svh") return "header";
    const std::string stem = lowerAscii(file.stem().string());
    if (stem.rfind("tb_", 0) == 0 || (stem.size() >= 3 && stem.compare(stem.size() - 3, 3, "_tb") == 0)) return "testbench";
    return "source";
}

QJsonObject mapToJson(const std::map<std::string, std::string>& m) {
    QJsonObject o;
    for (const auto& [k, v] : m) o.insert(qs(k), qs(v));
    return o;
}

std::vector<std::string> jsonStringVector(const QJsonArray& arr) {
    std::vector<std::string> out;
    out.reserve(static_cast<size_t>(arr.size()));
    for (const auto& v : arr) out.push_back(ss(v.toString()));
    std::sort(out.begin(), out.end());
    return out;
}

QJsonArray stringVectorToJson(const std::vector<std::string>& v) {
    QJsonArray out;
    for (const auto& s : v) out.append(qs(s));
    return out;
}

bool fail(QString* error, const QString& msg) {
    if (error) *error = msg;
    return false;
}

bool checkStringMap(const QJsonObject& o, const QString& ctx, QString* error) {
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (!it.value().isString()) return fail(error, ctx + " property '" + it.key() + "' must be a string");
    }
    return true;
}

bool checkStringArray(const QJsonValue& v, const QString& ctx, QString* error) {
    if (!v.isArray()) return fail(error, ctx + " must be an array of strings");
    for (const auto& elem : v.toArray()) {
        if (!elem.isString()) return fail(error, ctx + " elements must be strings");
    }
    return true;
}

bool matchesPattern(const QString& pattern, const QString& text) {
    if (pattern.isEmpty()) return true;
    if (pattern.contains('*') || pattern.contains('?')) {
        const QRegularExpression re(QRegularExpression::wildcardToRegularExpression(pattern, QRegularExpression::NonPathWildcardConversion),
                                    QRegularExpression::CaseInsensitiveOption);
        return re.match(text).hasMatch();
    }
    return text.contains(pattern, Qt::CaseInsensitive);
}

bool matchesKind(const QString& filter, const QString& itemKind, const QString& rootAlias) {
    if (filter.isEmpty() || filter == "all") return true;
    return filter == itemKind || filter == rootAlias;
}

}  // namespace

ProjectStore::ProjectStore(const QString& workspaceFile) {
    initPaths(workspaceFile);
    objectTypes_ = defaultObjectTypes();
}

ProjectStore::ProjectStore(Workspace& workspace) : workspace_(&workspace) {
    initPaths(qs(workspace.file()));
    objectTypes_ = defaultObjectTypes();
}

void ProjectStore::initPaths(const QString& workspaceFile) {
    const QFileInfo info(workspaceFile);
    workspaceFile_ = info.absoluteFilePath();
    workspaceDir_ = info.absolutePath();
    manifestPath_ = QDir(workspaceDir_).filePath(kManifestFileName);
}

bool ProjectStore::isReferenceLibraryName(const QString& name) {
    return name == "analogLib";
}

bool ProjectStore::isReferenceLibrary(const QString& name) const {
    if (isReferenceLibraryName(name)) return true;
    for (const auto& lib : libraries_) {
        if (lib.name == ss(name)) return lib.reference;
    }
    return false;
}

int ProjectStore::addChangeListener(ChangeCallback cb) {
    const int id = nextListenerId_++;
    listeners_.emplace(id, std::move(cb));
    return id;
}

void ProjectStore::removeChangeListener(int id) {
    listeners_.erase(id);
}

void ProjectStore::notifyListeners(ChangeKind kind) {
    // Copy callback list so listeners may safely unsubscribe during notification.
    std::vector<ChangeCallback> cbs;
    cbs.reserve(listeners_.size());
    for (const auto& [id, cb] : listeners_) {
        (void)id;
        if (cb) cbs.push_back(cb);
    }
    for (const auto& cb : cbs) cb(kind);
}

void ProjectStore::refresh(ChangeKind kind, bool notify) {
    switch (kind) {
        case ChangeKind::Libraries: scanLibraries(); break;
        case ChangeKind::Designs: scanDesigns(); break;
        case ChangeKind::Hdl: scanHdl(); break;
        case ChangeKind::ObjectTypes: scanObjectTypes(); break;
        case ChangeKind::All:
            scanLibraries();
            scanDesigns();
            scanHdl();
            scanObjectTypes();
            break;
    }
    if (notify) notifyListeners(kind);
}

void ProjectStore::registerObjectType(ObjectTypeEntry entry, bool notify) {
    if (entry.kind.empty()) throw std::invalid_argument("Object type kind must not be empty");
    if (entry.category.empty()) throw std::invalid_argument("Object type category must not be empty");
    std::sort(entry.extensions.begin(), entry.extensions.end());
    entry.extensions.erase(std::unique(entry.extensions.begin(), entry.extensions.end()), entry.extensions.end());
    std::sort(entry.actions.begin(), entry.actions.end());
    entry.actions.erase(std::unique(entry.actions.begin(), entry.actions.end()), entry.actions.end());

    auto it = std::find_if(objectTypes_.begin(), objectTypes_.end(), [&](const ObjectTypeEntry& e) { return e.kind == entry.kind; });
    if (it != objectTypes_.end()) *it = std::move(entry);
    else objectTypes_.push_back(std::move(entry));
    std::sort(objectTypes_.begin(), objectTypes_.end(), [](const ObjectTypeEntry& a, const ObjectTypeEntry& b) { return a.kind < b.kind; });
    if (notify) notifyListeners(ChangeKind::ObjectTypes);
}

void ProjectStore::scanLibraries() {
    libraries_.clear();
    const auto definedPaths = readDefinePaths(workspaceFile_);
    std::unique_ptr<Workspace> owned;
    Workspace* ws = workspace_;
    if (!ws) {
        try {
            owned = std::make_unique<Workspace>(Workspace::load(ss(workspaceFile_)));
            ws = owned.get();
        } catch (const std::exception& e) {
            LibraryEntry errEntry;
            errEntry.name = "<workspace>";
            errEntry.path = ss(workspaceFile_);
            errEntry.error = e.what();
            libraries_.push_back(std::move(errEntry));
            return;
        }
    }

    for (const auto& libName : ws->libraries()) {
        LibraryEntry entry;
        entry.name = libName;
        if (const auto pit = definedPaths.find(libName); pit != definedPaths.end()) entry.path = pit->second;
        entry.reference = isReferenceLibraryName(qs(libName));
        try {
            Library& lib = ws->library(libName);
            if (!lib.path().empty()) entry.path = lib.path();
            for (const char* key : kKnownLibProps) {
                if (const auto val = lib.libraryProp(key)) entry.props[key] = *val;
            }
            if (const auto roleIt = entry.props.find("role"); roleIt != entry.props.end()) {
                const std::string role = unquoteJsonString(roleIt->second);
                if (role == "reference" || role == "builtin") entry.reference = true;
            }
            for (const auto& cellName : lib.cells()) {
                CellEntry ce;
                ce.name = cellName;
                ce.props = lib.cellProps(cellName);
                for (const auto& vi : lib.views(cellName)) {
                    ViewEntry ve;
                    ve.name = vi.name;
                    ve.type = vi.type;
                    ve.props = lib.props(cellName, vi.name);
                    ce.views.push_back(std::move(ve));
                }
                std::sort(ce.views.begin(), ce.views.end(), [](const ViewEntry& a, const ViewEntry& b) { return a.name < b.name; });
                entry.cells.push_back(std::move(ce));
            }
            std::sort(entry.cells.begin(), entry.cells.end(), [](const CellEntry& a, const CellEntry& b) { return a.name < b.name; });
        } catch (const std::exception& e) {
            entry.error = e.what();
        }
        libraries_.push_back(std::move(entry));
    }
    std::sort(libraries_.begin(), libraries_.end(), [](const LibraryEntry& a, const LibraryEntry& b) { return a.name < b.name; });
}

void ProjectStore::scanDesigns() {
    designs_.clear();
    const fs::path wsDir = ss(workspaceDir_);
    std::map<std::pair<std::string, std::string>, DesignGroupEntry> groups;

    const auto addRun = [&](const std::string& category, const std::string& design, const fs::path& runDir) {
        const auto key = std::make_pair(category, design);
        auto& grp = groups[key];
        grp.category = category;
        grp.name = design;
        grp.runs.push_back(readRunEntry(wsDir, category, design, runDir));
    };

    const auto scanFlat = [&](const char* category) {
        const fs::path root = wsDir / category;
        std::error_code ec;
        if (!fs::is_directory(root, ec)) return;
        for (const auto& designEntry : fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
            if (!designEntry.is_directory(ec)) continue;
            const std::string designName = designEntry.path().filename().string();
            for (const auto& runEntry : fs::directory_iterator(designEntry.path(), fs::directory_options::skip_permission_denied, ec)) {
                if (!runEntry.is_directory(ec)) continue;
                const std::string leaf = runEntry.path().filename().string();
                const bool hasMeta = fs::exists(runEntry.path() / "run.json", ec) || fs::exists(runEntry.path() / "history.json", ec);
                if (hasMeta || isKnownRunDirName(category, leaf)) addRun(category, designName, runEntry.path());
            }
        }
    };

    scanFlat("implementation");
    scanFlat("testing");
    scanFlat("verification");

    // simulation/<lib>/<cell>/<view>/<Interactive.N or run*>
    {
        const fs::path simRoot = wsDir / "simulation";
        std::error_code ec;
        if (fs::is_directory(simRoot, ec)) {
            for (const auto& libE : fs::directory_iterator(simRoot, fs::directory_options::skip_permission_denied, ec)) {
                if (!libE.is_directory(ec)) continue;
                const std::string libName = libE.path().filename().string();
                for (const auto& cellE : fs::directory_iterator(libE.path(), fs::directory_options::skip_permission_denied, ec)) {
                    if (!cellE.is_directory(ec)) continue;
                    const std::string cellName = cellE.path().filename().string();
                    for (const auto& viewE : fs::directory_iterator(cellE.path(), fs::directory_options::skip_permission_denied, ec)) {
                        if (!viewE.is_directory(ec)) continue;
                        const std::string viewName = viewE.path().filename().string();
                        const std::string designName = libName + "/" + cellName + "/" + viewName;
                        for (const auto& runE : fs::directory_iterator(viewE.path(), fs::directory_options::skip_permission_denied, ec)) {
                            if (!runE.is_directory(ec)) continue;
                            const std::string leaf = runE.path().filename().string();
                            const bool hasMeta = fs::exists(runE.path() / "history.json", ec) || fs::exists(runE.path() / "run.json", ec);
                            if (hasMeta || isKnownRunDirName("simulation", leaf)) addRun("simulation", designName, runE.path());
                        }
                    }
                }
            }
        }
    }

    for (auto& [key, grp] : groups) {
        (void)key;
        std::sort(grp.runs.begin(), grp.runs.end(), [](const DesignRunEntry& a, const DesignRunEntry& b) { return a.id < b.id; });
        designs_.push_back(std::move(grp));
    }
    std::sort(designs_.begin(), designs_.end(), [](const DesignGroupEntry& a, const DesignGroupEntry& b) {
        return a.category != b.category ? a.category < b.category : a.name < b.name;
    });
}

void ProjectStore::scanHdl() {
    hdlLibraries_.clear();
    const fs::path wsDir = ss(workspaceDir_);
    std::map<std::pair<std::string, std::string>, HdlLibraryEntry> groups;
    std::map<std::pair<std::string, std::string>, std::set<std::string>> seenPaths;

    const auto addFile = [&](const std::string& sourceRoot, const std::string& groupName, const fs::path& filePath, bool listedAsTb) {
        const auto key = std::make_pair(sourceRoot, groupName);
        auto& grp = groups[key];
        grp.sourceRoot = sourceRoot;
        grp.name = groupName;
        const std::string display = normalizeRelativeOrAbsolute(wsDir, filePath);
        if (!seenPaths[key].insert(display).second) return;

        HdlFileEntry fe;
        fe.path = display;
        fe.role = classifyHdlRole(filePath, listedAsTb);
        std::error_code ec;
        if (!fs::exists(filePath, ec)) {
            fe.error = "Missing HDL file: " + display;
        } else if (!fs::is_regular_file(filePath, ec)) {
            fe.error = "HDL path is not a regular file: " + display;
        } else {
            fe.sizeBytes = static_cast<int64_t>(fs::file_size(filePath, ec));
            if (ec) {
                fe.sizeBytes = 0;
                fe.error = "Cannot stat HDL file: " + ec.message();
            }
        }
        grp.files.push_back(std::move(fe));
    };

    const auto scanTree = [&](const std::string& sourceRoot, const std::string& groupName, const fs::path& dir, bool skipRuns) {
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            const std::string leaf = it->path().filename().string();
            if (it->is_directory(ec)) {
                if (skipRuns && (leaf.rfind("run.", 0) == 0 || leaf == "obj_dir")) it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(ec)) continue;
            if (isHdlExtension(lowerAscii(it->path().extension().string()))) addFile(sourceRoot, groupName, it->path(), false);
        }
    };

    // rtl/<design>.json records + rtl/<design>/ directories + loose files under rtl/
    {
        const fs::path rtlRoot = wsDir / "rtl";
        std::error_code ec;
        if (fs::is_directory(rtlRoot, ec)) {
            for (const auto& e : fs::directory_iterator(rtlRoot, fs::directory_options::skip_permission_denied, ec)) {
                if (e.is_regular_file(ec) && lowerAscii(e.path().extension().string()) == ".json") {
                    const std::string groupName = e.path().stem().string();
                    const auto key = std::make_pair(std::string("rtl"), groupName);
                    auto& grp = groups[key];
                    grp.sourceRoot = "rtl";
                    grp.name = groupName;
                    QFile f(qs(e.path().string()));
                    if (!f.open(QIODevice::ReadOnly)) {
                        grp.error = "Cannot read RTL record " + e.path().filename().string() + ": " + ss(f.errorString());
                        continue;
                    }
                    QJsonParseError perr;
                    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &perr);
                    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
                        grp.error = "Corrupt RTL record " + e.path().filename().string() + ": " +
                                    (perr.error != QJsonParseError::NoError ? ss(perr.errorString()) : std::string("expected a JSON object"));
                        continue;
                    }
                    const QJsonObject obj = doc.object();
                    grp.top = ss(obj.value("top").toString());
                    grp.platform = ss(obj.value("platform").toString());
                    for (const auto& v : obj.value("verilog").toArray()) {
                        if (v.isString()) addFile("rtl", groupName, ss(v.toString()), false);
                    }
                    for (const auto& v : obj.value("testbenches").toArray()) {
                        if (v.isString()) addFile("rtl", groupName, ss(v.toString()), true);
                    }
                } else if (e.is_directory(ec)) {
                    scanTree("rtl", e.path().filename().string(), e.path(), false);
                } else if (e.is_regular_file(ec) && isHdlExtension(lowerAscii(e.path().extension().string()))) {
                    addFile("rtl", "rtl", e.path(), false);
                }
            }
        }
    }

    // testing/<design>/ HDL files (skipping generated run.* / obj_dir folders)
    {
        const fs::path testRoot = wsDir / "testing";
        std::error_code ec;
        if (fs::is_directory(testRoot, ec)) {
            for (const auto& e : fs::directory_iterator(testRoot, fs::directory_options::skip_permission_denied, ec)) {
                if (e.is_directory(ec)) {
                    scanTree("testing", e.path().filename().string(), e.path(), true);
                } else if (e.is_regular_file(ec) && isHdlExtension(lowerAscii(e.path().extension().string()))) {
                    addFile("testing", "testing", e.path(), false);
                }
            }
        }
    }

    for (auto& [key, grp] : groups) {
        (void)key;
        std::sort(grp.files.begin(), grp.files.end(), [](const HdlFileEntry& a, const HdlFileEntry& b) { return a.path < b.path; });
        hdlLibraries_.push_back(std::move(grp));
    }
    std::sort(hdlLibraries_.begin(), hdlLibraries_.end(), [](const HdlLibraryEntry& a, const HdlLibraryEntry& b) {
        return a.sourceRoot != b.sourceRoot ? a.sourceRoot < b.sourceRoot : a.name < b.name;
    });
}

void ProjectStore::scanObjectTypes() {
    if (objectTypes_.empty()) objectTypes_ = defaultObjectTypes();
    std::sort(objectTypes_.begin(), objectTypes_.end(), [](const ObjectTypeEntry& a, const ObjectTypeEntry& b) { return a.kind < b.kind; });
}

std::vector<ObjectTypeEntry> ProjectStore::defaultObjectTypes() {
    std::vector<ObjectTypeEntry> out = {
        {"ade", "simulation", "ADE simulation setup and run history", {".json"}, {"ade_history_get", "ade_history_list", "ade_run", "ade_setup_get", "editor_open"}},
        {"config", "view", "Hierarchy configuration binding cells to views", {".oadb", ".oalib"}, {"config_get", "editor_open", "netlist", "view_delete"}},
        {"extracted", "view", "Parasitic-extracted netlist view from layout", {".oadb", ".oalib"}, {"editor_open", "netlist", "prop_get", "view_delete"}},
        {"layout", "view", "Physical mask layout view", {".gds", ".gds2", ".lef", ".oadb", ".oalib"}, {"editor_open", "layout_export_gds", "layout_info", "verify_drc", "verify_lvs", "view_delete"}},
        {"maestro", "view", "ADE Maestro simulation testbench view", {".oadb", ".oalib"}, {"ade_history_list", "ade_run", "ade_setup_get", "ade_summary", "editor_open", "view_delete"}},
        {"run", "run", "Recorded implementation, simulation, test, or verification run", {".json", ".log"}, {"flow_report", "flow_status", "job_log", "jobs_list"}},
        {"schematic", "view", "Transistor or block schematic connectivity view", {".oadb", ".oalib"}, {"editor_open", "netlist", "schematic_check", "simulate", "view_delete"}},
        {"spice", "hdl", "SPICE netlist or device model file", {".cdl", ".cir", ".lib", ".sp", ".spice"}, {"netlist", "simulate"}},
        {"symbol", "view", "Hierarchical block symbol view", {".oadb", ".oalib"}, {"editor_open", "prop_get", "view_delete"}},
        {"testbench", "hdl", "Digital verification testbench source", {".sv", ".v", ".vhdl"}, {"rtl_lint", "rtl_read", "rtl_write", "test_run"}},
        {"verifier", "view", "Specification and requirement verification view", {".oadb", ".oalib"}, {"editor_open", "verifier_check", "verifier_setup_get", "view_delete"}},
        {"verilog", "hdl", "Verilog or SystemVerilog RTL source or header", {".sv", ".svh", ".v", ".vh"}, {"flow_run", "rtl_lint", "rtl_read", "rtl_write", "test_run"}},
        {"veriloga", "view", "Verilog-A analog behavioral model view", {".va", ".vams"}, {"editor_open", "veriloga_get", "view_delete"}},
        {"waveform", "artifact", "Simulation waveform data file", {".raw", ".vcd", ".wdb"}, {"results_get", "test_signals", "wave_eval", "waveform_open"}},
    };
    for (auto& e : out) {
        std::sort(e.extensions.begin(), e.extensions.end());
        std::sort(e.actions.begin(), e.actions.end());
    }
    std::sort(out.begin(), out.end(), [](const ObjectTypeEntry& a, const ObjectTypeEntry& b) { return a.kind < b.kind; });
    return out;
}

QJsonArray ProjectStore::librariesArray(const std::vector<LibraryEntry>& libs) {
    QJsonArray out;
    for (const auto& lib : libs) {
        QJsonArray cells;
        for (const auto& cell : lib.cells) {
            QJsonArray views;
            for (const auto& v : cell.views) {
                QJsonObject vo;
                vo.insert("name", qs(v.name));
                vo.insert("type", qs(v.type));
                vo.insert("props", mapToJson(v.props));
                views.append(vo);
            }
            QJsonObject co;
            co.insert("name", qs(cell.name));
            co.insert("props", mapToJson(cell.props));
            co.insert("views", views);
            cells.append(co);
        }
        QJsonObject lo;
        lo.insert("name", qs(lib.name));
        lo.insert("path", qs(lib.path));
        lo.insert("reference", lib.reference);
        lo.insert("props", mapToJson(lib.props));
        lo.insert("cells", cells);
        if (!lib.error.empty()) lo.insert("error", qs(lib.error));
        out.append(lo);
    }
    return out;
}

QJsonArray ProjectStore::designsToJson(const std::vector<DesignGroupEntry>& groups) {
    QJsonArray out;
    for (const auto& grp : groups) {
        QJsonArray runs;
        for (const auto& r : grp.runs) {
            QJsonObject ro;
            ro.insert("id", qs(r.id));
            ro.insert("category", qs(r.category));
            ro.insert("design", qs(r.design));
            ro.insert("name", qs(r.name));
            ro.insert("path", qs(r.path));
            ro.insert("state", qs(r.state));
            ro.insert("timestamp", qs(r.timestamp));
            ro.insert("summary", qs(r.summary));
            if (!r.error.empty()) ro.insert("error", qs(r.error));
            runs.append(ro);
        }
        QJsonObject go;
        go.insert("category", qs(grp.category));
        go.insert("name", qs(grp.name));
        go.insert("runs", runs);
        out.append(go);
    }
    return out;
}

QJsonArray ProjectStore::hdlToJson(const std::vector<HdlLibraryEntry>& groups) {
    QJsonArray out;
    for (const auto& grp : groups) {
        QJsonArray files;
        for (const auto& f : grp.files) {
            QJsonObject fo;
            fo.insert("path", qs(f.path));
            fo.insert("role", qs(f.role));
            fo.insert("size_bytes", static_cast<qint64>(f.sizeBytes));
            if (!f.error.empty()) fo.insert("error", qs(f.error));
            files.append(fo);
        }
        QJsonObject go;
        go.insert("name", qs(grp.name));
        go.insert("source_root", qs(grp.sourceRoot));
        if (!grp.top.empty()) go.insert("top", qs(grp.top));
        if (!grp.platform.empty()) go.insert("platform", qs(grp.platform));
        if (!grp.error.empty()) go.insert("error", qs(grp.error));
        go.insert("files", files);
        out.append(go);
    }
    return out;
}

QJsonArray ProjectStore::objectTypesToJson(const std::vector<ObjectTypeEntry>& types) {
    QJsonArray out;
    for (const auto& t : types) {
        QJsonObject to;
        to.insert("kind", qs(t.kind));
        to.insert("category", qs(t.category));
        to.insert("description", qs(t.description));
        to.insert("extensions", stringVectorToJson(t.extensions));
        to.insert("actions", stringVectorToJson(t.actions));
        out.append(to);
    }
    return out;
}

QJsonObject ProjectStore::toJson(const QString& rootFilter) const {
    if (!rootFilter.isEmpty() && rootFilter != "all" && rootFilter != "libraries" && rootFilter != "designs" &&
        rootFilter != "hdl_libraries" && rootFilter != "object_types") {
        throw std::invalid_argument("Unknown root filter '" + ss(rootFilter) +
                                    "'. Expected one of: all, libraries, designs, hdl_libraries, object_types.");
    }
    const QFileInfo wsInfo(workspaceFile_);
    const QString wsRef = (wsInfo.absolutePath() == workspaceDir_) ? wsInfo.fileName() : workspaceFile_;
    QJsonObject doc;
    doc.insert("schema_version", kManifestVersion);
    doc.insert("workspace_file", wsRef);
    const bool all = rootFilter.isEmpty() || rootFilter == "all";
    if (all || rootFilter == "libraries") doc.insert("libraries", librariesArray(libraries_));
    if (all || rootFilter == "designs") doc.insert("designs", designsToJson(designs_));
    if (all || rootFilter == "hdl_libraries") doc.insert("hdl_libraries", hdlToJson(hdlLibraries_));
    if (all || rootFilter == "object_types") doc.insert("object_types", objectTypesToJson(objectTypes_));
    return doc;
}

bool ProjectStore::saveManifest(QString* error) const {
    if (!QFileInfo(workspaceDir_).isDir()) {
        return fail(error, "Cannot write project index: workspace directory does not exist: " + workspaceDir_);
    }
    const QByteArray payload = QJsonDocument(toJson()).toJson(QJsonDocument::Indented);
    QSaveFile out(manifestPath_);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return fail(error, "Cannot open project index for writing (" + manifestPath_ + "): " + out.errorString());
    }
    if (out.write(payload) != payload.size()) {
        out.cancelWriting();
        return fail(error, "Failed to write project index (" + manifestPath_ + "): " + out.errorString());
    }
    if (!out.commit()) {
        return fail(error, "Failed to commit project index (" + manifestPath_ + "): " + out.errorString());
    }
    return true;
}

bool ProjectStore::validateManifest(const QJsonObject& doc, QString* error) {
    static const QSet<QString> allowedTop{"schema_version", "workspace_file", "libraries", "designs", "hdl_libraries", "object_types"};
    for (auto it = doc.begin(); it != doc.end(); ++it) {
        if (!allowedTop.contains(it.key())) return fail(error, "Unexpected top-level key in project index: '" + it.key() + "'");
    }
    const QJsonValue ver = doc.value("schema_version");
    if (!ver.isDouble() || ver.toDouble() != ver.toInt()) {
        return fail(error, "Project index is missing integer schema_version (expected " + QString::number(kManifestVersion) + ").");
    }
    if (ver.toInt() != kManifestVersion) {
        return fail(error, "Unsupported project index schema_version " + QString::number(ver.toInt()) +
                               " (expected " + QString::number(kManifestVersion) + "). Regenerate project.index.json.");
    }
    if (!doc.value("workspace_file").isString() || doc.value("workspace_file").toString().isEmpty()) {
        return fail(error, "Project index field 'workspace_file' must be a non-empty string.");
    }

    // libraries
    const QJsonValue libsV = doc.value("libraries");
    if (!libsV.isArray()) return fail(error, "Project index field 'libraries' must be an array.");
    for (const auto& lv : libsV.toArray()) {
        if (!lv.isObject()) return fail(error, "Project index 'libraries' entries must be objects.");
        const QJsonObject lo = lv.toObject();
        if (!lo.value("name").isString() || lo.value("name").toString().isEmpty()) return fail(error, "Library entry is missing string 'name'.");
        if (!lo.value("path").isString()) return fail(error, "Library entry '" + lo.value("name").toString() + "' is missing string 'path'.");
        if (lo.contains("reference") && !lo.value("reference").isBool()) return fail(error, "Library entry 'reference' must be a boolean.");
        if (lo.contains("error") && !lo.value("error").isString()) return fail(error, "Library entry 'error' must be a string.");
        if (lo.contains("props") && (!lo.value("props").isObject() || !checkStringMap(lo.value("props").toObject(), "Library", error))) return false;
        if (!lo.value("cells").isArray()) return fail(error, "Library entry '" + lo.value("name").toString() + "' must have array 'cells'.");
        for (const auto& cv : lo.value("cells").toArray()) {
            if (!cv.isObject()) return fail(error, "Cell entry must be an object.");
            const QJsonObject co = cv.toObject();
            if (!co.value("name").isString() || co.value("name").toString().isEmpty()) return fail(error, "Cell entry is missing string 'name'.");
            if (co.contains("props") && (!co.value("props").isObject() || !checkStringMap(co.value("props").toObject(), "Cell", error))) return false;
            if (!co.value("views").isArray()) return fail(error, "Cell entry '" + co.value("name").toString() + "' must have array 'views'.");
            for (const auto& vv : co.value("views").toArray()) {
                if (!vv.isObject()) return fail(error, "View entry must be an object.");
                const QJsonObject vo = vv.toObject();
                if (!vo.value("name").isString() || vo.value("name").toString().isEmpty()) return fail(error, "View entry is missing string 'name'.");
                if (!vo.value("type").isString() || vo.value("type").toString().isEmpty()) return fail(error, "View entry is missing string 'type'.");
                if (vo.contains("props") && (!vo.value("props").isObject() || !checkStringMap(vo.value("props").toObject(), "View", error))) return false;
            }
        }
    }

    // designs
    const QJsonValue desV = doc.value("designs");
    if (!desV.isArray()) return fail(error, "Project index field 'designs' must be an array.");
    for (const auto& gv : desV.toArray()) {
        if (!gv.isObject()) return fail(error, "Project index 'designs' entries must be objects.");
        const QJsonObject go = gv.toObject();
        if (!go.value("category").isString() || go.value("category").toString().isEmpty()) return fail(error, "Design group is missing string 'category'.");
        if (!go.value("name").isString() || go.value("name").toString().isEmpty()) return fail(error, "Design group is missing string 'name'.");
        if (!go.value("runs").isArray()) return fail(error, "Design group must have array 'runs'.");
        for (const auto& rv : go.value("runs").toArray()) {
            if (!rv.isObject()) return fail(error, "Design run entry must be an object.");
            const QJsonObject ro = rv.toObject();
            for (const char* req : {"id", "category", "path", "state"}) {
                if (!ro.value(req).isString() || ro.value(req).toString().isEmpty())
                    return fail(error, QString("Design run entry is missing string '%1'.").arg(req));
            }
            for (const char* opt : {"design", "name", "timestamp", "summary", "error"}) {
                if (ro.contains(opt) && !ro.value(opt).isString())
                    return fail(error, QString("Design run entry field '%1' must be a string.").arg(opt));
            }
        }
    }

    // hdl_libraries
    const QJsonValue hdlV = doc.value("hdl_libraries");
    if (!hdlV.isArray()) return fail(error, "Project index field 'hdl_libraries' must be an array.");
    for (const auto& gv : hdlV.toArray()) {
        if (!gv.isObject()) return fail(error, "Project index 'hdl_libraries' entries must be objects.");
        const QJsonObject go = gv.toObject();
        if (!go.value("name").isString() || go.value("name").toString().isEmpty()) return fail(error, "HDL library entry is missing string 'name'.");
        if (!go.value("source_root").isString() || go.value("source_root").toString().isEmpty()) return fail(error, "HDL library entry is missing string 'source_root'.");
        for (const char* opt : {"top", "platform", "error"}) {
            if (go.contains(opt) && !go.value(opt).isString()) return fail(error, QString("HDL library field '%1' must be a string.").arg(opt));
        }
        if (!go.value("files").isArray()) return fail(error, "HDL library entry must have array 'files'.");
        for (const auto& fv : go.value("files").toArray()) {
            if (!fv.isObject()) return fail(error, "HDL file entry must be an object.");
            const QJsonObject fo = fv.toObject();
            if (!fo.value("path").isString() || fo.value("path").toString().isEmpty()) return fail(error, "HDL file entry is missing string 'path'.");
            if (!fo.value("role").isString() || fo.value("role").toString().isEmpty()) return fail(error, "HDL file entry is missing string 'role'.");
            if (fo.contains("size_bytes") && !fo.value("size_bytes").isDouble()) return fail(error, "HDL file entry 'size_bytes' must be numeric.");
            if (fo.contains("error") && !fo.value("error").isString()) return fail(error, "HDL file entry 'error' must be a string.");
        }
    }

    // object_types
    const QJsonValue typesV = doc.value("object_types");
    if (!typesV.isArray()) return fail(error, "Project index field 'object_types' must be an array.");
    for (const auto& tv : typesV.toArray()) {
        if (!tv.isObject()) return fail(error, "Project index 'object_types' entries must be objects.");
        const QJsonObject to = tv.toObject();
        if (!to.value("kind").isString() || to.value("kind").toString().isEmpty()) return fail(error, "Object type entry is missing string 'kind'.");
        if (!to.value("category").isString() || to.value("category").toString().isEmpty()) return fail(error, "Object type entry is missing string 'category'.");
        if (to.contains("description") && !to.value("description").isString()) return fail(error, "Object type 'description' must be a string.");
        if (!checkStringArray(to.value("extensions"), "Object type 'extensions'", error)) return false;
        if (!checkStringArray(to.value("actions"), "Object type 'actions'", error)) return false;
    }

    return true;
}

bool ProjectStore::loadManifest(QString* error, bool notify) {
    QFile f(manifestPath_);
    if (!f.exists()) return fail(error, "Project index file does not exist: " + manifestPath_);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return fail(error, "Cannot open project index file (" + manifestPath_ + "): " + f.errorString());
    }
    const QByteArray raw = f.readAll();
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return fail(error, "Project index JSON is corrupt (" + manifestPath_ + "): " +
                               (err.error != QJsonParseError::NoError ? err.errorString() : QString("expected a JSON object")));
    }
    const QJsonObject root = doc.object();
    if (!validateManifest(root, error)) return false;

    std::vector<LibraryEntry> nextLibs;
    for (const auto& lv : root.value("libraries").toArray()) {
        const QJsonObject lo = lv.toObject();
        LibraryEntry lib;
        lib.name = ss(lo.value("name").toString());
        lib.path = ss(lo.value("path").toString());
        lib.reference = lo.value("reference").toBool(isReferenceLibraryName(lo.value("name").toString()));
        lib.error = ss(lo.value("error").toString());
        const QJsonObject lprops = lo.value("props").toObject();
        for (auto it = lprops.begin(); it != lprops.end(); ++it) lib.props[ss(it.key())] = ss(it.value().toString());
        for (const auto& cv : lo.value("cells").toArray()) {
            const QJsonObject co = cv.toObject();
            CellEntry cell;
            cell.name = ss(co.value("name").toString());
            const QJsonObject cprops = co.value("props").toObject();
            for (auto it = cprops.begin(); it != cprops.end(); ++it) cell.props[ss(it.key())] = ss(it.value().toString());
            for (const auto& vv : co.value("views").toArray()) {
                const QJsonObject vo = vv.toObject();
                ViewEntry view;
                view.name = ss(vo.value("name").toString());
                view.type = ss(vo.value("type").toString());
                const QJsonObject vprops = vo.value("props").toObject();
                for (auto it = vprops.begin(); it != vprops.end(); ++it) view.props[ss(it.key())] = ss(it.value().toString());
                cell.views.push_back(std::move(view));
            }
            std::sort(cell.views.begin(), cell.views.end(), [](const ViewEntry& a, const ViewEntry& b) { return a.name < b.name; });
            lib.cells.push_back(std::move(cell));
        }
        std::sort(lib.cells.begin(), lib.cells.end(), [](const CellEntry& a, const CellEntry& b) { return a.name < b.name; });
        nextLibs.push_back(std::move(lib));
    }
    std::sort(nextLibs.begin(), nextLibs.end(), [](const LibraryEntry& a, const LibraryEntry& b) { return a.name < b.name; });

    std::vector<DesignGroupEntry> nextDesigns;
    for (const auto& gv : root.value("designs").toArray()) {
        const QJsonObject go = gv.toObject();
        DesignGroupEntry grp;
        grp.category = ss(go.value("category").toString());
        grp.name = ss(go.value("name").toString());
        for (const auto& rv : go.value("runs").toArray()) {
            const QJsonObject ro = rv.toObject();
            DesignRunEntry run;
            run.id = ss(ro.value("id").toString());
            run.category = ss(ro.value("category").toString());
            run.design = ss(ro.value("design").toString());
            run.name = ss(ro.value("name").toString());
            run.path = ss(ro.value("path").toString());
            run.state = ss(ro.value("state").toString());
            run.timestamp = ss(ro.value("timestamp").toString());
            run.summary = ss(ro.value("summary").toString());
            run.error = ss(ro.value("error").toString());
            grp.runs.push_back(std::move(run));
        }
        std::sort(grp.runs.begin(), grp.runs.end(), [](const DesignRunEntry& a, const DesignRunEntry& b) { return a.id < b.id; });
        nextDesigns.push_back(std::move(grp));
    }
    std::sort(nextDesigns.begin(), nextDesigns.end(), [](const DesignGroupEntry& a, const DesignGroupEntry& b) {
        return a.category != b.category ? a.category < b.category : a.name < b.name;
    });

    std::vector<HdlLibraryEntry> nextHdl;
    for (const auto& gv : root.value("hdl_libraries").toArray()) {
        const QJsonObject go = gv.toObject();
        HdlLibraryEntry grp;
        grp.name = ss(go.value("name").toString());
        grp.sourceRoot = ss(go.value("source_root").toString());
        grp.top = ss(go.value("top").toString());
        grp.platform = ss(go.value("platform").toString());
        grp.error = ss(go.value("error").toString());
        for (const auto& fv : go.value("files").toArray()) {
            const QJsonObject fo = fv.toObject();
            HdlFileEntry fe;
            fe.path = ss(fo.value("path").toString());
            fe.role = ss(fo.value("role").toString());
            fe.sizeBytes = static_cast<int64_t>(fo.value("size_bytes").toInteger());
            fe.error = ss(fo.value("error").toString());
            grp.files.push_back(std::move(fe));
        }
        std::sort(grp.files.begin(), grp.files.end(), [](const HdlFileEntry& a, const HdlFileEntry& b) { return a.path < b.path; });
        nextHdl.push_back(std::move(grp));
    }
    std::sort(nextHdl.begin(), nextHdl.end(), [](const HdlLibraryEntry& a, const HdlLibraryEntry& b) {
        return a.sourceRoot != b.sourceRoot ? a.sourceRoot < b.sourceRoot : a.name < b.name;
    });

    std::vector<ObjectTypeEntry> nextTypes;
    for (const auto& tv : root.value("object_types").toArray()) {
        const QJsonObject to = tv.toObject();
        ObjectTypeEntry te;
        te.kind = ss(to.value("kind").toString());
        te.category = ss(to.value("category").toString());
        te.description = ss(to.value("description").toString());
        te.extensions = jsonStringVector(to.value("extensions").toArray());
        te.actions = jsonStringVector(to.value("actions").toArray());
        nextTypes.push_back(std::move(te));
    }
    std::sort(nextTypes.begin(), nextTypes.end(), [](const ObjectTypeEntry& a, const ObjectTypeEntry& b) { return a.kind < b.kind; });

    libraries_ = std::move(nextLibs);
    designs_ = std::move(nextDesigns);
    hdlLibraries_ = std::move(nextHdl);
    objectTypes_ = std::move(nextTypes);
    if (notify) notifyListeners(ChangeKind::All);
    return true;
}

QJsonArray ProjectStore::query(const QString& pattern, const QString& kindFilter) const {
    static const QSet<QString> validKinds{"", "all", "library", "libraries", "cell", "view", "design", "designs", "run",
                                          "hdl_library", "hdl_libraries", "hdl_file", "object_type", "object_types"};
    if (!validKinds.contains(kindFilter)) {
        throw std::invalid_argument("Unknown kind filter '" + ss(kindFilter) +
                                    "'. Expected one of: all, library, cell, view, design, run, hdl_library, hdl_file, object_type.");
    }

    std::vector<QJsonObject> hits;
    const auto maybeAdd = [&](const QString& itemKind, const QString& rootAlias, const QString& name, const QString& path, QJsonObject obj) {
        if (!matchesKind(kindFilter, itemKind, rootAlias)) return;
        if (!matchesPattern(pattern, name) && !matchesPattern(pattern, path)) return;
        obj.insert("kind", itemKind);
        obj.insert("name", name);
        obj.insert("path", path);
        hits.push_back(std::move(obj));
    };

    for (const auto& lib : libraries_) {
        const QString libName = qs(lib.name);
        QJsonObject lo;
        lo.insert("reference", lib.reference);
        if (!lib.error.empty()) lo.insert("error", qs(lib.error));
        maybeAdd("library", "libraries", libName, libName, std::move(lo));
        for (const auto& cell : lib.cells) {
            const QString cellName = qs(cell.name);
            const QString cellPath = libName + "/" + cellName;
            maybeAdd("cell", "libraries", cellName, cellPath, QJsonObject{});
            for (const auto& view : cell.views) {
                const QString viewName = qs(view.name);
                QJsonObject vo;
                vo.insert("type", qs(view.type));
                maybeAdd("view", "libraries", viewName, cellPath + "/" + viewName, std::move(vo));
            }
        }
    }

    for (const auto& grp : designs_) {
        const QString cat = qs(grp.category), name = qs(grp.name);
        maybeAdd("design", "designs", name, cat + "/" + name, QJsonObject{{"category", cat}});
        for (const auto& run : grp.runs) {
            QJsonObject ro;
            ro.insert("category", qs(run.category));
            ro.insert("state", qs(run.state));
            if (!run.timestamp.empty()) ro.insert("timestamp", qs(run.timestamp));
            if (!run.summary.empty()) ro.insert("summary", qs(run.summary));
            if (!run.error.empty()) ro.insert("error", qs(run.error));
            maybeAdd("run", "designs", qs(run.name), qs(run.path), std::move(ro));
        }
    }

    for (const auto& grp : hdlLibraries_) {
        const QString srcRoot = qs(grp.sourceRoot), name = qs(grp.name);
        QJsonObject go;
        go.insert("source_root", srcRoot);
        if (!grp.top.empty()) go.insert("top", qs(grp.top));
        if (!grp.platform.empty()) go.insert("platform", qs(grp.platform));
        if (!grp.error.empty()) go.insert("error", qs(grp.error));
        maybeAdd("hdl_library", "hdl_libraries", name, srcRoot + "/" + name, std::move(go));
        for (const auto& fe : grp.files) {
            const QString p = qs(fe.path);
            QJsonObject fo;
            fo.insert("role", qs(fe.role));
            fo.insert("size_bytes", static_cast<qint64>(fe.sizeBytes));
            if (!fe.error.empty()) fo.insert("error", qs(fe.error));
            maybeAdd("hdl_file", "hdl_libraries", QFileInfo(p).fileName(), p, std::move(fo));
        }
    }

    for (const auto& ot : objectTypes_) {
        const QString k = qs(ot.kind);
        QJsonObject to;
        to.insert("category", qs(ot.category));
        to.insert("description", qs(ot.description));
        to.insert("extensions", stringVectorToJson(ot.extensions));
        to.insert("actions", stringVectorToJson(ot.actions));
        maybeAdd("object_type", "object_types", k, "object_types/" + k, std::move(to));
    }

    std::sort(hits.begin(), hits.end(), [](const QJsonObject& a, const QJsonObject& b) {
        const QString ka = a.value("kind").toString(), kb = b.value("kind").toString();
        return ka != kb ? ka < kb : a.value("path").toString() < b.value("path").toString();
    });

    QJsonArray out;
    for (const auto& h : hits) out.append(h);
    return out;
}

}  // namespace oadb

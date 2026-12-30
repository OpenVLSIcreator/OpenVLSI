#pragma once
// Unified on-disk project database index alongside openvlsi.libs.
// Exposes four browsable roots:
//   - libraries:     oadb::Workspace libraries, cells, views, and properties
//   - designs:       implementation/, simulation/, testing/, and verification/ runs
//   - hdl_libraries: RTL sources, headers, and testbenches under rtl/ and testing/
//   - object_types:  registered schema catalog for view/object kinds
// Persists a thin deterministic manifest at <workspace_dir>/project.index.json (schema_version 1).
#include "oadb/oadb.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace oadb {

enum class ChangeKind { Libraries, Designs, Hdl, ObjectTypes, All };

struct ViewEntry {
    std::string name;
    std::string type;
    std::map<std::string, std::string> props;  // JSON text per key, sorted
};

struct CellEntry {
    std::string name;
    std::vector<ViewEntry> views;              // sorted by name
    std::map<std::string, std::string> props;  // JSON text per key, sorted
};

struct LibraryEntry {
    std::string name;
    std::string path;
    bool reference = false;                    // built-in/reference library (collapsed by default in UI)
    std::string error;                         // non-empty when the library could not be opened/read
    std::map<std::string, std::string> props;  // known library props (JSON text), sorted
    std::vector<CellEntry> cells;              // sorted by name
};

struct DesignRunEntry {
    std::string id;         // e.g. implementation/gcd/run.1, simulation/lib/cell/view/Interactive.1
    std::string category;   // implementation, simulation, testing, verification
    std::string design;     // design name, or lib/cell/view for simulation
    std::string name;       // leaf directory name (run.1, Interactive.1, drc.1, ...)
    std::string path;       // workspace-relative path (forward slashes)
    std::string state;      // done, running, failed, stopped, interrupted, error, ...
    std::string timestamp;  // ISO-8601 UTC when readable, else empty
    std::string summary;    // concise summary from run metadata when readable
    std::string error;      // non-empty on missing/corrupt/unreadable metadata
};

struct DesignGroupEntry {
    std::string name;
    std::string category;
    std::vector<DesignRunEntry> runs;  // sorted by id
};

struct HdlFileEntry {
    std::string path;       // workspace-relative when inside workspace, else absolute
    std::string role;       // source, header, testbench
    int64_t sizeBytes = 0;
    std::string error;      // non-empty if referenced file is missing or unreadable
};

struct HdlLibraryEntry {
    std::string name;        // design/group name
    std::string sourceRoot;  // rtl or testing
    std::string top;         // top module from rtl/<name>.json if present
    std::string platform;    // platform from rtl/<name>.json if present
    std::string error;       // non-empty if rtl/<name>.json is corrupt/unreadable
    std::vector<HdlFileEntry> files;  // sorted by path
};

struct ObjectTypeEntry {
    std::string kind;
    std::string category;     // view, hdl, simulation, run, artifact
    std::string description;
    std::vector<std::string> extensions;  // sorted
    std::vector<std::string> actions;     // sorted
};

class ProjectStore {
public:
    static constexpr int kManifestVersion = 1;
    using ChangeCallback = std::function<void(ChangeKind)>;

    explicit ProjectStore(const QString& workspaceFile);
    explicit ProjectStore(Workspace& workspace);

    QString workspaceFile() const { return workspaceFile_; }
    QString workspaceDir() const { return workspaceDir_; }
    QString manifestPath() const { return manifestPath_; }

    // Scans workspace + disk for one root or all roots. When notify is true, fires listeners with `kind`.
    void refresh(ChangeKind kind = ChangeKind::All, bool notify = true);
    void refreshLibraries(bool notify = true) { refresh(ChangeKind::Libraries, notify); }
    void refreshDesigns(bool notify = true) { refresh(ChangeKind::Designs, notify); }
    void refreshHdl(bool notify = true) { refresh(ChangeKind::Hdl, notify); }
    void refreshObjectTypes(bool notify = true) { refresh(ChangeKind::ObjectTypes, notify); }

    void registerObjectType(ObjectTypeEntry entry, bool notify = true);

    int addChangeListener(ChangeCallback cb);
    void removeChangeListener(int id);

    const std::vector<LibraryEntry>& libraries() const { return libraries_; }
    const std::vector<DesignGroupEntry>& designs() const { return designs_; }
    const std::vector<HdlLibraryEntry>& hdlLibraries() const { return hdlLibraries_; }
    const std::vector<ObjectTypeEntry>& objectTypes() const { return objectTypes_; }

    // Atomic manifest write via QSaveFile with deterministic sorted ordering. Fails closed on I/O error.
    bool saveManifest(QString* error = nullptr) const;
    // Loads and strictly validates <workspace_dir>/project.index.json. Leaves state unchanged on error.
    bool loadManifest(QString* error = nullptr, bool notify = true);
    static bool validateManifest(const QJsonObject& doc, QString* error = nullptr);

    // Serializes one root ("libraries", "designs", "hdl_libraries", "object_types") or all ("", "all").
    // Throws std::invalid_argument on an unknown rootFilter.
    QJsonObject toJson(const QString& rootFilter = {}) const;

    // Matches entries across roots. A pattern with '*' or '?' is a case-insensitive anchored glob;
    // a plain pattern is a case-insensitive substring match; empty matches all.
    // Throws std::invalid_argument on an unknown kindFilter.
    QJsonArray query(const QString& pattern, const QString& kindFilter = {}) const;

    static bool isReferenceLibraryName(const QString& name);
    bool isReferenceLibrary(const QString& name) const;

private:
    void initPaths(const QString& workspaceFile);
    void scanLibraries();
    void scanDesigns();
    void scanHdl();
    void scanObjectTypes();
    void notifyListeners(ChangeKind kind);

    static std::vector<ObjectTypeEntry> defaultObjectTypes();
    static QJsonObject librariesToJson(const std::vector<LibraryEntry>& libs);
    static QJsonArray designsToJson(const std::vector<DesignGroupEntry>& groups);
    static QJsonArray hdlToJson(const std::vector<HdlLibraryEntry>& groups);
    static QJsonArray objectTypesToJson(const std::vector<ObjectTypeEntry>& types);
    static QJsonArray librariesArray(const std::vector<LibraryEntry>& libs);

    Workspace* workspace_ = nullptr;
    QString workspaceFile_;
    QString workspaceDir_;
    QString manifestPath_;

    std::vector<LibraryEntry> libraries_;
    std::vector<DesignGroupEntry> designs_;
    std::vector<HdlLibraryEntry> hdlLibraries_;
    std::vector<ObjectTypeEntry> objectTypes_;

    int nextListenerId_ = 1;
    std::map<int, ChangeCallback> listeners_;
};

}  // namespace oadb

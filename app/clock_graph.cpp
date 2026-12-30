#include "app/clock_graph.h"
#include "app/selection_bus.h"
#include "app/theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFontMetricsF>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QQueue>
#include <QSaveFile>
#include <QSplitter>
#include <QTableWidget>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace app {
namespace {

bool isFiniteDouble(const QJsonValue& v, double* out) {
    if (!v.isDouble()) return false;
    const double d = v.toDouble();
    if (!std::isfinite(d)) return false;
    if (out) *out = d;
    return true;
}

bool isStrictInt(const QJsonValue& v, int* out) {
    if (!v.isDouble()) return false;
    const double d = v.toDouble();
    if (!std::isfinite(d) || std::floor(d) != d) return false;
    if (d < std::numeric_limits<int>::min() || d > std::numeric_limits<int>::max()) return false;
    if (out) *out = static_cast<int>(d);
    return true;
}

QString xmlEscape(const QString& s) {
    QString out;
    out.reserve(s.size() + 8);
    for (QChar ch : s) {
        switch (ch.unicode()) {
            case '&': out += QStringLiteral("&amp;"); break;
            case '<': out += QStringLiteral("&lt;"); break;
            case '>': out += QStringLiteral("&gt;"); break;
            case '"': out += QStringLiteral("&quot;"); break;
            case '\'': out += QStringLiteral("&apos;"); break;
            default: out += ch; break;
        }
    }
    return out;
}

QString fmtNs(double v) {
    if (!std::isfinite(v)) return QStringLiteral("—");
    return QString::number(v, 'f', 3) + QStringLiteral(" ns");
}

QString svgColor(const QColor& c) {
    return c.name(QColor::HexRgb);
}

bool writeTextAtomic(const QString& path, const QByteArray& bytes, QString* error) {
    if (path.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("Output path is empty.");
        return false;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = QStringLiteral("Could not open '%1': %2").arg(path, f.errorString());
        return false;
    }
    if (f.write(bytes) != bytes.size() || !f.commit()) {
        if (error) *error = QStringLiteral("Could not write '%1': %2").arg(path, f.errorString());
        return false;
    }
    return true;
}

QPointF cubicPoint(const QPointF& p0, const QPointF& c1, const QPointF& c2, const QPointF& p1, double t) {
    const double u = 1.0 - t;
    return p0 * (u * u * u) + c1 * (3.0 * u * u * t) + c2 * (3.0 * u * t * t) + p1 * (t * t * t);
}

int64_t safeGcd(int64_t a, int64_t b) {
    a = a < 0 ? -a : a;
    b = b < 0 ? -b : b;
    while (b != 0) {
        const int64_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

QString kindBadge(ClockNodeKind k) {
    switch (k) {
        case ClockNodeKind::Root: return QStringLiteral("CLK");
        case ClockNodeKind::Buffer: return QStringLiteral("BUF");
        case ClockNodeKind::Inverter: return QStringLiteral("INV");
        case ClockNodeKind::Gate: return QStringLiteral("ICG");
        case ClockNodeKind::Mux: return QStringLiteral("MUX");
        case ClockNodeKind::Divider: return QStringLiteral("DIV");
        case ClockNodeKind::Sink: return QStringLiteral("FF");
        case ClockNodeKind::MetaCell: return QStringLiteral("META");
    }
    return QStringLiteral("?");
}

ClockNodeKind inferKind(const QString& cellType, bool isRoot, bool isSink) {
    if (isRoot) return ClockNodeKind::Root;
    const QString t = cellType.toLower();
    if (t.contains(QStringLiteral("inv"))) return ClockNodeKind::Inverter;
    if (t.contains(QStringLiteral("mux"))) return ClockNodeKind::Mux;
    if (t.contains(QStringLiteral("div"))) return ClockNodeKind::Divider;
    if (t.contains(QStringLiteral("icg")) || t.contains(QStringLiteral("gate")) || t.contains(QStringLiteral("cg"))) return ClockNodeKind::Gate;
    if (t.contains(QStringLiteral("buf")) || t.contains(QStringLiteral("clkbuf"))) return ClockNodeKind::Buffer;
    return isSink ? ClockNodeKind::Sink : ClockNodeKind::Buffer;
}

QString relationShort(ClockRelation r) {
    switch (r) {
        case ClockRelation::Same: return QStringLiteral("same");
        case ClockRelation::Synchronous: return QStringLiteral("sync");
        case ClockRelation::Generated: return QStringLiteral("gen");
        case ClockRelation::Asynchronous: return QStringLiteral("async");
        case ClockRelation::Exclusive: return QStringLiteral("excl");
        case ClockRelation::Unknown: return QStringLiteral("?");
    }
    return QStringLiteral("?");
}

QColor relationColor(ClockRelation r, bool failing, const Theme& t) {
    if (failing) return t.fail;
    switch (r) {
        case ClockRelation::Same: return t.muted;
        case ClockRelation::Synchronous:
        case ClockRelation::Generated: return t.pass;
        case ClockRelation::Asynchronous: return t.warn;
        case ClockRelation::Exclusive: return t.muted;
        case ClockRelation::Unknown: return t.via;
    }
    return t.muted;
}

QStringList domainPaletteHex(bool dark) {
    if (dark) {
        return {QStringLiteral("#56b6c2"), QStringLiteral("#7cc47f"), QStringLiteral("#e5c07b"),
                QStringLiteral("#c678dd"), QStringLiteral("#61afef"), QStringLiteral("#e06c75"),
                QStringLiteral("#d19a66"), QStringLiteral("#4ec9b0")};
    }
    return {QStringLiteral("#0d7377"), QStringLiteral("#2e7d32"), QStringLiteral("#b26a00"),
            QStringLiteral("#7b1fa2"), QStringLiteral("#1565c0"), QStringLiteral("#c62828"),
            QStringLiteral("#a0522d"), QStringLiteral("#00838f")};
}

}  // namespace

QString clockNodeKindName(ClockNodeKind kind) {
    switch (kind) {
        case ClockNodeKind::Root: return QStringLiteral("root");
        case ClockNodeKind::Buffer: return QStringLiteral("buffer");
        case ClockNodeKind::Inverter: return QStringLiteral("inverter");
        case ClockNodeKind::Gate: return QStringLiteral("gate");
        case ClockNodeKind::Mux: return QStringLiteral("mux");
        case ClockNodeKind::Divider: return QStringLiteral("divider");
        case ClockNodeKind::Sink: return QStringLiteral("sink");
        case ClockNodeKind::MetaCell: return QStringLiteral("metacell");
    }
    return QStringLiteral("sink");
}

bool parseClockNodeKind(const QString& text, ClockNodeKind* out) {
    const QString k = text.trimmed().toLower();
    ClockNodeKind res;
    if (k == QStringLiteral("root")) res = ClockNodeKind::Root;
    else if (k == QStringLiteral("buffer") || k == QStringLiteral("buf")) res = ClockNodeKind::Buffer;
    else if (k == QStringLiteral("inverter") || k == QStringLiteral("inv")) res = ClockNodeKind::Inverter;
    else if (k == QStringLiteral("gate") || k == QStringLiteral("icg")) res = ClockNodeKind::Gate;
    else if (k == QStringLiteral("mux")) res = ClockNodeKind::Mux;
    else if (k == QStringLiteral("divider") || k == QStringLiteral("div")) res = ClockNodeKind::Divider;
    else if (k == QStringLiteral("sink") || k == QStringLiteral("ff")) res = ClockNodeKind::Sink;
    else if (k == QStringLiteral("metacell") || k == QStringLiteral("meta")) res = ClockNodeKind::MetaCell;
    else return false;
    if (out) *out = res;
    return true;
}

QString clockRelationName(ClockRelation rel) {
    switch (rel) {
        case ClockRelation::Same: return QStringLiteral("same");
        case ClockRelation::Synchronous: return QStringLiteral("synchronous");
        case ClockRelation::Generated: return QStringLiteral("generated");
        case ClockRelation::Asynchronous: return QStringLiteral("asynchronous");
        case ClockRelation::Exclusive: return QStringLiteral("exclusive");
        case ClockRelation::Unknown: return QStringLiteral("unknown");
    }
    return QStringLiteral("unknown");
}

bool parseClockRelation(const QString& text, ClockRelation* out) {
    const QString k = text.trimmed().toLower();
    ClockRelation res;
    if (k == QStringLiteral("same")) res = ClockRelation::Same;
    else if (k == QStringLiteral("synchronous") || k == QStringLiteral("sync")) res = ClockRelation::Synchronous;
    else if (k == QStringLiteral("generated") || k == QStringLiteral("gen")) res = ClockRelation::Generated;
    else if (k == QStringLiteral("asynchronous") || k == QStringLiteral("async")) res = ClockRelation::Asynchronous;
    else if (k == QStringLiteral("exclusive") || k == QStringLiteral("excl")) res = ClockRelation::Exclusive;
    else if (k == QStringLiteral("unknown") || k.isEmpty()) res = ClockRelation::Unknown;
    else return false;
    if (out) *out = res;
    return true;
}

// ---- ClockDomainMatrix ----

int ClockDomainMatrix::indexOf(const QString& domain) const {
    return domains.indexOf(domain);
}

void ClockDomainMatrix::resizeForDomains(const QStringList& domainNames) {
    domains = domainNames;
    const int n = static_cast<int>(domains.size());
    cells.clear();
    cells.resize(n);
    for (int i = 0; i < n; ++i) {
        cells[i].resize(n);
        for (int j = 0; j < n; ++j) {
            ClockCrossing& c = cells[i][j];
            c.fromDomain = domains[i];
            c.toDomain = domains[j];
            c.relation = (i == j) ? ClockRelation::Same : ClockRelation::Unknown;
            c.isSafe = true;
        }
    }
}

const ClockCrossing* ClockDomainMatrix::crossing(const QString& fromDomain, const QString& toDomain) const {
    const int r = indexOf(fromDomain);
    const int c = indexOf(toDomain);
    if (r < 0 || c < 0 || r >= cells.size() || c >= cells[r].size()) return nullptr;
    return &cells[r][c];
}

ClockCrossing* ClockDomainMatrix::mutableCrossing(const QString& fromDomain, const QString& toDomain) {
    const int r = indexOf(fromDomain);
    const int c = indexOf(toDomain);
    if (r < 0 || c < 0 || r >= cells.size() || c >= cells[r].size()) return nullptr;
    return &cells[r][c];
}

void ClockDomainMatrix::setCrossing(const ClockCrossing& c, bool symmetric) {
    if (ClockCrossing* dst = mutableCrossing(c.fromDomain, c.toDomain)) *dst = c;
    if (symmetric && c.fromDomain != c.toDomain) {
        if (ClockCrossing* rev = mutableCrossing(c.toDomain, c.fromDomain)) {
            rev->fromDomain = c.toDomain;
            rev->toDomain = c.fromDomain;
            rev->pathCount = c.pathCount;
            rev->worstSlack_ns = c.worstSlack_ns;
            rev->hasSlack = c.hasSlack;
            rev->relation = c.relation;
            rev->isSafe = c.isSafe;
            rev->endpointIds = c.endpointIds;
        }
    }
}

QJsonObject ClockDomainMatrix::toJson() const {
    QJsonArray domArr;
    for (const QString& d : domains) domArr.append(d);
    QJsonArray crossArr;
    for (int i = 0; i < cells.size(); ++i) {
        for (int j = 0; j < cells[i].size(); ++j) {
            const ClockCrossing& c = cells[i][j];
            if (i == j && c.pathCount == 0 && !c.hasSlack && c.endpointIds.isEmpty()) continue;
            if (!c.hasData() && !c.hasSlack && c.isSafe) continue;
            QJsonObject o;
            o.insert(QStringLiteral("from"), c.fromDomain);
            o.insert(QStringLiteral("to"), c.toDomain);
            o.insert(QStringLiteral("pathCount"), c.pathCount);
            if (c.hasSlack) o.insert(QStringLiteral("worstSlack_ns"), c.worstSlack_ns);
            o.insert(QStringLiteral("relation"), clockRelationName(c.relation));
            o.insert(QStringLiteral("isSafe"), c.isSafe);
            if (!c.endpointIds.isEmpty()) {
                QJsonArray eps;
                for (const QString& e : c.endpointIds) eps.append(e);
                o.insert(QStringLiteral("endpointIds"), eps);
            }
            crossArr.append(o);
        }
    }
    return QJsonObject{{QStringLiteral("domains"), domArr}, {QStringLiteral("crossings"), crossArr}};
}

bool ClockDomainMatrix::fromJson(const QJsonObject& obj, ClockDomainMatrix* out, QString* error) {
    if (!out) return false;
    const QJsonValue domVal = obj.value(QStringLiteral("domains"));
    if (!domVal.isArray()) {
        if (error) *error = QStringLiteral("Matrix 'domains' must be an array.");
        return false;
    }
    QStringList doms;
    QSet<QString> seen;
    const QJsonArray domArr = domVal.toArray();
    for (const QJsonValue& v : domArr) {
        if (!v.isString() || v.toString().trimmed().isEmpty()) {
            if (error) *error = QStringLiteral("Matrix domain entries must be non-empty strings.");
            return false;
        }
        const QString d = v.toString().trimmed();
        if (seen.contains(d)) {
            if (error) *error = QStringLiteral("Duplicate domain '%1' in matrix.").arg(d);
            return false;
        }
        seen.insert(d);
        doms.append(d);
    }
    ClockDomainMatrix tmp;
    tmp.resizeForDomains(doms);
    const QJsonValue crVal = obj.value(QStringLiteral("crossings"));
    if (!crVal.isUndefined()) {
        if (!crVal.isArray()) {
            if (error) *error = QStringLiteral("Matrix 'crossings' must be an array.");
            return false;
        }
        const QJsonArray crArr = crVal.toArray();
        for (const QJsonValue& v : crArr) {
            if (!v.isObject()) {
                if (error) *error = QStringLiteral("Matrix crossing must be an object.");
                return false;
            }
            const QJsonObject o = v.toObject();
            ClockCrossing c;
            c.fromDomain = o.value(QStringLiteral("from")).toString().trimmed();
            c.toDomain = o.value(QStringLiteral("to")).toString().trimmed();
            if (!seen.contains(c.fromDomain) || !seen.contains(c.toDomain)) {
                if (error) *error = QStringLiteral("Crossing references unknown domain '%1' -> '%2'.").arg(c.fromDomain, c.toDomain);
                return false;
            }
            if (!o.value(QStringLiteral("pathCount")).isUndefined()) {
                if (!isStrictInt(o.value(QStringLiteral("pathCount")), &c.pathCount) || c.pathCount < 0) {
                    if (error) *error = QStringLiteral("Crossing pathCount must be a non-negative integer.");
                    return false;
                }
            }
            if (!o.value(QStringLiteral("worstSlack_ns")).isUndefined()) {
                if (!isFiniteDouble(o.value(QStringLiteral("worstSlack_ns")), &c.worstSlack_ns)) {
                    if (error) *error = QStringLiteral("Crossing worstSlack_ns must be finite.");
                    return false;
                }
                c.hasSlack = true;
            }
            if (!o.value(QStringLiteral("relation")).isUndefined()) {
                if (!parseClockRelation(o.value(QStringLiteral("relation")).toString(), &c.relation)) {
                    if (error) *error = QStringLiteral("Unknown crossing relation.");
                    return false;
                }
            }
            if (!o.value(QStringLiteral("isSafe")).isUndefined()) {
                if (!o.value(QStringLiteral("isSafe")).isBool()) {
                    if (error) *error = QStringLiteral("Crossing isSafe must be a boolean.");
                    return false;
                }
                c.isSafe = o.value(QStringLiteral("isSafe")).toBool();
            }
            const QJsonValue epsVal = o.value(QStringLiteral("endpointIds"));
            if (epsVal.isArray()) {
                const QJsonArray epsArr = epsVal.toArray();
                for (const QJsonValue& ev : epsArr) {
                    if (ev.isString()) c.endpointIds.append(ev.toString());
                }
            }
            tmp.setCrossing(c, false);
        }
    }
    *out = std::move(tmp);
    return true;
}

// ---- ClockGraphModel ----

void ClockGraphModel::clear() {
    originalNodes_.clear();
    originalIndex_.clear();
    nodes_.clear();
    nodeIndex_.clear();
    domains_.clear();
    domainIndex_.clear();
    matrix_ = ClockDomainMatrix{};
    collapsedSubtreeIds_.clear();
    metaGroups_.clear();
    nextMetaSeq_ = 1;
}

bool ClockGraphModel::setGraph(const QVector<ClockNode>& nodes,
                               const QVector<ClockDomainInfo>& domains,
                               const QVector<ClockCrossing>& crossings,
                               QString* error) {
    QHash<QString, int> nIdx;
    QVector<ClockNode> cleanNodes = nodes;
    for (int i = 0; i < cleanNodes.size(); ++i) {
        ClockNode& n = cleanNodes[i];
        n.id = n.id.trimmed();
        if (n.id.isEmpty()) {
            if (error) *error = QStringLiteral("Clock node id cannot be empty.");
            return false;
        }
        if (nIdx.contains(n.id)) {
            if (error) *error = QStringLiteral("Duplicate clock node id '%1'.").arg(n.id);
            return false;
        }
        if (!std::isfinite(n.arrival_ns) || !std::isfinite(n.slew_ns) ||
            (n.hasDiePos && (!std::isfinite(n.diePos_um.x()) || !std::isfinite(n.diePos_um.y())))) {
            if (error) *error = QStringLiteral("Clock node '%1' contains non-finite numeric value.").arg(n.id);
            return false;
        }
        if (n.name.trimmed().isEmpty()) n.name = n.id;
        n.parentId = n.parentId.trimmed();
        n.domain = n.domain.trimmed();
        n.children.clear();
        n.isCollapsed = false;
        n.collapsedCount = 0;
        n.memberIds.clear();
        nIdx.insert(n.id, i);
    }

    // Validate parent references and wire child lists.
    for (const ClockNode& n : cleanNodes) {
        if (!n.parentId.isEmpty()) {
            if (n.parentId == n.id) {
                if (error) *error = QStringLiteral("Clock node '%1' cannot be its own parent.").arg(n.id);
                return false;
            }
            if (!nIdx.contains(n.parentId)) {
                if (error) *error = QStringLiteral("Clock node '%1' references missing parent '%2'.").arg(n.id, n.parentId);
                return false;
            }
            cleanNodes[nIdx.value(n.parentId)].children.append(n.id);
        }
    }

    // Detect cycles via 3-color DFS.
    QHash<QString, int> color;  // 0=unvisited, 1=visiting, 2=done
    for (const ClockNode& start : cleanNodes) {
        if (color.value(start.id, 0) != 0) continue;
        QVector<QPair<QString, int>> stk;
        stk.append({start.id, 0});
        color.insert(start.id, 1);
        while (!stk.isEmpty()) {
            QPair<QString, int>& top = stk.last();
            const ClockNode& cur = cleanNodes[nIdx.value(top.first)];
            if (top.second >= cur.children.size()) {
                color.insert(top.first, 2);
                stk.removeLast();
                continue;
            }
            const QString ch = cur.children[top.second++];
            const int state = color.value(ch, 0);
            if (state == 1) {
                if (error) *error = QStringLiteral("Cycle detected in clock graph involving '%1'.").arg(ch);
                return false;
            }
            if (state == 0) {
                color.insert(ch, 1);
                stk.append({ch, 0});
            }
        }
    }

    // Validate domains and auto-add any domain named by nodes.
    QHash<QString, int> dIdx;
    QVector<ClockDomainInfo> cleanDomains;
    for (ClockDomainInfo d : domains) {
        d.name = d.name.trimmed();
        if (d.name.isEmpty()) {
            if (error) *error = QStringLiteral("Clock domain name cannot be empty.");
            return false;
        }
        if (dIdx.contains(d.name)) {
            if (error) *error = QStringLiteral("Duplicate clock domain '%1'.").arg(d.name);
            return false;
        }
        if (!std::isfinite(d.period_ns) || d.period_ns < 0.0 || !std::isfinite(d.phaseOffset_ns)) {
            if (error) *error = QStringLiteral("Clock domain '%1' has invalid period or phase offset.").arg(d.name);
            return false;
        }
        if (d.multiplyBy <= 0 || d.divideBy <= 0) {
            if (error) *error = QStringLiteral("Clock domain '%1' multiply/divide factors must be positive.").arg(d.name);
            return false;
        }
        dIdx.insert(d.name, static_cast<int>(cleanDomains.size()));
        cleanDomains.append(d);
    }
    for (ClockNode& n : cleanNodes) {
        if (n.domain.isEmpty()) n.domain = QStringLiteral("default");
        if (!dIdx.contains(n.domain)) {
            ClockDomainInfo d;
            d.name = n.domain;
            dIdx.insert(d.name, static_cast<int>(cleanDomains.size()));
            cleanDomains.append(d);
        }
    }

    // Validate crossings against domain list.
    QStringList domNames;
    for (const ClockDomainInfo& d : cleanDomains) domNames.append(d.name);
    ClockDomainMatrix mat;
    mat.resizeForDomains(domNames);
    for (const ClockCrossing& c : crossings) {
        if (!dIdx.contains(c.fromDomain) || !dIdx.contains(c.toDomain)) {
            if (error) *error = QStringLiteral("Crossing references unknown domain '%1' -> '%2'.").arg(c.fromDomain, c.toDomain);
            return false;
        }
        if (c.pathCount < 0 || (c.hasSlack && !std::isfinite(c.worstSlack_ns))) {
            if (error) *error = QStringLiteral("Crossing '%1' -> '%2' has invalid count or slack.").arg(c.fromDomain, c.toDomain);
            return false;
        }
        mat.setCrossing(c, false);
    }

    originalNodes_ = std::move(cleanNodes);
    originalIndex_ = std::move(nIdx);
    domains_ = std::move(cleanDomains);
    domainIndex_ = std::move(dIdx);
    matrix_ = std::move(mat);
    collapsedSubtreeIds_.clear();
    metaGroups_.clear();
    nextMetaSeq_ = 1;

    recomputeMetrics();
    rebuildView();
    return true;
}

bool ClockGraphModel::fromFlowClockTreeJson(const QJsonObject& json, QString* error) {
    QVector<ClockNode> nodes;
    QVector<ClockDomainInfo> domains;
    QVector<ClockCrossing> crossings;

    auto ingestTree = [&](const QJsonObject& treeObj, const QString& fallbackName) -> bool {
        const QString clkName = treeObj.value(QStringLiteral("clock")).toString(
            treeObj.value(QStringLiteral("name")).toString(fallbackName)).trimmed();
        if (clkName.isEmpty()) {
            if (error) *error = QStringLiteral("Clock tree entry is missing a clock name.");
            return false;
        }
        ClockDomainInfo d;
        d.name = clkName;
        if (!treeObj.value(QStringLiteral("period_ns")).isUndefined()) {
            if (!isFiniteDouble(treeObj.value(QStringLiteral("period_ns")), &d.period_ns) || d.period_ns < 0.0) {
                if (error) *error = QStringLiteral("Clock '%1' period_ns must be non-negative and finite.").arg(clkName);
                return false;
            }
        }
        const QJsonValue nodesVal = treeObj.value(QStringLiteral("nodes"));
        if (!nodesVal.isArray()) {
            if (error) *error = QStringLiteral("Clock tree '%1' 'nodes' must be an array.").arg(clkName);
            return false;
        }
        const QJsonArray arr = nodesVal.toArray();
        // flow_clock_tree may give integer indices for parent or string ids.
        QVector<QString> idsByIndex;
        idsByIndex.reserve(arr.size());
        for (int i = 0; i < arr.size(); ++i) {
            if (!arr[i].isObject()) {
                if (error) *error = QStringLiteral("Clock node entry must be an object.");
                return false;
            }
            const QJsonObject o = arr[i].toObject();
            QString id = o.value(QStringLiteral("id")).toString().trimmed();
            if (id.isEmpty()) {
                const QString nm = o.value(QStringLiteral("name")).toString().trimmed();
                id = nm.isEmpty() ? QStringLiteral("%1/%2").arg(clkName).arg(i) : QStringLiteral("%1:%2").arg(clkName, nm);
            }
            idsByIndex.append(id);
        }
        for (int i = 0; i < arr.size(); ++i) {
            const QJsonObject o = arr[i].toObject();
            ClockNode n;
            n.id = idsByIndex[i];
            n.name = o.value(QStringLiteral("name")).toString(n.id).trimmed();
            n.cellType = o.value(QStringLiteral("cell")).toString(o.value(QStringLiteral("cellType")).toString()).trimmed();
            n.domain = o.value(QStringLiteral("domain")).toString(clkName).trimmed();
            const QJsonValue pVal = o.value(QStringLiteral("parent"));
            if (pVal.isDouble()) {
                int pIdx = -1;
                if (isStrictInt(pVal, &pIdx) && pIdx >= 0 && pIdx < idsByIndex.size()) n.parentId = idsByIndex[pIdx];
            } else if (pVal.isString()) {
                n.parentId = pVal.toString().trimmed();
            } else if (o.value(QStringLiteral("parentId")).isString()) {
                n.parentId = o.value(QStringLiteral("parentId")).toString().trimmed();
            }
            double arrNs = 0.0;
            if (!o.value(QStringLiteral("arrival_ns")).isUndefined()) {
                if (!isFiniteDouble(o.value(QStringLiteral("arrival_ns")), &arrNs)) {
                    if (error) *error = QStringLiteral("Node '%1' arrival_ns must be finite.").arg(n.id);
                    return false;
                }
            } else if (!o.value(QStringLiteral("arrival")).isUndefined()) {
                if (!isFiniteDouble(o.value(QStringLiteral("arrival")), &arrNs)) {
                    if (error) *error = QStringLiteral("Node '%1' arrival must be finite.").arg(n.id);
                    return false;
                }
            }
            n.arrival_ns = arrNs;
            if (!o.value(QStringLiteral("slew_ns")).isUndefined() && !isFiniteDouble(o.value(QStringLiteral("slew_ns")), &n.slew_ns)) {
                if (error) *error = QStringLiteral("Node '%1' slew_ns must be finite.").arg(n.id);
                return false;
            }
            if (o.value(QStringLiteral("fanout")).isDouble()) isStrictInt(o.value(QStringLiteral("fanout")), &n.fanout);
            const bool isSink = o.value(QStringLiteral("sink")).toBool(false) ||
                                o.value(QStringLiteral("isSink")).toBool(false);
            if (o.value(QStringLiteral("kind")).isString()) {
                ClockNodeKind k;
                if (parseClockNodeKind(o.value(QStringLiteral("kind")).toString(), &k)) n.kind = k;
                else n.kind = inferKind(n.cellType, n.parentId.isEmpty(), isSink);
            } else {
                n.kind = inferKind(n.cellType, n.parentId.isEmpty(), isSink);
            }
            if (o.value(QStringLiteral("x_um")).isDouble() && o.value(QStringLiteral("y_um")).isDouble()) {
                n.diePos_um = QPointF(o.value(QStringLiteral("x_um")).toDouble(), o.value(QStringLiteral("y_um")).toDouble());
                n.hasDiePos = true;
            }
            if (n.parentId.isEmpty() && d.sourceNodeId.isEmpty()) d.sourceNodeId = n.id;
            nodes.append(n);
        }
        domains.append(d);
        return true;
    };

    const QJsonValue clocksVal = json.value(QStringLiteral("clocks"));
    if (clocksVal.isArray()) {
        const QJsonArray arr = clocksVal.toArray();
        for (int i = 0; i < arr.size(); ++i) {
            if (!arr[i].isObject()) {
                if (error) *error = QStringLiteral("Entry in 'clocks' must be an object.");
                return false;
            }
            if (!ingestTree(arr[i].toObject(), QStringLiteral("clk_%1").arg(i))) return false;
        }
    } else if (json.value(QStringLiteral("nodes")).isArray()) {
        if (!ingestTree(json, QStringLiteral("clk0"))) return false;
    } else {
        if (error) *error = QStringLiteral("Expected 'clocks' array or single tree with 'nodes' array.");
        return false;
    }

    return setGraph(nodes, domains, crossings, error);
}

QJsonObject ClockGraphModel::toJson() const {
    QJsonArray domArr;
    for (const ClockDomainInfo& d : domains_) {
        QJsonObject o;
        o.insert(QStringLiteral("name"), d.name);
        o.insert(QStringLiteral("period_ns"), d.period_ns);
        if (!d.sourceNodeId.isEmpty()) o.insert(QStringLiteral("sourceNodeId"), d.sourceNodeId);
        if (!d.masterDomain.isEmpty()) o.insert(QStringLiteral("masterDomain"), d.masterDomain);
        o.insert(QStringLiteral("multiplyBy"), d.multiplyBy);
        o.insert(QStringLiteral("divideBy"), d.divideBy);
        o.insert(QStringLiteral("phaseOffset_ns"), d.phaseOffset_ns);
        o.insert(QStringLiteral("minLatency_ns"), d.minLatency_ns);
        o.insert(QStringLiteral("maxLatency_ns"), d.maxLatency_ns);
        o.insert(QStringLiteral("skew_ns"), d.skew_ns);
        o.insert(QStringLiteral("sinkCount"), d.sinkCount);
        if (d.color.isValid()) o.insert(QStringLiteral("color"), d.color.name(QColor::HexRgb));
        domArr.append(o);
    }
    QJsonArray nodeArr;
    for (const ClockNode& n : originalNodes_) {
        QJsonObject o;
        o.insert(QStringLiteral("id"), n.id);
        o.insert(QStringLiteral("name"), n.name);
        o.insert(QStringLiteral("cellType"), n.cellType);
        o.insert(QStringLiteral("kind"), clockNodeKindName(n.kind));
        o.insert(QStringLiteral("domain"), n.domain);
        if (!n.parentId.isEmpty()) o.insert(QStringLiteral("parentId"), n.parentId);
        o.insert(QStringLiteral("arrival_ns"), n.arrival_ns);
        o.insert(QStringLiteral("slew_ns"), n.slew_ns);
        o.insert(QStringLiteral("fanout"), n.fanout);
        if (n.hasDiePos) {
            o.insert(QStringLiteral("x_um"), n.diePos_um.x());
            o.insert(QStringLiteral("y_um"), n.diePos_um.y());
        }
        nodeArr.append(o);
    }
    return QJsonObject{
        {QStringLiteral("schemaVersion"), kSchemaVersion},
        {QStringLiteral("domains"), domArr},
        {QStringLiteral("nodes"), nodeArr},
        {QStringLiteral("matrix"), matrix_.toJson()},
    };
}

bool ClockGraphModel::fromJson(const QJsonObject& json, QString* error) {
    int ver = 0;
    if (!isStrictInt(json.value(QStringLiteral("schemaVersion")), &ver) || ver != kSchemaVersion) {
        if (error) *error = QStringLiteral("Unsupported or missing clock graph schemaVersion.");
        return false;
    }
    const QJsonValue domVal = json.value(QStringLiteral("domains"));
    const QJsonValue nodeVal = json.value(QStringLiteral("nodes"));
    if (!domVal.isArray() || !nodeVal.isArray()) {
        if (error) *error = QStringLiteral("Clock graph JSON requires 'domains' and 'nodes' arrays.");
        return false;
    }

    QVector<ClockDomainInfo> domains;
    const QJsonArray domArr = domVal.toArray();
    for (const QJsonValue& v : domArr) {
        if (!v.isObject()) {
            if (error) *error = QStringLiteral("Clock domain entry must be an object.");
            return false;
        }
        const QJsonObject o = v.toObject();
        ClockDomainInfo d;
        d.name = o.value(QStringLiteral("name")).toString().trimmed();
        if (!o.value(QStringLiteral("period_ns")).isUndefined() && !isFiniteDouble(o.value(QStringLiteral("period_ns")), &d.period_ns)) {
            if (error) *error = QStringLiteral("Domain period_ns must be finite.");
            return false;
        }
        d.sourceNodeId = o.value(QStringLiteral("sourceNodeId")).toString().trimmed();
        d.masterDomain = o.value(QStringLiteral("masterDomain")).toString().trimmed();
        if (!o.value(QStringLiteral("multiplyBy")).isUndefined() && !isStrictInt(o.value(QStringLiteral("multiplyBy")), &d.multiplyBy)) {
            if (error) *error = QStringLiteral("Domain multiplyBy must be an integer.");
            return false;
        }
        if (!o.value(QStringLiteral("divideBy")).isUndefined() && !isStrictInt(o.value(QStringLiteral("divideBy")), &d.divideBy)) {
            if (error) *error = QStringLiteral("Domain divideBy must be an integer.");
            return false;
        }
        if (!o.value(QStringLiteral("phaseOffset_ns")).isUndefined() && !isFiniteDouble(o.value(QStringLiteral("phaseOffset_ns")), &d.phaseOffset_ns)) {
            if (error) *error = QStringLiteral("Domain phaseOffset_ns must be finite.");
            return false;
        }
        const QString colStr = o.value(QStringLiteral("color")).toString().trimmed();
        if (!colStr.isEmpty()) d.color = QColor(colStr);
        domains.append(d);
    }

    QVector<ClockNode> nodes;
    const QJsonArray nodeArr = nodeVal.toArray();
    for (const QJsonValue& v : nodeArr) {
        if (!v.isObject()) {
            if (error) *error = QStringLiteral("Clock node entry must be an object.");
            return false;
        }
        const QJsonObject o = v.toObject();
        ClockNode n;
        n.id = o.value(QStringLiteral("id")).toString().trimmed();
        n.name = o.value(QStringLiteral("name")).toString(n.id).trimmed();
        n.cellType = o.value(QStringLiteral("cellType")).toString().trimmed();
        if (!parseClockNodeKind(o.value(QStringLiteral("kind")).toString(QStringLiteral("sink")), &n.kind)) {
            if (error) *error = QStringLiteral("Unknown clock node kind for '%1'.").arg(n.id);
            return false;
        }
        n.domain = o.value(QStringLiteral("domain")).toString().trimmed();
        n.parentId = o.value(QStringLiteral("parentId")).toString().trimmed();
        if (!o.value(QStringLiteral("arrival_ns")).isUndefined() && !isFiniteDouble(o.value(QStringLiteral("arrival_ns")), &n.arrival_ns)) {
            if (error) *error = QStringLiteral("Node '%1' arrival_ns must be finite.").arg(n.id);
            return false;
        }
        if (!o.value(QStringLiteral("slew_ns")).isUndefined() && !isFiniteDouble(o.value(QStringLiteral("slew_ns")), &n.slew_ns)) {
            if (error) *error = QStringLiteral("Node '%1' slew_ns must be finite.").arg(n.id);
            return false;
        }
        if (!o.value(QStringLiteral("fanout")).isUndefined() && !isStrictInt(o.value(QStringLiteral("fanout")), &n.fanout)) {
            if (error) *error = QStringLiteral("Node '%1' fanout must be an integer.").arg(n.id);
            return false;
        }
        if (!o.value(QStringLiteral("x_um")).isUndefined() || !o.value(QStringLiteral("y_um")).isUndefined()) {
            double x = 0.0, y = 0.0;
            if (!isFiniteDouble(o.value(QStringLiteral("x_um")), &x) || !isFiniteDouble(o.value(QStringLiteral("y_um")), &y)) {
                if (error) *error = QStringLiteral("Node '%1' coordinates must be finite.").arg(n.id);
                return false;
            }
            n.diePos_um = QPointF(x, y);
            n.hasDiePos = true;
        }
        nodes.append(n);
    }

    QVector<ClockCrossing> crossings;
    const QJsonValue matVal = json.value(QStringLiteral("matrix"));
    if (!matVal.isUndefined()) {
        if (!matVal.isObject()) {
            if (error) *error = QStringLiteral("Clock graph 'matrix' must be an object.");
            return false;
        }
        ClockDomainMatrix mat;
        if (!ClockDomainMatrix::fromJson(matVal.toObject(), &mat, error)) return false;
        for (int i = 0; i < mat.cells.size(); ++i) {
            for (int j = 0; j < mat.cells[i].size(); ++j) {
                const ClockCrossing& c = mat.cells[i][j];
                if (c.hasData() || c.hasSlack || !c.isSafe) crossings.append(c);
            }
        }
    }

    return setGraph(nodes, domains, crossings, error);
}

void ClockGraphModel::recomputeMetrics() {
    // Compute depth and arrival delta from roots via BFS.
    QQueue<QString> q;
    for (ClockNode& n : originalNodes_) {
        if (n.parentId.isEmpty()) {
            n.depth = 0;
            n.arrivalDelta_ns = n.arrival_ns;
            q.enqueue(n.id);
        }
    }
    while (!q.isEmpty()) {
        const QString id = q.dequeue();
        const ClockNode& cur = originalNodes_[originalIndex_.value(id)];
        for (const QString& cid : cur.children) {
            ClockNode& ch = originalNodes_[originalIndex_.value(cid)];
            ch.depth = cur.depth + 1;
            ch.arrivalDelta_ns = ch.arrival_ns - cur.arrival_ns;
            q.enqueue(cid);
        }
    }
    // Reset and compute per-domain sink latency & skew.
    for (ClockDomainInfo& d : domains_) {
        d.minLatency_ns = 0.0;
        d.maxLatency_ns = 0.0;
        d.skew_ns = 0.0;
        d.sinkCount = 0;
    }
    QHash<QString, bool> hasAny;
    for (ClockNode& n : originalNodes_) {
        if (n.fanout <= 0) n.fanout = static_cast<int>(n.children.size());
        n.minArrival_ns = n.arrival_ns;
        n.maxArrival_ns = n.arrival_ns;
        n.avgArrival_ns = n.arrival_ns;
        if (n.kind != ClockNodeKind::Sink) continue;
        const int di = domainIndex_.value(n.domain, -1);
        if (di < 0) continue;
        ClockDomainInfo& d = domains_[di];
        if (!hasAny.value(d.name, false)) {
            d.minLatency_ns = n.arrival_ns;
            d.maxLatency_ns = n.arrival_ns;
            hasAny.insert(d.name, true);
        } else {
            d.minLatency_ns = std::min(d.minLatency_ns, n.arrival_ns);
            d.maxLatency_ns = std::max(d.maxLatency_ns, n.arrival_ns);
        }
        ++d.sinkCount;
        if (d.sourceNodeId.isEmpty() && n.parentId.isEmpty()) d.sourceNodeId = n.id;
    }
    for (ClockDomainInfo& d : domains_) {
        if (d.sinkCount > 0) d.skew_ns = d.maxLatency_ns - d.minLatency_ns;
    }
}

QString ClockGraphModel::linearRoleSignature(const QString& realNodeId, QStringList* subtreeIds) const {
    const ClockNode& n = originalNodes_[originalIndex_.value(realNodeId)];
    if (subtreeIds) subtreeIds->append(realNodeId);
    if (n.children.isEmpty()) {
        return QStringLiteral("%1|%2|%3|leaf").arg(clockNodeKindName(n.kind), n.cellType, n.domain);
    }
    if (n.children.size() == 1) {
        return QStringLiteral("%1|%2|%3>(%4)")
            .arg(clockNodeKindName(n.kind), n.cellType, n.domain,
                 linearRoleSignature(n.children.first(), subtreeIds));
    }
    return QString();  // Branching subtrees are not auto-collapsed into MetaCells.
}

int ClockGraphModel::collapseMetaCells(int minGroupSize) {
    if (minGroupSize < 2) minGroupSize = 2;
    metaGroups_.clear();
    // Group children of each visible parent by structural role signature.
    QSet<QString> alreadyGrouped;
    for (const ClockNode& parent : originalNodes_) {
        if (parent.children.size() < minGroupSize) continue;
        if (collapsedSubtreeIds_.contains(parent.id)) continue;
        QHash<QString, QStringList> buckets;
        QHash<QString, QStringList> bucketHidden;
        for (const QString& cid : parent.children) {
            if (alreadyGrouped.contains(cid) || collapsedSubtreeIds_.contains(cid)) continue;
            QStringList subIds;
            const QString sig = linearRoleSignature(cid, &subIds);
            if (sig.isEmpty()) continue;
            buckets[sig].append(cid);
            bucketHidden[sig].append(subIds);
        }
        QStringList keys = buckets.keys();
        std::sort(keys.begin(), keys.end());
        for (const QString& sig : keys) {
            const QStringList& members = buckets.value(sig);
            if (members.size() < minGroupSize) continue;
            const ClockNode& first = originalNodes_[originalIndex_.value(members.first())];
            MetaGroup g;
            g.id = QStringLiteral("__meta_%1").arg(nextMetaSeq_++);
            g.parentId = parent.id;
            g.domain = first.domain;
            g.cellType = first.cellType;
            g.kind = first.kind;
            g.memberIds = members;
            g.hiddenIds = bucketHidden.value(sig);
            for (const QString& h : g.hiddenIds) alreadyGrouped.insert(h);
            metaGroups_.append(g);
        }
    }
    rebuildView();
    return static_cast<int>(metaGroups_.size());
}

bool ClockGraphModel::expandMetaCell(const QString& metaId) {
    for (int i = 0; i < metaGroups_.size(); ++i) {
        if (metaGroups_[i].id == metaId) {
            metaGroups_.removeAt(i);
            rebuildView();
            return true;
        }
    }
    return false;
}

bool ClockGraphModel::collapseSubtree(const QString& nodeId, bool collapsed) {
    if (!originalIndex_.contains(nodeId)) return false;
    if (collapsed) collapsedSubtreeIds_.insert(nodeId);
    else collapsedSubtreeIds_.remove(nodeId);
    rebuildView();
    return true;
}

QSet<QString> ClockGraphModel::spineOf(const QString& nodeId) const {
    QSet<QString> spine;
    if (!originalIndex_.contains(nodeId)) return spine;
    // Ancestors including nodeId
    QString cur = nodeId;
    while (!cur.isEmpty() && originalIndex_.contains(cur)) {
        spine.insert(cur);
        cur = originalNodes_[originalIndex_.value(cur)].parentId;
    }
    // Descendants
    QQueue<QString> q;
    q.enqueue(nodeId);
    while (!q.isEmpty()) {
        const QString id = q.dequeue();
        const ClockNode& n = originalNodes_[originalIndex_.value(id)];
        for (const QString& ch : n.children) {
            if (!spine.contains(ch)) {
                spine.insert(ch);
                q.enqueue(ch);
            }
        }
    }
    return spine;
}

bool ClockGraphModel::collapseSideBranches(const QString& focusNodeId, QString* error) {
    if (!originalIndex_.contains(focusNodeId)) {
        if (error) *error = QStringLiteral("Focus node '%1' does not exist.").arg(focusNodeId);
        return false;
    }
    metaGroups_.clear();
    collapsedSubtreeIds_.clear();
    const QSet<QString> keep = spineOf(focusNodeId);
    // Group non-spine children of spine nodes into a single collapsible MetaCell per spine parent.
    for (const QString& sid : keep) {
        const ClockNode& parent = originalNodes_[originalIndex_.value(sid)];
        QStringList offSpine;
        QStringList hidden;
        for (const QString& cid : parent.children) {
            if (keep.contains(cid)) continue;
            offSpine.append(cid);
            // BFS collect full off-spine subtree.
            QQueue<QString> q;
            q.enqueue(cid);
            while (!q.isEmpty()) {
                const QString cur = q.dequeue();
                hidden.append(cur);
                for (const QString& ch : originalNodes_[originalIndex_.value(cur)].children) q.enqueue(ch);
            }
        }
        if (offSpine.isEmpty()) continue;
        const ClockNode& first = originalNodes_[originalIndex_.value(offSpine.first())];
        MetaGroup g;
        g.id = QStringLiteral("__meta_%1").arg(nextMetaSeq_++);
        g.parentId = parent.id;
        g.domain = first.domain;
        g.cellType = QStringLiteral("side_branch");
        g.kind = ClockNodeKind::MetaCell;
        g.memberIds = offSpine;
        g.hiddenIds = hidden;
        metaGroups_.append(g);
    }
    rebuildView();
    return true;
}

void ClockGraphModel::expandAll() {
    collapsedSubtreeIds_.clear();
    metaGroups_.clear();
    rebuildView();
}

void ClockGraphModel::rebuildView() {
    QSet<QString> hidden;
    for (const MetaGroup& g : metaGroups_) {
        for (const QString& h : g.hiddenIds) hidden.insert(h);
    }
    // Hide descendants of collapsed subtrees.
    for (const QString& cid : collapsedSubtreeIds_) {
        if (!originalIndex_.contains(cid)) continue;
        QQueue<QString> q;
        for (const QString& ch : originalNodes_[originalIndex_.value(cid)].children) q.enqueue(ch);
        while (!q.isEmpty()) {
            const QString id = q.dequeue();
            hidden.insert(id);
            for (const QString& ch : originalNodes_[originalIndex_.value(id)].children) q.enqueue(ch);
        }
    }

    nodes_.clear();
    nodeIndex_.clear();
    for (const ClockNode& src : originalNodes_) {
        if (hidden.contains(src.id)) continue;
        ClockNode n = src;
        n.children.clear();
        n.isCollapsed = collapsedSubtreeIds_.contains(n.id);
        nodes_.append(n);
        nodeIndex_.insert(n.id, static_cast<int>(nodes_.size()) - 1);
    }
    for (const MetaGroup& g : metaGroups_) {
        if (hidden.contains(g.parentId) || !nodeIndex_.contains(g.parentId)) continue;
        ClockNode m;
        m.id = g.id;
        m.kind = ClockNodeKind::MetaCell;
        m.domain = g.domain;
        m.cellType = g.cellType;
        m.parentId = g.parentId;
        m.isCollapsed = true;
        m.collapsedCount = static_cast<int>(g.memberIds.size());
        m.memberIds = g.memberIds;
        m.name = QStringLiteral("%1 ×%2").arg(g.cellType.isEmpty() ? clockNodeKindName(g.kind) : g.cellType).arg(m.collapsedCount);
        double minA = std::numeric_limits<double>::infinity();
        double maxA = -std::numeric_limits<double>::infinity();
        double sumA = 0.0;
        double maxSlew = 0.0;
        int depth = 0;
        for (const QString& mid : g.memberIds) {
            const ClockNode& mn = originalNodes_[originalIndex_.value(mid)];
            minA = std::min(minA, mn.arrival_ns);
            maxA = std::max(maxA, mn.arrival_ns);
            sumA += mn.arrival_ns;
            maxSlew = std::max(maxSlew, mn.slew_ns);
            depth = mn.depth;
        }
        m.depth = depth;
        m.minArrival_ns = std::isfinite(minA) ? minA : 0.0;
        m.maxArrival_ns = std::isfinite(maxA) ? maxA : 0.0;
        m.avgArrival_ns = g.memberIds.isEmpty() ? 0.0 : sumA / g.memberIds.size();
        m.arrival_ns = m.avgArrival_ns;
        m.slew_ns = maxSlew;
        m.fanout = m.collapsedCount;
        nodes_.append(m);
        nodeIndex_.insert(m.id, static_cast<int>(nodes_.size()) - 1);
    }
    for (const ClockNode& n : nodes_) {
        if (!n.parentId.isEmpty() && nodeIndex_.contains(n.parentId)) {
            nodes_[nodeIndex_.value(n.parentId)].children.append(n.id);
        }
    }
}

const ClockNode* ClockGraphModel::findNode(const QString& id) const {
    const int i = nodeIndex_.value(id, -1);
    return i >= 0 ? &nodes_[i] : nullptr;
}

const ClockNode* ClockGraphModel::findOriginalNode(const QString& id) const {
    const int i = originalIndex_.value(id, -1);
    return i >= 0 ? &originalNodes_[i] : nullptr;
}

QVector<ClockNode> ClockGraphModel::nodesInDomain(const QString& domain) const {
    QVector<ClockNode> out;
    for (const ClockNode& n : nodes_) {
        if (domain.isEmpty() || n.domain == domain) out.append(n);
    }
    return out;
}

const ClockDomainInfo* ClockGraphModel::findDomain(const QString& name) const {
    const int i = domainIndex_.value(name, -1);
    return i >= 0 ? &domains_[i] : nullptr;
}

QVector<ClockCrossing> ClockGraphModel::crossings() const {
    QVector<ClockCrossing> out;
    for (int i = 0; i < matrix_.cells.size(); ++i) {
        for (int j = 0; j < matrix_.cells[i].size(); ++j) {
            if (i == j) continue;
            const ClockCrossing& c = matrix_.cells[i][j];
            if (c.hasData() || c.hasSlack || !c.isSafe) out.append(c);
        }
    }
    return out;
}

int ClockGraphModel::sinkCount() const {
    int total = 0;
    for (const ClockDomainInfo& d : domains_) total += d.sinkCount;
    return total;
}

int ClockGraphModel::hiddenNodeCount() const {
    return std::max(0, static_cast<int>(originalNodes_.size()) - static_cast<int>(nodes_.size()) + static_cast<int>(metaGroups_.size()));
}

bool ClockGraphModel::isNodeVisible(const QString& id) const {
    return nodeIndex_.contains(id);
}

bool ClockGraphModel::isMetaCell(const QString& nodeId) const {
    const ClockNode* n = findNode(nodeId);
    return n && n->kind == ClockNodeKind::MetaCell;
}

QStringList ClockGraphModel::metaMemberIds(const QString& metaId) const {
    for (const MetaGroup& g : metaGroups_) {
        if (g.id == metaId) return g.memberIds;
    }
    return {};
}

ClockDomainRatio ClockGraphModel::computePeriodRatio(double periodA_ns, double periodB_ns, int maxCycles, double relTol) {
    ClockDomainRatio r;
    r.periodA_ns = periodA_ns;
    r.periodB_ns = periodB_ns;
    if (!std::isfinite(periodA_ns) || !std::isfinite(periodB_ns) || periodA_ns <= 0.0 || periodB_ns <= 0.0) {
        r.reason = QStringLiteral("Periods must be positive finite numbers.");
        return r;
    }
    if (maxCycles <= 0) maxCycles = 1024;
    if (!std::isfinite(relTol) || relTol <= 0.0) relTol = 1e-6;
    r.valid = true;

    // Search smallest integer cycle counts (a, b) with a * periodA ~= b * periodB (overflow-safe).
    const double ratio = periodB_ns / periodA_ns;
    if (!std::isfinite(ratio) || ratio > 1e6 || ratio < 1e-6) {
        r.isAsynchronous = true;
        r.reason = QStringLiteral("Period ratio exceeds bounded synchronous range.");
        return r;
    }
    int64_t bestA = 0, bestB = 0;
    double bestErr = std::numeric_limits<double>::infinity();
    for (int64_t b = 1; b <= maxCycles; ++b) {
        const double af = static_cast<double>(b) * ratio;
        if (af > static_cast<double>(maxCycles)) break;
        const int64_t a = std::max<int64_t>(1, static_cast<int64_t>(std::llround(af)));
        if (a > maxCycles) continue;
        const double tA = static_cast<double>(a) * periodA_ns;
        const double tB = static_cast<double>(b) * periodB_ns;
        const double err = std::fabs(tA - tB) / std::max(tA, tB);
        if (err <= relTol) {
            const int64_t g = safeGcd(a, b);
            bestA = a / g;
            bestB = b / g;
            bestErr = err;
            break;
        }
        if (err < bestErr) {
            bestErr = err;
            bestA = a;
            bestB = b;
        }
    }
    if (bestA > 0 && bestB > 0 && bestErr <= relTol) {
        r.ratioA = bestA;
        r.ratioB = bestB;
        r.commonPeriod_ns = static_cast<double>(bestA) * periodA_ns;
        r.relativeError = bestErr;
        r.isHarmonic = (bestA == 1 || bestB == 1);
        r.isAsynchronous = false;
        r.reason = r.isHarmonic ? QStringLiteral("Harmonic periods.") : QStringLiteral("Rational synchronous ratio.");
    } else {
        r.relativeError = bestErr;
        r.isAsynchronous = true;
        r.reason = QStringLiteral("No small integer LCM within %1 cycles.").arg(maxCycles);
    }
    return r;
}

ClockDomainRatio ClockGraphModel::computeDomainRatio(const QString& domainA, const QString& domainB,
                                                     int maxCycles, double relTol) const {
    const ClockDomainInfo* da = findDomain(domainA);
    const ClockDomainInfo* db = findDomain(domainB);
    ClockDomainRatio r;
    r.domainA = domainA;
    r.domainB = domainB;
    if (!da || !db) {
        r.reason = QStringLiteral("Unknown clock domain.");
        return r;
    }
    r = computePeriodRatio(da->period_ns, db->period_ns, maxCycles, relTol);
    r.domainA = domainA;
    r.domainB = domainB;
    if (const ClockCrossing* c = matrix_.crossing(domainA, domainB)) {
        if (c->relation == ClockRelation::Asynchronous || c->relation == ClockRelation::Exclusive) {
            r.isAsynchronous = true;
            r.reason = QStringLiteral("Declared %1 crossing.").arg(clockRelationName(c->relation));
        }
    }
    return r;
}

QColor ClockGraphModel::domainColor(const QString& domainName, const Theme& theme, int domainIndex) {
    const QStringList pal = domainPaletteHex(theme.dark);
    int idx = domainIndex;
    if (idx < 0) {
        uint32_t h = 2166136261u;
        for (QChar ch : domainName) {
            h ^= ch.unicode();
            h *= 16777619u;
        }
        idx = static_cast<int>(h % static_cast<uint32_t>(pal.size()));
    } else {
        idx = idx % static_cast<int>(pal.size());
    }
    return QColor(pal[idx]);
}

QColor ClockGraphModel::resolvedDomainColor(const QString& domainName, const Theme& theme) const {
    const int i = domainIndex_.value(domainName, -1);
    if (i >= 0 && domains_[i].color.isValid()) return domains_[i].color;
    return domainColor(domainName, theme, i);
}

// ---- ClockGraphCanvas ----

ClockGraphCanvas::ClockGraphCanvas(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(QStringLiteral("Clock graph canvas"));
    connect(qobject_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { update(); });
}

void ClockGraphCanvas::setModel(ClockGraphModel* model) {
    model_ = model;
    refresh();
}

void ClockGraphCanvas::refresh() {
    rebuildLayout();
    if (pendingFit_) applyFit();
    update();
}

void ClockGraphCanvas::setDomainFilter(const QString& domain) {
    if (domainFilter_ == domain) return;
    domainFilter_ = domain;
    pendingFit_ = true;
    refresh();
}

void ClockGraphCanvas::setShowFlylines(bool show) {
    showFlylines_ = show;
    update();
}

void ClockGraphCanvas::setOrientation(Qt::Orientation orientation) {
    orientation_ = orientation;
    pendingFit_ = true;
    refresh();
}

void ClockGraphCanvas::setSelectedNode(const QString& nodeId) {
    if (selectedNodeId_ == nodeId) return;
    selectedNodeId_ = nodeId;
    update();
}

void ClockGraphCanvas::fitToView() {
    if (width() <= 60 || height() <= 60 || sceneBounds_.isEmpty()) {
        pendingFit_ = true;
        return;
    }
    pendingFit_ = false;
    applyFit();
    update();
}

void ClockGraphCanvas::applyFit() {
    if (sceneBounds_.isEmpty() || width() <= 20 || height() <= 20) {
        zoom_ = 1.0;
        pan_ = QPointF(0, 0);
        return;
    }
    const double pad = 28.0;
    const double zx = (width() - 2.0 * pad) / std::max(1.0, sceneBounds_.width());
    const double zy = (height() - 2.0 * pad) / std::max(1.0, sceneBounds_.height());
    zoom_ = std::clamp(std::min(zx, zy), 0.15, 2.5);
    const QPointF sc = sceneBounds_.center();
    pan_ = QPointF(width() * 0.5, height() * 0.5) - sc * zoom_;
}

void ClockGraphCanvas::zoomBy(double factor, const QPointF& anchor) {
    if (!std::isfinite(factor) || factor <= 0.0) return;
    const QPointF pivot = anchor.isNull() ? QPointF(width() * 0.5, height() * 0.5) : anchor;
    const QPointF sceneBefore = widgetToScene(pivot);
    zoom_ = std::clamp(zoom_ * factor, 0.15, 4.0);
    pan_ = pivot - sceneBefore * zoom_;
    update();
}

QPointF ClockGraphCanvas::sceneToWidget(const QPointF& scenePt) const {
    return scenePt * zoom_ + pan_;
}

QPointF ClockGraphCanvas::widgetToScene(const QPointF& widgetPt) const {
    return (widgetPt - pan_) / std::max(0.05, zoom_);
}

QRectF ClockGraphCanvas::sceneToWidget(const QRectF& sceneRect) const {
    return QRectF(sceneToWidget(sceneRect.topLeft()), sceneToWidget(sceneRect.bottomRight()));
}

void ClockGraphCanvas::rebuildLayout() {
    layoutNodes_.clear();
    layoutIndex_.clear();
    layoutLanes_.clear();
    flylines_.clear();
    sceneBounds_ = QRectF();
    if (!model_ || model_->isEmpty()) return;

    const Theme& t = Theme::current();
    const double nodeW = 120.0;
    const double nodeH = 44.0;
    const double stepX = 165.0;
    const double stepY = 66.0;
    const double laneGap = 40.0;

    double laneY = 20.0;
    QHash<QString, QPointF> laneAnchors;
    for (const ClockDomainInfo& dom : model_->domains()) {
        if (!domainFilter_.isEmpty() && dom.name != domainFilter_) continue;
        const QVector<ClockNode> dnodes = model_->nodesInDomain(dom.name);
        if (dnodes.isEmpty()) continue;

        QHash<int, QVector<ClockNode>> byDepth;
        int maxDepth = 0;
        for (const ClockNode& n : dnodes) {
            byDepth[n.depth].append(n);
            maxDepth = std::max(maxDepth, n.depth);
        }
        int maxRows = 1;
        for (auto it = byDepth.cbegin(); it != byDepth.cend(); ++it) {
            maxRows = std::max(maxRows, static_cast<int>(it.value().size()));
        }
        const double laneH = std::max(96.0, maxRows * stepY + 42.0);
        const double laneW = (maxDepth + 1) * stepX + 40.0;
        LayoutLane lane;
        lane.domain = dom.name;
        lane.rect = QRectF(16.0, laneY, laneW, laneH);
        lane.color = model_->resolvedDomainColor(dom.name, t);
        lane.label = dom.period_ns > 0.0
            ? QStringLiteral("%1  (T=%2, skew=%3)").arg(dom.name, fmtNs(dom.period_ns), fmtNs(dom.skew_ns))
            : QStringLiteral("%1  (skew=%2)").arg(dom.name, fmtNs(dom.skew_ns));
        lane.anchor = QPointF(lane.rect.right() - 12.0, lane.rect.center().y());
        laneAnchors.insert(dom.name, lane.anchor);
        layoutLanes_.append(lane);
        sceneBounds_ = sceneBounds_.isEmpty() ? lane.rect : sceneBounds_.united(lane.rect);

        for (int d = 0; d <= maxDepth; ++d) {
            QVector<ClockNode> col = byDepth.value(d);
            std::sort(col.begin(), col.end(), [](const ClockNode& a, const ClockNode& b) { return a.name < b.name; });
            const double colH = col.size() * stepY;
            const double startY = laneY + 30.0 + (laneH - 36.0 - colH) * 0.5 + (stepY - nodeH) * 0.5;
            for (int r = 0; r < col.size(); ++r) {
                const double x = 36.0 + d * stepX;
                const double y = startY + r * stepY;
                LayoutNode ln;
                ln.id = col[r].id;
                ln.domain = dom.name;
                ln.rect = orientation_ == Qt::Horizontal ? QRectF(x, y, nodeW, nodeH) : QRectF(y, x, nodeW, nodeH);
                layoutIndex_.insert(ln.id, static_cast<int>(layoutNodes_.size()));
                layoutNodes_.append(ln);
                sceneBounds_ = sceneBounds_.united(ln.rect);
            }
        }
        laneY += laneH + laneGap;
    }

    // Build cross-domain flylines.
    const QVector<ClockCrossing> cross = model_->crossings();
    int flyIdx = 0;
    for (const ClockCrossing& c : cross) {
        if (c.fromDomain == c.toDomain) continue;
        if (!laneAnchors.contains(c.fromDomain) || !laneAnchors.contains(c.toDomain)) continue;
        const QPointF p0 = laneAnchors.value(c.fromDomain);
        const QPointF p1 = laneAnchors.value(c.toDomain);
        const double arc = 55.0 + 28.0 * (flyIdx++ % 4);
        const double midX = std::max(p0.x(), p1.x()) + arc;
        FlylineInfo f;
        f.crossing = c;
        f.p0 = p0;
        f.p1 = p1;
        f.c1 = QPointF(midX, p0.y());
        f.c2 = QPointF(midX, p1.y());
        f.labelPos = cubicPoint(f.p0, f.c1, f.c2, f.p1, 0.5);
        f.label = c.hasSlack
            ? QStringLiteral("%1 (%2, %3)").arg(relationShort(c.relation), fmtNs(c.worstSlack_ns)).arg(c.pathCount)
            : QStringLiteral("%1 (%2)").arg(relationShort(c.relation)).arg(c.pathCount);
        flylines_.append(f);
        sceneBounds_ = sceneBounds_.united(QRectF(f.labelPos - QPointF(70, 14), QSizeF(140, 28)));
    }
}

QString ClockGraphCanvas::nodeAt(const QPointF& widgetPos) const {
    const QPointF sp = widgetToScene(widgetPos);
    for (int i = layoutNodes_.size() - 1; i >= 0; --i) {
        if (layoutNodes_[i].rect.contains(sp)) return layoutNodes_[i].id;
    }
    return {};
}

QRectF ClockGraphCanvas::nodeRectInWidget(const QString& nodeId) const {
    const int i = layoutIndex_.value(nodeId, -1);
    return i >= 0 ? sceneToWidget(layoutNodes_[i].rect) : QRectF();
}

QString ClockGraphCanvas::crossingAt(const QPointF& widgetPos, QString* fromDomain, QString* toDomain) const {
    if (!showFlylines_) return {};
    const QPointF sp = widgetToScene(widgetPos);
    for (const FlylineInfo& f : flylines_) {
        const QRectF hit(f.labelPos - QPointF(55, 12), QSizeF(110, 24));
        if (hit.contains(sp)) {
            if (fromDomain) *fromDomain = f.crossing.fromDomain;
            if (toDomain) *toDomain = f.crossing.toDomain;
            return f.label;
        }
    }
    return {};
}

QString ClockGraphCanvas::nodeTooltip(const ClockNode& node) const {
    if (node.kind == ClockNodeKind::MetaCell) {
        return QStringLiteral("%1\nDomain: %2\nCollapsed members: %3\nArrival: %4 .. %5 (avg %6)\nDouble-click to expand")
            .arg(node.name, node.domain).arg(node.collapsedCount)
            .arg(fmtNs(node.minArrival_ns), fmtNs(node.maxArrival_ns), fmtNs(node.avgArrival_ns));
    }
    return QStringLiteral("%1 (%2)\nDomain: %3\nArrival: %4 (delta %5)\nSlew: %6  Fanout: %7")
        .arg(node.name, node.cellType.isEmpty() ? clockNodeKindName(node.kind) : node.cellType, node.domain,
             fmtNs(node.arrival_ns), fmtNs(node.arrivalDelta_ns), fmtNs(node.slew_ns)).arg(node.fanout);
}

void ClockGraphCanvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const Theme& t = Theme::current();
    p.fillRect(rect(), t.canvas);

    if (!model_ || model_->isEmpty() || layoutNodes_.isEmpty()) {
        p.setPen(t.muted);
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("No clock graph loaded"));
        return;
    }

    p.save();
    p.translate(pan_);
    p.scale(zoom_, zoom_);

    // Domain lanes
    QFont laneFont = font();
    laneFont.setPointSizeF(std::max(8.5, laneFont.pointSizeF()));
    laneFont.setBold(true);
    p.setFont(laneFont);
    for (const LayoutLane& lane : layoutLanes_) {
        QColor fill = lane.color;
        fill.setAlpha(t.dark ? 22 : 16);
        QColor border = lane.color;
        border.setAlpha(110);
        p.setBrush(fill);
        p.setPen(QPen(border, 1.0, Qt::DashLine));
        p.drawRoundedRect(lane.rect, 8, 8);
        p.setPen(lane.color);
        p.drawText(lane.rect.adjusted(10, 4, -8, -4), Qt::AlignLeft | Qt::AlignTop, lane.label);
    }

    // Tree edges
    for (const LayoutNode& ln : layoutNodes_) {
        const ClockNode* n = model_->findNode(ln.id);
        if (!n || n->parentId.isEmpty() || !layoutIndex_.contains(n->parentId)) continue;
        const LayoutNode& pn = layoutNodes_[layoutIndex_.value(n->parentId)];
        const QPointF p0(pn.rect.right(), pn.rect.center().y());
        const QPointF p1(ln.rect.left(), ln.rect.center().y());
        const double dx = std::max(24.0, (p1.x() - p0.x()) * 0.5);
        QPainterPath path(p0);
        path.cubicTo(p0 + QPointF(dx, 0), p1 - QPointF(dx, 0), p1);
        const QColor ec = model_->resolvedDomainColor(n->domain, t);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ec, 1.6));
        p.drawPath(path);
    }

    // Nodes
    QFont nf = font();
    nf.setPointSizeF(8.5);
    p.setFont(nf);
    for (const LayoutNode& ln : layoutNodes_) {
        const ClockNode* n = model_->findNode(ln.id);
        if (!n) continue;
        const bool sel = (n->id == selectedNodeId_);
        const bool hov = (n->id == hoveredNodeId_);
        const QColor dc = model_->resolvedDomainColor(n->domain, t);
        const QRectF r = ln.rect;

        if (n->kind == ClockNodeKind::MetaCell) {
            p.setBrush(t.raised);
            p.setPen(QPen(dc, 1.2));
            p.drawRoundedRect(r.translated(4, 4), 6, 6);
            p.drawRoundedRect(r.translated(2, 2), 6, 6);
        }
        p.setBrush(sel ? t.via : (hov ? t.raised : t.panel));
        p.setPen(QPen(sel ? t.via : dc, sel ? 2.2 : 1.5));

        if (n->kind == ClockNodeKind::Root) {
            const QPointF c = r.center();
            QPolygonF poly;
            poly << QPointF(r.left() + 8, c.y()) << QPointF(c.x(), r.top())
                 << QPointF(r.right() - 8, c.y()) << QPointF(c.x(), r.bottom());
            p.drawPolygon(poly);
        } else if (n->kind == ClockNodeKind::Buffer || n->kind == ClockNodeKind::Inverter) {
            QPolygonF poly;
            poly << QPointF(r.left() + 2, r.top() + 3) << QPointF(r.right() - 10, r.center().y())
                 << QPointF(r.left() + 2, r.bottom() - 3);
            p.drawPolygon(poly);
            if (n->kind == ClockNodeKind::Inverter) {
                p.setBrush(t.canvas);
                p.drawEllipse(QPointF(r.right() - 6, r.center().y()), 4.0, 4.0);
            }
        } else if (n->kind == ClockNodeKind::Mux) {
            QPolygonF poly;
            poly << QPointF(r.left() + 2, r.top() + 2) << QPointF(r.right() - 2, r.top() + 9)
                 << QPointF(r.right() - 2, r.bottom() - 9) << QPointF(r.left() + 2, r.bottom() - 2);
            p.drawPolygon(poly);
        } else {
            p.drawRoundedRect(r, n->kind == ClockNodeKind::Sink ? 2 : 7, n->kind == ClockNodeKind::Sink ? 2 : 7);
        }

        const QColor fg = sel ? t.viaInk : t.canvasInk;
        p.setPen(fg);
        const QString title = QStringLiteral("[%1] %2").arg(kindBadge(n->kind), n->name);
        const QString sub = n->kind == ClockNodeKind::MetaCell
            ? QStringLiteral("×%1  %2").arg(n->collapsedCount).arg(fmtNs(n->avgArrival_ns))
            : fmtNs(n->arrival_ns);
        p.drawText(r.adjusted(6, 4, -6, -18), Qt::AlignCenter, p.fontMetrics().elidedText(title, Qt::ElideMiddle, static_cast<int>(r.width() - 12)));
        p.setPen(sel ? t.viaInk : t.muted);
        p.drawText(r.adjusted(6, 22, -6, -3), Qt::AlignCenter, sub);
    }

    // Cross-domain flylines
    if (showFlylines_) {
        for (const FlylineInfo& f : flylines_) {
            const QColor fc = relationColor(f.crossing.relation, f.crossing.isFailing(), t);
            QPainterPath path(f.p0);
            path.cubicTo(f.c1, f.c2, f.p1);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(fc, f.crossing.isFailing() ? 2.2 : 1.6, Qt::DashDotLine));
            p.drawPath(path);

            const QRectF pill(f.labelPos - QPointF(54, 10), QSizeF(108, 20));
            p.setBrush(t.panel);
            p.setPen(QPen(fc, 1.2));
            p.drawRoundedRect(pill, 4, 4);
            p.setPen(fc);
            p.drawText(pill, Qt::AlignCenter, f.label);
        }
    }

    p.restore();
}

void ClockGraphCanvas::resizeEvent(QResizeEvent*) {
    if (pendingFit_ && width() > 60 && height() > 60) {
        pendingFit_ = false;
        applyFit();
    }
}

void ClockGraphCanvas::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && (event->modifiers() & Qt::ShiftModifier))) {
        panning_ = true;
        lastPanPos_ = event->position();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        const QString nid = nodeAt(event->position());
        if (!nid.isEmpty()) {
            selectedNodeId_ = nid;
            update();
            emit nodeSelected(nid);
            event->accept();
            return;
        }
        QString fd, td;
        if (!crossingAt(event->position(), &fd, &td).isEmpty()) {
            emit crossingSelected(fd, td);
            event->accept();
            return;
        }
        panning_ = true;
        lastPanPos_ = event->position();
        setCursor(Qt::ClosedHandCursor);
    }
}

void ClockGraphCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (panning_) {
        const QPointF delta = event->position() - lastPanPos_;
        lastPanPos_ = event->position();
        pan_ += delta;
        pendingFit_ = false;
        update();
        return;
    }
    const QString nid = nodeAt(event->position());
    if (nid != hoveredNodeId_) {
        hoveredNodeId_ = nid;
        update();
    }
    if (model_ && !nid.isEmpty()) {
        if (const ClockNode* n = model_->findNode(nid)) {
            QToolTip::showText(event->globalPosition().toPoint(), nodeTooltip(*n), this);
        }
    } else {
        QToolTip::hideText();
    }
}

void ClockGraphCanvas::mouseReleaseEvent(QMouseEvent*) {
    if (panning_) {
        panning_ = false;
        unsetCursor();
    }
}

void ClockGraphCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
    if (!model_) return;
    const QString nid = nodeAt(event->position());
    if (!nid.isEmpty() && model_->isMetaCell(nid)) {
        model_->expandMetaCell(nid);
        refresh();
        emit metaCellToggled(nid);
    }
}

void ClockGraphCanvas::wheelEvent(QWheelEvent* event) {
    const double dy = event->angleDelta().y();
    if (dy != 0.0) {
        pendingFit_ = false;
        zoomBy(dy > 0 ? 1.15 : 1.0 / 1.15, event->position());
        event->accept();
    }
}

void ClockGraphCanvas::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_F) {
        fitToView();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

bool ClockGraphCanvas::exportSvg(QString* out, QString* error) const {
    if (!out) return false;
    if (!model_ || layoutNodes_.isEmpty()) {
        if (error) *error = QStringLiteral("No clock graph to export.");
        return false;
    }
    const Theme& t = Theme::current();
    const QRectF vb = sceneBounds_.adjusted(-24, -24, 24, 24);
    QString s;
    s += QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    s += QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"%1 %2 %3 %4\" width=\"%3\" height=\"%4\">\n")
             .arg(vb.x(), 0, 'f', 1).arg(vb.y(), 0, 'f', 1).arg(vb.width(), 0, 'f', 1).arg(vb.height(), 0, 'f', 1);
    s += QStringLiteral("<rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" fill=\"%5\"/>\n")
             .arg(vb.x(), 0, 'f', 1).arg(vb.y(), 0, 'f', 1).arg(vb.width(), 0, 'f', 1).arg(vb.height(), 0, 'f', 1)
             .arg(svgColor(t.canvas));
    for (const LayoutLane& lane : layoutLanes_) {
        const QString col = svgColor(lane.color);
        s += QStringLiteral("<rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" rx=\"8\" fill=\"none\" stroke=\"%5\" stroke-dasharray=\"6,4\"/>\n")
                 .arg(lane.rect.x(), 0, 'f', 1).arg(lane.rect.y(), 0, 'f', 1).arg(lane.rect.width(), 0, 'f', 1).arg(lane.rect.height(), 0, 'f', 1).arg(col);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" fill=\"%3\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\">%4</text>\n")
                 .arg(lane.rect.x() + 10, 0, 'f', 1).arg(lane.rect.y() + 16, 0, 'f', 1).arg(col, xmlEscape(lane.label));
    }
    for (const LayoutNode& ln : layoutNodes_) {
        const ClockNode* n = model_->findNode(ln.id);
        if (!n || n->parentId.isEmpty() || !layoutIndex_.contains(n->parentId)) continue;
        const LayoutNode& pn = layoutNodes_[layoutIndex_.value(n->parentId)];
        const QPointF p0(pn.rect.right(), pn.rect.center().y());
        const QPointF p1(ln.rect.left(), ln.rect.center().y());
        const double dx = std::max(24.0, (p1.x() - p0.x()) * 0.5);
        s += QStringLiteral("<path d=\"M %1 %2 C %3 %4 %5 %6 %7 %8\" fill=\"none\" stroke=\"%9\" stroke-width=\"1.5\"/>\n")
                 .arg(p0.x(), 0, 'f', 1).arg(p0.y(), 0, 'f', 1)
                 .arg(p0.x() + dx, 0, 'f', 1).arg(p0.y(), 0, 'f', 1)
                 .arg(p1.x() - dx, 0, 'f', 1).arg(p1.y(), 0, 'f', 1)
                 .arg(p1.x(), 0, 'f', 1).arg(p1.y(), 0, 'f', 1)
                 .arg(svgColor(model_->resolvedDomainColor(n->domain, t)));
    }
    if (showFlylines_) {
        for (const FlylineInfo& f : flylines_) {
            const QString fc = svgColor(relationColor(f.crossing.relation, f.crossing.isFailing(), t));
            s += QStringLiteral("<path d=\"M %1 %2 C %3 %4 %5 %6 %7 %8\" fill=\"none\" stroke=\"%9\" stroke-width=\"1.6\" stroke-dasharray=\"6,3,2,3\"/>\n")
                     .arg(f.p0.x(), 0, 'f', 1).arg(f.p0.y(), 0, 'f', 1)
                     .arg(f.c1.x(), 0, 'f', 1).arg(f.c1.y(), 0, 'f', 1)
                     .arg(f.c2.x(), 0, 'f', 1).arg(f.c2.y(), 0, 'f', 1)
                     .arg(f.p1.x(), 0, 'f', 1).arg(f.p1.y(), 0, 'f', 1).arg(fc);
            s += QStringLiteral("<text x=\"%1\" y=\"%2\" text-anchor=\"middle\" fill=\"%3\" font-family=\"monospace\" font-size=\"10\">%4</text>\n")
                     .arg(f.labelPos.x(), 0, 'f', 1).arg(f.labelPos.y() + 3, 0, 'f', 1).arg(fc, xmlEscape(f.label));
        }
    }
    for (const LayoutNode& ln : layoutNodes_) {
        const ClockNode* n = model_->findNode(ln.id);
        if (!n) continue;
        const QString dc = svgColor(model_->resolvedDomainColor(n->domain, t));
        s += QStringLiteral("<rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" rx=\"6\" fill=\"%5\" stroke=\"%6\" stroke-width=\"1.4\"/>\n")
                 .arg(ln.rect.x(), 0, 'f', 1).arg(ln.rect.y(), 0, 'f', 1).arg(ln.rect.width(), 0, 'f', 1).arg(ln.rect.height(), 0, 'f', 1)
                 .arg(svgColor(t.panel), dc);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" text-anchor=\"middle\" fill=\"%3\" font-family=\"sans-serif\" font-size=\"10\">%4</text>\n")
                 .arg(ln.rect.center().x(), 0, 'f', 1).arg(ln.rect.top() + 18, 0, 'f', 1)
                 .arg(svgColor(t.canvasInk), xmlEscape(QStringLiteral("[%1] %2").arg(kindBadge(n->kind), n->name)));
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" text-anchor=\"middle\" fill=\"%3\" font-family=\"monospace\" font-size=\"9\">%4</text>\n")
                 .arg(ln.rect.center().x(), 0, 'f', 1).arg(ln.rect.top() + 34, 0, 'f', 1)
                 .arg(svgColor(t.muted), xmlEscape(fmtNs(n->arrival_ns)));
    }
    s += QStringLiteral("</svg>\n");
    *out = std::move(s);
    return true;
}

bool ClockGraphCanvas::saveSvgFile(const QString& path, QString* error) const {
    QString svg;
    if (!exportSvg(&svg, error)) return false;
    return writeTextAtomic(path, svg.toUtf8(), error);
}

// ---- ClockLatencyPlot ----

ClockLatencyPlot::ClockLatencyPlot(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setAccessibleName(QStringLiteral("Clock latency plot"));
    connect(qobject_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { update(); });
}

void ClockLatencyPlot::setModel(ClockGraphModel* model) {
    model_ = model;
    update();
}

void ClockLatencyPlot::refresh() { update(); }

void ClockLatencyPlot::setDomainFilter(const QString& domain) {
    domainFilter_ = domain;
    update();
}

void ClockLatencyPlot::setSelectedNode(const QString& nodeId) {
    selectedNodeId_ = nodeId;
    update();
}

QVector<ClockNode> ClockLatencyPlot::visibleNodes() const {
    if (!model_) return {};
    return model_->nodesInDomain(domainFilter_);
}

QRectF ClockLatencyPlot::plotRect() const {
    return QRectF(56, 24, std::max(40, width() - 74), std::max(40, height() - 52));
}

void ClockLatencyPlot::computeRanges(int* maxDepth, double* minArr, double* maxArr) const {
    const QVector<ClockNode> vn = visibleNodes();
    int md = 1;
    double lo = 0.0, hi = 1.0;
    if (!vn.isEmpty()) {
        lo = vn.first().arrival_ns;
        hi = vn.first().arrival_ns;
        for (const ClockNode& n : vn) {
            md = std::max(md, n.depth);
            lo = std::min(lo, n.arrival_ns);
            hi = std::max(hi, n.arrival_ns);
        }
    }
    if (hi - lo < 1e-6) {
        lo -= 0.5;
        hi += 0.5;
    }
    *maxDepth = md;
    *minArr = lo;
    *maxArr = hi;
}

double ClockLatencyPlot::yForArrival(double arrival_ns, const QRectF& pr, double minArr, double maxArr) const {
    const double t = (arrival_ns - minArr) / std::max(1e-9, maxArr - minArr);
    return pr.bottom() - t * pr.height();
}

QPointF ClockLatencyPlot::pointFor(const ClockNode& node, const QRectF& pr, int maxDepth, double minArr, double maxArr) const {
    const double tx = static_cast<double>(node.depth) / std::max(1, maxDepth);
    return QPointF(pr.left() + tx * pr.width(), yForArrival(node.arrival_ns, pr, minArr, maxArr));
}

QString ClockLatencyPlot::nodeAt(const QPointF& widgetPos) const {
    const QVector<ClockNode> vn = visibleNodes();
    if (vn.isEmpty()) return {};
    int md = 1;
    double lo = 0.0, hi = 1.0;
    computeRanges(&md, &lo, &hi);
    const QRectF pr = plotRect();
    for (const ClockNode& n : vn) {
        if (QLineF(widgetPos, pointFor(n, pr, md, lo, hi)).length() <= 9.0) return n.id;
    }
    return {};
}

QPointF ClockLatencyPlot::nodePosInWidget(const QString& nodeId) const {
    if (!model_) return {};
    const ClockNode* n = model_->findNode(nodeId);
    if (!n) return {};
    int md = 1;
    double lo = 0.0, hi = 1.0;
    computeRanges(&md, &lo, &hi);
    return pointFor(*n, plotRect(), md, lo, hi);
}

void ClockLatencyPlot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const Theme& t = Theme::current();
    p.fillRect(rect(), t.canvas);

    const QVector<ClockNode> vn = visibleNodes();
    if (!model_ || vn.isEmpty()) {
        p.setPen(t.muted);
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("No latency data"));
        return;
    }
    const QRectF pr = plotRect();
    int md = 1;
    double lo = 0.0, hi = 1.0;
    computeRanges(&md, &lo, &hi);

    // Axes & grid
    p.setPen(t.canvasGrid);
    for (int i = 0; i <= 4; ++i) {
        const double y = pr.top() + (pr.height() * i) / 4.0;
        p.drawLine(QPointF(pr.left(), y), QPointF(pr.right(), y));
        const double val = hi - ((hi - lo) * i) / 4.0;
        p.setPen(t.muted);
        p.drawText(QRectF(4, y - 8, 48, 16), Qt::AlignRight | Qt::AlignVCenter, QString::number(val, 'f', 2));
        p.setPen(t.canvasGrid);
    }
    p.setPen(t.line);
    p.drawRect(pr);
    p.setPen(t.muted);
    p.drawText(QRectF(pr.left(), pr.bottom() + 6, pr.width(), 18), Qt::AlignCenter, QStringLiteral("Tree depth"));
    p.drawText(QRectF(4, 2, width() - 8, 18), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Arrival vs. depth (ns)"));

    // Min/max skew band per domain
    for (const ClockDomainInfo& d : model_->domains()) {
        if (!domainFilter_.isEmpty() && d.name != domainFilter_) continue;
        if (d.sinkCount <= 0) continue;
        const double yMin = yForArrival(d.minLatency_ns, pr, lo, hi);
        const double yMax = yForArrival(d.maxLatency_ns, pr, lo, hi);
        QColor bc = model_->resolvedDomainColor(d.name, t);
        bc.setAlpha(t.dark ? 36 : 28);
        p.fillRect(QRectF(pr.left(), std::min(yMin, yMax), pr.width(), std::max(2.0, std::fabs(yMax - yMin))), bc);
    }

    // Stems
    for (const ClockNode& n : vn) {
        if (n.parentId.isEmpty()) continue;
        const ClockNode* par = model_->findNode(n.parentId);
        if (!par) continue;
        if (!domainFilter_.isEmpty() && par->domain != domainFilter_) continue;
        const QColor dc = model_->resolvedDomainColor(n.domain, t);
        p.setPen(QPen(dc, 1.3));
        p.drawLine(pointFor(*par, pr, md, lo, hi), pointFor(n, pr, md, lo, hi));
    }
    // Points
    for (const ClockNode& n : vn) {
        const QPointF pt = pointFor(n, pr, md, lo, hi);
        const bool sel = (n.id == selectedNodeId_);
        const QColor dc = model_->resolvedDomainColor(n.domain, t);
        p.setBrush(sel ? t.via : dc);
        p.setPen(QPen(sel ? t.viaInk : t.canvas, sel ? 1.8 : 1.0));
        p.drawEllipse(pt, sel ? 6.0 : (n.kind == ClockNodeKind::MetaCell ? 5.5 : 4.2),
                      sel ? 6.0 : (n.kind == ClockNodeKind::MetaCell ? 5.5 : 4.2));
    }
}

void ClockLatencyPlot::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const QString nid = nodeAt(event->position());
        if (!nid.isEmpty()) {
            selectedNodeId_ = nid;
            update();
            emit nodeSelected(nid);
        }
    }
}

void ClockLatencyPlot::mouseMoveEvent(QMouseEvent* event) {
    const QString nid = nodeAt(event->position());
    if (nid != hoveredNodeId_) hoveredNodeId_ = nid;
    if (model_ && !nid.isEmpty()) {
        if (const ClockNode* n = model_->findNode(nid)) {
            QToolTip::showText(event->globalPosition().toPoint(),
                               QStringLiteral("%1 (%2): %3").arg(n->name, n->domain, fmtNs(n->arrival_ns)), this);
        }
    }
}

// ---- ClockDomainMatrixWidget ----

ClockDomainMatrixWidget::ClockDomainMatrixWidget(QWidget* parent) : QWidget(parent) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    title_ = new QLabel(QStringLiteral("Domain Relationship Matrix"), this);
    table_ = new QTableWidget(this);
    table_->setAccessibleName(QStringLiteral("Clock domain matrix"));
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->setWordWrap(true);
    lay->addWidget(title_);
    lay->addWidget(table_, 1);
    connect(table_, &QTableWidget::cellClicked, this, [this](int r, int c) {
        if (updating_ || !model_) return;
        const auto& doms = model_->matrix().domains;
        if (r >= 0 && c >= 0 && r < doms.size() && c < doms.size()) emit crossingSelected(doms[r], doms[c]);
    });
    connect(qobject_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { applyTheme(); });
    applyTheme();
}

void ClockDomainMatrixWidget::setModel(ClockGraphModel* model) {
    model_ = model;
    refresh();
}

int ClockDomainMatrixWidget::domainCount() const {
    return model_ ? model_->matrix().size() : 0;
}

void ClockDomainMatrixWidget::applyTheme() {
    refresh();
}

void ClockDomainMatrixWidget::refresh() {
    updating_ = true;
    table_->clear();
    if (!model_ || model_->matrix().size() == 0) {
        table_->setRowCount(0);
        table_->setColumnCount(0);
        updating_ = false;
        return;
    }
    const Theme& t = Theme::current();
    const ClockDomainMatrix& m = model_->matrix();
    const int n = m.size();
    table_->setRowCount(n);
    table_->setColumnCount(n);
    table_->setHorizontalHeaderLabels(m.domains);
    table_->setVerticalHeaderLabels(m.domains);
    for (int r = 0; r < n; ++r) {
        for (int c = 0; c < n; ++c) {
            const ClockCrossing& cr = m.cells[r][c];
            QString txt;
            if (r == c) {
                const ClockDomainInfo* d = model_->findDomain(m.domains[r]);
                txt = d ? QStringLiteral("skew %1").arg(fmtNs(d->skew_ns)) : QStringLiteral("same");
            } else if (!cr.hasData() && !cr.hasSlack) {
                txt = QStringLiteral("—");
            } else {
                txt = cr.hasSlack
                    ? QStringLiteral("%1\n%2 (%3)").arg(relationShort(cr.relation), fmtNs(cr.worstSlack_ns)).arg(cr.pathCount)
                    : QStringLiteral("%1 (%2)").arg(relationShort(cr.relation)).arg(cr.pathCount);
            }
            auto* item = new QTableWidgetItem(txt);
            item->setTextAlignment(Qt::AlignCenter);
            if (r != c && cr.isFailing()) {
                QColor bg = t.fail;
                bg.setAlpha(t.dark ? 90 : 50);
                item->setBackground(bg);
                item->setForeground(t.fail);
            } else if (r != c && cr.hasData()) {
                item->setForeground(relationColor(cr.relation, false, t));
            } else {
                item->setForeground(t.muted);
            }
            table_->setItem(r, c, item);
        }
    }
    updating_ = false;
    table_->resizeRowsToContents();
}

void ClockDomainMatrixWidget::selectCrossing(const QString& fromDomain, const QString& toDomain) {
    if (!model_) return;
    const int r = model_->matrix().indexOf(fromDomain);
    const int c = model_->matrix().indexOf(toDomain);
    if (r >= 0 && c >= 0) table_->setCurrentCell(r, c);
}

// ---- ClockGraphPanel ----

ClockGraphPanel::ClockGraphPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Clock graph panel"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(4);

    toolbar_ = new QWidget(this);
    auto* tb = new QHBoxLayout(toolbar_);
    tb->setContentsMargins(6, 4, 6, 4);
    domainCombo_ = new QComboBox(toolbar_);
    domainCombo_->setAccessibleName(QStringLiteral("Domain filter"));
    collapseMetaBtn_ = new QPushButton(QStringLiteral("Collapse MetaCells"), toolbar_);
    collapseSideBtn_ = new QPushButton(QStringLiteral("Collapse Side Branches"), toolbar_);
    expandAllBtn_ = new QPushButton(QStringLiteral("Expand All"), toolbar_);
    flylinesCheck_ = new QCheckBox(QStringLiteral("Show Flylines"), toolbar_);
    flylinesCheck_->setChecked(true);
    fitBtn_ = new QPushButton(QStringLiteral("Fit"), toolbar_);
    exportSvgBtn_ = new QPushButton(QStringLiteral("Export SVG"), toolbar_);
    exportJsonBtn_ = new QPushButton(QStringLiteral("Export JSON"), toolbar_);
    tb->addWidget(new QLabel(QStringLiteral("Domain:"), toolbar_));
    tb->addWidget(domainCombo_);
    tb->addWidget(collapseMetaBtn_);
    tb->addWidget(collapseSideBtn_);
    tb->addWidget(expandAllBtn_);
    tb->addWidget(flylinesCheck_);
    tb->addStretch(1);
    tb->addWidget(fitBtn_);
    tb->addWidget(exportSvgBtn_);
    tb->addWidget(exportJsonBtn_);
    root->addWidget(toolbar_);

    mainSplitter_ = new QSplitter(Qt::Vertical, this);
    canvas_ = new ClockGraphCanvas(mainSplitter_);
    bottomSplitter_ = new QSplitter(Qt::Horizontal, mainSplitter_);
    latencyPlot_ = new ClockLatencyPlot(bottomSplitter_);
    matrixWidget_ = new ClockDomainMatrixWidget(bottomSplitter_);
    mainSplitter_->setStretchFactor(0, 3);
    mainSplitter_->setStretchFactor(1, 2);
    root->addWidget(mainSplitter_, 1);

    statusLabel_ = new QLabel(QStringLiteral("Ready"), this);
    statusLabel_->setContentsMargins(8, 2, 8, 4);
    root->addWidget(statusLabel_);

    canvas_->setModel(&model_);
    latencyPlot_->setModel(&model_);
    matrixWidget_->setModel(&model_);

    connect(domainCombo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (quiet_) return;
        const QString dom = idx <= 0 ? QString() : domainCombo_->currentText();
        setDomainFilter(dom);
    });
    connect(collapseMetaBtn_, &QPushButton::clicked, this, [this] { collapseMetaCells(2); });
    connect(collapseSideBtn_, &QPushButton::clicked, this, [this] { collapseSideBranches(); });
    connect(expandAllBtn_, &QPushButton::clicked, this, [this] { expandAll(); });
    connect(flylinesCheck_, &QCheckBox::toggled, this, [this](bool on) { canvas_->setShowFlylines(on); });
    connect(fitBtn_, &QPushButton::clicked, this, [this] { fitToView(); });
    connect(exportSvgBtn_, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Export Clock Graph SVG"), {}, QStringLiteral("SVG (*.svg)"));
        if (path.isEmpty()) return;
        QString err;
        statusLabel_->setText(saveSvgFile(path, &err) ? QStringLiteral("Saved %1").arg(path) : err);
    });
    connect(exportJsonBtn_, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Export Clock Graph JSON"), {}, QStringLiteral("JSON (*.json)"));
        if (path.isEmpty()) return;
        QString err;
        statusLabel_->setText(saveJsonFile(path, &err) ? QStringLiteral("Saved %1").arg(path) : err);
    });
    connect(canvas_, &ClockGraphCanvas::nodeSelected, this, [this](const QString& id) { selectNode(id); });
    connect(canvas_, &ClockGraphCanvas::metaCellToggled, this, [this](const QString&) {
        latencyPlot_->refresh();
        updateStatusDefault();
    });
    connect(latencyPlot_, &ClockLatencyPlot::nodeSelected, this, [this](const QString& id) { selectNode(id); });
    connect(canvas_, &ClockGraphCanvas::crossingSelected, this, [this](const QString& f, const QString& t) {
        matrixWidget_->selectCrossing(f, t);
        updateStatusForCrossing(f, t);
        emitCrossingToBus(f, t);
        emit crossingSelected(f, t);
    });
    connect(matrixWidget_, &ClockDomainMatrixWidget::crossingSelected, this, [this](const QString& f, const QString& t) {
        updateStatusForCrossing(f, t);
        emitCrossingToBus(f, t);
        emit crossingSelected(f, t);
    });
    connect(qobject_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { applyTheme(); });
    applyTheme();
}

void ClockGraphPanel::setSelectionBus(SelectionBus* bus, const QString& viewKey) {
    selectionBus_ = bus;
    if (!viewKey.isEmpty()) viewKey_ = viewKey;
}

bool ClockGraphPanel::loadJson(const QJsonObject& json, QString* error) {
    if (!model_.fromJson(json, error)) return false;
    rebuildDomainCombo();
    refreshAll(true);
    return true;
}

bool ClockGraphPanel::loadFlowClockTreeJson(const QJsonObject& json, QString* error) {
    if (!model_.fromFlowClockTreeJson(json, error)) return false;
    rebuildDomainCombo();
    refreshAll(true);
    return true;
}

void ClockGraphPanel::setDomainFilter(const QString& domain) {
    quiet_ = true;
    const int idx = domain.isEmpty() ? 0 : std::max(0, domainCombo_->findText(domain));
    domainCombo_->setCurrentIndex(idx);
    quiet_ = false;
    canvas_->setDomainFilter(domain);
    latencyPlot_->setDomainFilter(domain);
    updateStatusDefault();
}

void ClockGraphPanel::setShowFlylines(bool show) {
    flylinesCheck_->setChecked(show);
    canvas_->setShowFlylines(show);
}

void ClockGraphPanel::collapseMetaCells(int minGroupSize) {
    model_.collapseMetaCells(minGroupSize);
    refreshAll(true);
}

bool ClockGraphPanel::collapseSideBranches(const QString& focusNodeId, QString* error) {
    const QString target = focusNodeId.isEmpty() ? canvas_->selectedNode() : focusNodeId;
    if (!model_.collapseSideBranches(target, error)) return false;
    refreshAll(true);
    return true;
}

void ClockGraphPanel::expandAll() {
    model_.expandAll();
    refreshAll(true);
}

void ClockGraphPanel::selectNode(const QString& nodeId) {
    canvas_->setSelectedNode(nodeId);
    latencyPlot_->setSelectedNode(nodeId);
    updateStatusForNode(nodeId);
    if (const ClockNode* n = model_.findNode(nodeId)) emitSelectionToBus(*n);
    emit nodeSelected(nodeId);
}

void ClockGraphPanel::fitToView() { canvas_->fitToView(); }

bool ClockGraphPanel::exportSvg(QString* out, QString* error) const { return canvas_->exportSvg(out, error); }

bool ClockGraphPanel::saveSvgFile(const QString& path, QString* error) const { return canvas_->saveSvgFile(path, error); }

bool ClockGraphPanel::exportJson(QJsonObject* out, QString* error) const {
    if (!out) return false;
    if (model_.isEmpty()) {
        if (error) *error = QStringLiteral("No clock graph loaded.");
        return false;
    }
    *out = model_.toJson();
    return true;
}

bool ClockGraphPanel::saveJsonFile(const QString& path, QString* error) const {
    QJsonObject obj;
    if (!exportJson(&obj, error)) return false;
    return writeTextAtomic(path, QJsonDocument(obj).toJson(QJsonDocument::Indented), error);
}

QString ClockGraphPanel::statusText() const { return statusLabel_->text(); }

void ClockGraphPanel::rebuildDomainCombo() {
    quiet_ = true;
    domainCombo_->clear();
    domainCombo_->addItem(QStringLiteral("All Domains"));
    for (const ClockDomainInfo& d : model_.domains()) domainCombo_->addItem(d.name);
    quiet_ = false;
}

void ClockGraphPanel::refreshAll(bool fit) {
    canvas_->refresh();
    if (fit) canvas_->fitToView();
    latencyPlot_->refresh();
    matrixWidget_->refresh();
    updateStatusDefault();
}

void ClockGraphPanel::updateStatusDefault() {
    statusLabel_->setText(QStringLiteral("%1 domain(s) | %2 visible / %3 total nodes | %4 sinks | %5 MetaCell(s)")
                              .arg(model_.domains().size()).arg(model_.visibleNodeCount())
                              .arg(model_.originalNodeCount()).arg(model_.sinkCount()).arg(model_.metaCellCount()));
}

void ClockGraphPanel::updateStatusForNode(const QString& nodeId) {
    const ClockNode* n = model_.findNode(nodeId);
    if (!n) return updateStatusDefault();
    const ClockDomainInfo* d = model_.findDomain(n->domain);
    statusLabel_->setText(QStringLiteral("%1 [%2] domain=%3 arrival=%4 slew=%5 domain_skew=%6")
                              .arg(n->name, kindBadge(n->kind), n->domain, fmtNs(n->arrival_ns),
                                   fmtNs(n->slew_ns), d ? fmtNs(d->skew_ns) : QStringLiteral("—")));
}

void ClockGraphPanel::updateStatusForCrossing(const QString& fromDomain, const QString& toDomain) {
    const ClockCrossing* c = model_.matrix().crossing(fromDomain, toDomain);
    if (!c) return updateStatusDefault();
    const ClockDomainRatio r = model_.computeDomainRatio(fromDomain, toDomain);
    statusLabel_->setText(QStringLiteral("Crossing %1 -> %2: %3 paths=%4 slack=%5 (%6)")
                              .arg(fromDomain, toDomain, clockRelationName(c->relation)).arg(c->pathCount)
                              .arg(c->hasSlack ? fmtNs(c->worstSlack_ns) : QStringLiteral("—"), r.reason));
}

void ClockGraphPanel::emitSelectionToBus(const ClockNode& node) {
    if (!selectionBus_) return;
    WorkItem item;
    item.viewKey = viewKey_;
    item.kind = QStringLiteral("clock_node");
    item.id = node.id;
    item.label = node.name;
    item.meta = QJsonObject{{QStringLiteral("domain"), node.domain}, {QStringLiteral("arrival_ns"), node.arrival_ns}};
    selectionBus_->add(item);
    selectionBus_->requestFocus(item);
}

void ClockGraphPanel::emitCrossingToBus(const QString& fromDomain, const QString& toDomain) {
    if (!selectionBus_) return;
    WorkItem item;
    item.viewKey = viewKey_;
    item.kind = QStringLiteral("clock_crossing");
    item.id = QStringLiteral("%1->%2").arg(fromDomain, toDomain);
    item.label = item.id;
    selectionBus_->add(item);
    selectionBus_->requestFocus(item);
}

void ClockGraphPanel::applyTheme() {
    canvas_->update();
    latencyPlot_->update();
    matrixWidget_->refresh();
}

}  // namespace app

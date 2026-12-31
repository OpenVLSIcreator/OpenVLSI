// expat.h: a document read whole, then its elements and text in order.
// ponytail: UTF-8 only, no attributes (KLayout uses none), and an entity a DOCTYPE defines is an error; expat itself, if a file ever needs more
#include "expat.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

struct XmlReader {
    void* user = nullptr;
    XML_StartElementHandler start = nullptr;
    XML_EndElementHandler end = nullptr;
    XML_CharacterDataHandler text = nullptr;
    std::string doc;
    size_t at = 0;
    const char* wrong = nullptr;

    bool fail(const char* why) { wrong = why; return false; }
    bool skipPast(const char* what) {
        const size_t e = doc.find(what, at);
        if (e == std::string::npos) return false;
        at = e + std::strlen(what);
        return true;
    }
    bool entity(std::string& out) {  // at its &
        const size_t e = doc.find(';', at);
        if (e == std::string::npos || e - at > 12) return fail("an & that starts no entity");
        const std::string n = doc.substr(at + 1, e - at - 1);
        if (n == "lt") out += '<';
        else if (n == "gt") out += '>';
        else if (n == "amp") out += '&';
        else if (n == "quot") out += '"';
        else if (n == "apos") out += '\'';
        else if (n.size() > 1 && n[0] == '#') {
            const bool hex = n[1] == 'x';
            char* stop = nullptr;
            const unsigned long c = std::strtoul(n.c_str() + (hex ? 2 : 1), &stop, hex ? 16 : 10);
            if (*stop || !c || c > 0x10FFFF) return fail("a character number that is none");
            if (c < 0x80) out += (char)c;
            else if (c < 0x800) out += {(char)(0xC0 | c >> 6), (char)(0x80 | (c & 63))};
            else if (c < 0x10000) out += {(char)(0xE0 | c >> 12), (char)(0x80 | (c >> 6 & 63)), (char)(0x80 | (c & 63))};
            else out += {(char)(0xF0 | c >> 18), (char)(0x80 | (c >> 12 & 63)), (char)(0x80 | (c >> 6 & 63)), (char)(0x80 | (c & 63))};
        } else return fail("an unknown entity");
        at = e + 1;
        return true;
    }
    bool parse() {
        std::vector<std::string> open;
        bool root = false;
        if (doc.compare(0, 3, "\xEF\xBB\xBF") == 0) at = 3;
        while (at < doc.size()) {
            if (doc[at] != '<') {
                std::string t;
                while (at < doc.size() && doc[at] != '<') {
                    if (doc[at] == '&') { if (!entity(t)) return false; }
                    else if (doc[at] == '\r') { t += '\n'; at += at + 1 < doc.size() && doc[at + 1] == '\n' ? 2 : 1; }
                    else t += doc[at++];
                }
                if (open.empty()) { if (t.find_first_not_of(" \t\n") != std::string::npos) return fail("text outside the document's element"); }
                else if (text) text(user, t.data(), (int)t.size());
                continue;
            }
            if (!doc.compare(at, 4, "<!--")) { if (!skipPast("-->")) return fail("a comment with no end"); continue; }
            if (!doc.compare(at, 2, "<?")) { if (!skipPast("?>")) return fail("an instruction with no end"); continue; }
            if (!doc.compare(at, 9, "<![CDATA[")) {
                const size_t from = at + 9;
                if (open.empty() || !skipPast("]]>")) return fail("a CDATA section out of place or with no end");
                if (text) text(user, doc.data() + from, (int)(at - 3 - from));
                continue;
            }
            if (!doc.compare(at, 2, "<!")) {
                int depth = 0;
                for (; at < doc.size(); ++at) { depth += (doc[at] == '[') - (doc[at] == ']'); if (doc[at] == '>' && !depth) break; }
                if (at++ >= doc.size()) return fail("a declaration with no end");
                continue;
            }
            const bool closes = at + 1 < doc.size() && doc[at + 1] == '/';
            const size_t from = at + 1 + closes, stop = doc.find_first_of(" \t\r\n/>", from);
            if (stop == std::string::npos || stop == from) return fail("a tag with no name");
            const std::string name = doc.substr(from, stop - from);
            size_t e = stop;
            for (char quote = 0; e < doc.size() && (quote || doc[e] != '>'); ++e)
                if (quote ? doc[e] == quote : doc[e] == '"' || doc[e] == '\'') quote = quote ? 0 : doc[e];
            if (e >= doc.size()) return fail("a tag with no end");
            if (closes) {
                if (open.empty() || open.back() != name) return fail("a closing tag that closes no open one");
            } else {
                if (open.empty() && root) return fail("a second element beside the document's");
                static const XML_Char* none[] = {nullptr};
                root = true;
                open.push_back(name);
                if (start) start(user, name.c_str(), none);
            }
            at = e + 1;
            if (closes || doc[e - 1] == '/') { if (end) end(user, name.c_str()); open.pop_back(); }
        }
        return (root && open.empty()) || fail("the document ends before its element does");
    }
};

XML_Parser XML_ParserCreate(const XML_Char*) { return new XmlReader; }
void XML_ParserFree(XML_Parser p) { delete p; }
void XML_ParserReset(XML_Parser p, const XML_Char*) { *p = XmlReader(); }
void XML_SetUserData(XML_Parser p, void* u) { p->user = u; }
void XML_SetElementHandler(XML_Parser p, XML_StartElementHandler s, XML_EndElementHandler e) { p->start = s, p->end = e; }
void XML_SetCharacterDataHandler(XML_Parser p, XML_CharacterDataHandler t) { p->text = t; }
XML_Status XML_Parse(XML_Parser p, const char* s, int n, int final) {
    p->doc.append(s, n);
    return !final || p->parse() ? XML_STATUS_OK : XML_STATUS_ERROR;
}
static thread_local const char* last = "";  // the one KLayout asks for next
XML_Error XML_GetErrorCode(XML_Parser p) { last = p->wrong ? p->wrong : ""; return p->wrong ? XML_ERROR_SYNTAX : XML_ERROR_NONE; }
const char* XML_ErrorString(XML_Error e) { return e == XML_ERROR_NONE ? "" : last; }
int XML_GetCurrentLineNumber(XML_Parser p) { return 1 + (int)std::count(p->doc.begin(), p->doc.begin() + (long)std::min(p->at, p->doc.size()), '\n'); }
int XML_GetCurrentColumnNumber(XML_Parser p) { const size_t n = p->at ? p->doc.rfind('\n', p->at - 1) : std::string::npos; return (int)(p->at - (n == std::string::npos ? 0 : n + 1)); }

#ifdef XML_CHECK  // c++ -std=c++17 -DXML_CHECK xml.cpp && ./a.out
#include <cassert>
#include <cstdio>
int main() {
    static std::string got;
    const auto read = [](const char* s) {
        got.clear();
        XML_Parser p = XML_ParserCreate("UTF-8");
        XML_SetElementHandler(p, [](void*, const char* n, const char**) { got += std::string("<") + n + ">"; }, [](void*, const char* n) { got += std::string("</") + n + ">"; });
        XML_SetCharacterDataHandler(p, [](void*, const char* t, int n) { got.append(t, n); });
        const bool ok = XML_Parse(p, s, (int)std::strlen(s) / 2, 0) && XML_Parse(p, s + std::strlen(s) / 2, (int)(std::strlen(s) - std::strlen(s) / 2), 1);
        XML_ParserFree(p);
        return ok;
    };
    assert(read("<?xml version=\"1.0\"?>\n<!DOCTYPE a [<!ELEMENT a ANY>]>\n<a x='>'>1 &lt; 2 &amp;&amp; &#x20AC;<!-- <b> --><b/><c>\r\n</c><![CDATA[<&>]]></a>\n"));
    assert(got == "<a>1 < 2 && \xE2\x82\xAC<b></b><c>\n</c><&></a>");
    for (const char* bad : {"", "<a>", "<a></b>", "<a/><b/>", "<a>&nope;</a>", "x<a/>", "<a>&", "<a", "<a><!-- </a>"}) assert(!read(bad));
    std::puts("PASSED");
}
#endif

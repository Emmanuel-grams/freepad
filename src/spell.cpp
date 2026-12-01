#include "spell.h"

#include <QHash>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <objbase.h>
#include <spellcheck.h>

namespace {
const GUID CLSID_Factory = {0x7AB36653, 0x1796, 0x484B, {0xBD, 0xFA, 0xE7, 0x4F, 0x1D, 0xB7, 0xC1, 0xDC}};
const GUID IID_Factory = {0x8E018A9D, 0x2415, 0x4677, {0xBF, 0x08, 0x79, 0x4E, 0xA6, 0x1F, 0x94, 0xBB}};

struct State {
    ISpellCheckerFactory* factory = nullptr;
    QHash<QString, ISpellChecker*> checkers;
    QStringList wanted;  // as set; empty: Windows' languages
    QHash<QString, QVector<spell::Miss>> cache;
    QSet<QString> ignored;
    bool tried = false, on = true;
    int version = 1;
};
State& st() {
    static State s;
    return s;
}

ISpellCheckerFactory* factory() {
    State& s = st();
    if (!s.tried) {
        s.tried = true;
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        CoCreateInstance(CLSID_Factory, nullptr, CLSCTX_INPROC_SERVER, IID_Factory, reinterpret_cast<void**>(&s.factory));
    }
    return s.factory;
}

LPCWSTR W(const QString& s) { return reinterpret_cast<LPCWSTR>(s.utf16()); }

QStringList strings(IEnumString* e) {
    QStringList out;
    if (!e) return out;
    LPOLESTR p = nullptr;
    while (e->Next(1, &p, nullptr) == S_OK) {
        out << QString::fromWCharArray(p);
        CoTaskMemFree(p);
    }
    e->Release();
    return out;
}

ISpellChecker* checker(const QString& tag) {
    State& s = st();
    auto it = s.checkers.find(tag);
    if (it != s.checkers.end()) return *it;
    ISpellChecker* c = nullptr;
    BOOL ok = FALSE;
    if (factory() && SUCCEEDED(factory()->IsSupported(W(tag), &ok)) && ok) factory()->CreateSpellChecker(W(tag), &c);
    s.checkers.insert(tag, c);
    return c;
}

QVector<ISpellChecker*> active() {
    QVector<ISpellChecker*> v;
    for (const QString& t : spell::languages())
        if (auto* c = checker(t)) v << c;
    return v;
}

// not words one could spell: addresses, file names, code, abbreviations
QVector<QPair<int, int>> skipped(const QString& s) {
    static const QRegularExpression re(R"((?:https?://|www\.)\S+|\S+@\S+\.\S+|[A-Za-z]:\\\S+|[#@]\w+|\b\w*[_\d]\w*\b|`[^`]*`|\b\w+\.\w{1,5}\b|\b[A-Z]{2,}s?\b|\b[a-z]+[A-Z]\w*\b)");
    QVector<QPair<int, int>> v;
    auto it = re.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        v.append({int(m.capturedStart()), int(m.capturedEnd())});
    }
    return v;
}

QVector<spell::Miss> errors(ISpellChecker* c, const QString& text) {
    QVector<spell::Miss> out;
    IEnumSpellingError* e = nullptr;
    if (FAILED(c->Check(W(text), &e)) || !e) return out;
    ISpellingError* err = nullptr;
    while (e->Next(&err) == S_OK && err) {
        ULONG a = 0, n = 0;
        CORRECTIVE_ACTION action = CORRECTIVE_ACTION_NONE;
        err->get_StartIndex(&a);
        err->get_Length(&n);
        err->get_CorrectiveAction(&action);
        spell::Miss m;
        m.start = int(a);
        m.length = int(n);
        if (action == CORRECTIVE_ACTION_REPLACE) {
            LPWSTR r = nullptr;
            if (SUCCEEDED(err->get_Replacement(&r)) && r) {
                m.replacement = QString::fromWCharArray(r);
                CoTaskMemFree(r);
            }
        }
        // a word written twice is reported as something to delete; that isn't spelling
        if (action != CORRECTIVE_ACTION_DELETE && n) out << m;
        err->Release();
        err = nullptr;
    }
    e->Release();
    return out;
}
}  // namespace

namespace spell {
bool available() { return factory() != nullptr && !active().isEmpty(); }

QStringList installed() {
    IEnumString* e = nullptr;
    if (!factory() || FAILED(factory()->get_SupportedLanguages(&e))) return {};
    QStringList l = strings(e);
    l.sort();
    return l;
}

QStringList languages() {
    State& s = st();
    if (!s.wanted.isEmpty()) return s.wanted;
    static QStringList own;
    if (own.isEmpty()) {
        const QStringList have = installed();
        for (const QString& t : QLocale::system().uiLanguages(QLocale::TagSeparator::Dash)) {
            for (const QString& h : have)
                if (h.compare(t, Qt::CaseInsensitive) == 0 && !own.contains(h)) own << h;
            if (!own.isEmpty()) break;
        }
        // "en" when only "en-GB" was asked for, and the like
        if (own.isEmpty())
            for (const QString& h : have)
                if (h.startsWith(QLocale::system().name().left(2))) {
                    own << h;
                    break;
                }
        if (own.isEmpty() && have.contains("en-US")) own << "en-US";
    }
    return own;
}

void setLanguages(const QStringList& tags) {
    State& s = st();
    if (s.wanted == tags) return;
    s.wanted = tags;
    s.cache.clear();
    ++s.version;
}

bool enabled() { return st().on; }

void setEnabled(bool on) {
    if (st().on == on) return;
    st().on = on;
    ++st().version;
}

int version() { return st().version; }

QVector<Miss> check(const QString& text) {
    State& s = st();
    if (!s.on || text.size() < 2 || text.size() > 20000) return {};
    const auto it = s.cache.constFind(text);
    if (it != s.cache.constEnd()) return *it;
    QVector<Miss> out;
    bool first = true;
    for (auto* c : active()) {
        const QVector<Miss> e = errors(c, text);
        if (first) out = e;
        else {  // wrong only if wrong in all of them
            QVector<Miss> both;
            for (auto& a : std::as_const(out))
                for (auto& b : e)
                    if (a.start == b.start) both << a;
            out = both;
        }
        first = false;
        if (out.isEmpty()) break;
    }
    if (!out.isEmpty()) {
        const auto skip = skipped(text);
        out.removeIf([&](const Miss& m) {
            for (auto& [a, b] : skip)
                if (m.start >= a && m.start < b) return true;
            return s.ignored.contains(text.mid(m.start, m.length).toLower());
        });
    }
    if (s.cache.size() > 4000) s.cache.clear();
    s.cache.insert(text, out);
    return out;
}

QStringList suggest(const QString& word) {
    QStringList out;
    for (auto* c : active()) {
        IEnumString* e = nullptr;
        if (SUCCEEDED(c->Suggest(W(word), &e)))
            for (const QString& s : strings(e))
                if (!out.contains(s) && s != word) out << s;
    }
    return out.mid(0, 7);
}

QString corrected(const QString& word) {
    const auto list = active();
    if (list.size() != 1) return {};  // with two languages, one's typo is the other's word
    for (auto& m : errors(list.first(), word))
        if (m.start == 0 && m.length == word.size()) return m.replacement;
    return {};
}

void add(const QString& word) {
    for (auto* c : active()) c->Add(W(word));
    st().cache.clear();
    ++st().version;
}

void ignore(const QString& word) {
    st().ignored.insert(word.toLower());
    st().cache.clear();
    ++st().version;
}
}  // namespace spell

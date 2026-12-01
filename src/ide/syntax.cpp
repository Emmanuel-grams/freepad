#include "syntax.h"

#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/Theme>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>

#include "../theme.h"

using KSyntaxHighlighting::Definition;
using KSyntaxHighlighting::Repository;

namespace syntax {
namespace {
bool pickable(const Definition& d) {
    static const QSet<QString> parts = {"None", "Alerts", "Alerts_indent", "Modelines", "Comments", "SPDX-Comments",
                                        "GCCExtensions", "Doxygen", "DoxygenLua", "Javadoc", "Java Module", "Pango", "TODO", "ISO C++"};
    const QString n = d.name();
    if (!d.isValid() || d.isHidden() || parts.contains(n)) return false;
    if (n.startsWith("Jinja/") || n.endsWith("/Twig") || n.endsWith("Selector")) return false;
    if (n.endsWith("/PHP") && n != "PHP/PHP") return false;
    return true;
}

Kind kindOf(const QString& n) {
    static const QSet<QString> prose = {"Markdown", "Org Mode", "reStructuredText", "AsciiDoc", "Textile", "txt2tags", "Todo.txt",
                                        "MediaWiki", "Gemtext", "Fountain", "ChangeLog", "LRC Lyrics", "SubRip Subtitles",
                                        "Web Video Text Tracks", "Email", "Log File (simplified)", "Log File (advanced)", "CSV", "TSV",
                                        "CSV (comma)", "CSV (pipe)", "CSV (semicolon)", "CSV (whitespace)", "Rich Text Format", "Jira",
                                        "vCard, vCalendar, iCalendar", "PGN", "M3U"};
    if (n.isEmpty() || n == "None") return Kind::Plain;
    return prose.contains(n) ? Kind::Prose : Kind::Code;
}
}  // namespace

Repository& repo() {
    static Repository* r = [] {
        auto* x = new Repository;
        x->addCustomSearchPath(":/freepad");
        // definitions of one's own: Kate's XML files in %LOCALAPPDATA%\Freepad\syntax
        const QString own = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Freepad";
        if (QDir(own + "/syntax").exists()) x->addCustomSearchPath(own);
        return x;
    }();
    return *r;
}

Definition definition(const QString& name) { return name.isEmpty() ? Definition() : repo().definitionForName(name); }

KSyntaxHighlighting::Theme theme() {
    const auto t = repo().theme(::theme::t().dark ? "Freepad Dark" : "Freepad Light");
    return t.isValid() ? t : repo().defaultTheme(::theme::t().dark ? Repository::DarkTheme : Repository::LightTheme);
}

const Lang& lang(const QString& name) {
    static QHash<QString, Lang> cache;
    auto it = cache.find(name);
    if (it != cache.end()) return *it;
    Lang l;
    if (!name.isEmpty()) {
        const Definition d = repo().definitionForName(name);
        if (!d.isValid()) return lang({});
        l.name = name;
        l.section = d.section();
        l.globs = d.extensions();
        l.kind = kindOf(name);
        l.lineComment = d.singleLineCommentMarker();
        const auto b = d.multiLineCommentMarker();
        l.blockStart = b.first;
        l.blockEnd = b.second;
        l.indentFolds = d.indentationBasedFoldingEnabled();
        // ' is not a string everywhere
        static const QSet<QString> noApos = {"Rust", "Common Lisp", "Scheme", "Racket", "Clojure", "Haskell", "OCaml", "Objective Caml", "FSharp",
                                             "Fennel", "Hy", "Emacs Lisp", "Matlab", "Octave", "VHDL", "Ada", "Verilog", "SystemVerilog", "Standard ML",
                                             "Visual Basic .NET", "VBScript", "Visual Basic for Applications", "LaTeX", "Lean", "Elm", "PureScript", "Agda"};
        if (noApos.contains(name)) l.quotes = "\"";
        else if (!QStringList{"JavaScript", "TypeScript", "JavaScript React (JSX)", "TypeScript React (TSX)", "Go", "Bash", "Vue", "Svelte", "Markdown", "ReScript"}.contains(name))
            l.quotes = "\"'";
        if (name == "Python" || name == "Mojo") l.lineComment = "#";
    }
    return *cache.insert(name, l);
}

const QStringList& names() {
    static const QStringList v = [] {
        QStringList out;
        for (const auto& d : repo().definitions())
            if (pickable(d)) out << d.name();
        out.removeDuplicates();
        std::sort(out.begin(), out.end(), [](const QString& a, const QString& b) { return title(a).compare(title(b), Qt::CaseInsensitive) < 0; });
        return out;
    }();
    return v;
}

QString title(const QString& name) {
    static const QHash<QString, QString> m = {
        {"", "Plain text"}, {"FSharp", "F#"}, {"Objective Caml", "OCaml"}, {"SML", "Standard ML"}, {"Mathematica", "Wolfram (Mathematica)"}, {"PHP (HTML)", "PHP"}, {"MS-DOS Batch", "Batch"},
        {"Intel x86 (NASM)", "Assembly x86 (NASM)"}, {"Intel x86 (FASM)", "Assembly x86 (FASM)"}, {"GNU Assembler", "Assembly (GNU)"}, {"ARM Assembler", "Assembly ARM"},
        {"MIPS Assembler", "Assembly MIPS"}, {"AVR Assembler", "Assembly AVR"}, {"Asm6502", "Assembly 6502"}, {"Motorola 68k (VASM/Devpac)", "Assembly 68k"}, {"R Script", "R"},
        {"Godot", "GDScript"}, {"Matlab", "MATLAB"}, {"progress", "OpenEdge ABL (Progress)"}, {"ANSI C89", "C (ANSI C89)"}, {"ILERPG", "RPG (ILE)"}, {"ANS-Forth94", "Forth"}, {"Tcl/Tk", "Tcl"},
        {"TypeScript React (TSX)", "TypeScript React"}, {"JavaScript React (JSX)", "JavaScript React"}, {"Visual Basic .NET", "Visual Basic"}, {"scilab", "Scilab"}, {"yacas", "Yacas"}, {"ferite", "Ferite"},
        {"k", "K"}, {"q", "Q (kdb+)"}, {"dot", "Graphviz DOT"}, {"LESSCSS", "Less"}, {"SASS", "Sass"}, {"WebAssembly Text", "WebAssembly"}, {"toit", "Toit"}, {"Object Pascal", "Delphi (Object Pascal)"},
        {"AutoHotKey", "AutoHotkey"}, {"INI Files", "INI"}, {"Log File (simplified)", "Log file"}, {"Log File (advanced)", "Log file (advanced)"}, {"InnoSetup", "Inno Setup"}, {"Fortran (Free Format)", "Fortran"},
        {"Fortran (Fixed Format)", "Fortran (fixed format)"}, {"CUE Sheet", "CUE sheet"}, {"CUE", "CUE language"}};
    const auto it = m.find(name);
    return it != m.end() ? *it : name;
}

int count() { return int(names().size()); }

QString forFile(const QString& path, const QString& firstLine) {
    const QString name = QFileInfo(path).fileName();
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == "txt" && name.compare("CMakeLists.txt", Qt::CaseInsensitive) != 0) return {};
    // what people mean by these, where several definitions claim them
    static const QHash<QString, QString> fixed = {{"h", "C++"}, {"hpp", "C++"}, {"json", "JSON"}, {"m", "Objective-C"}, {"pl", "Perl"}, {"ts", "TypeScript"}, {"v", "Verilog"},
                                                  {"fs", "FSharp"}, {"r", "R Script"}, {"cls", "Visual Basic for Applications"}, {"ino", "Arduino"}, {"sc", "Scala"},
                                                  {"as", "ActionScript 2.0"}, {"gd", "Godot"}, {"sol", "Solidity"}, {"st", "Smalltalk"}, {"cu", "CUDA"},
                                                  {"bas", "Visual Basic for Applications"}, {"pde", "Processing"}, {"s", "GNU Assembler"}, {"asm", "Intel x86 (NASM)"},
                                                  {"inc", "PHP (HTML)"}, {"d", "D"}, {"pro", "QMake"}, {"php", "PHP (HTML)"}, {"log", "Log File (simplified)"}};
    const QString f = fixed.value(ext);
    if (!f.isEmpty() && repo().definitionForName(f).isValid()) return f;
    const Definition d = repo().definitionForFileName(name);
    if (d.isValid() && d.name() != "None") return d.name();
    if (firstLine.startsWith("#!")) {
        static const QPair<const char*, const char*> tools[] = {{"python", "Python"}, {"bash", "Bash"}, {"zsh", "Zsh"}, {"fish", "Fish"}, {"node", "JavaScript"}, {"deno", "TypeScript"},
                                                                {"bun", "TypeScript"}, {"ruby", "Ruby"}, {"perl", "Perl"}, {"raku", "Raku"}, {"lua", "Lua"}, {"php", "PHP (HTML)"},
                                                                {"Rscript", "R Script"}, {"julia", "Julia"}, {"tclsh", "Tcl/Tk"}, {"awk", "AWK"}, {"elixir", "Elixir"}, {"escript", "Erlang"},
                                                                {"groovy", "Groovy"}, {"guile", "Scheme"}, {"racket", "Racket"}, {"pwsh", "PowerShell"}, {"nu", "Nushell"}, {"sh", "Bash"}};
        for (auto& [tool, n] : tools)
            if (firstLine.contains(QLatin1String(tool))) return QString::fromLatin1(n);
    }
    if (firstLine.startsWith("<?xml")) return "XML";
    if (firstLine.startsWith("<!DOCTYPE html", Qt::CaseInsensitive)) return "HTML";
    return {};
}

QString fromOldId(const QString& id) {
    static const QHash<QString, QString> m = {
        {"text", ""}, {"python", "Python"}, {"javascript", "JavaScript"}, {"typescript", "TypeScript"}, {"json", "JSON"}, {"html", "HTML"}, {"xml", "XML"}, {"css", "CSS"},
        {"c", "C"}, {"cpp", "C++"}, {"csharp", "C#"}, {"java", "Java"}, {"kotlin", "Kotlin"}, {"swift", "Swift"}, {"go", "Go"}, {"rust", "Rust"}, {"php", "PHP (HTML)"},
        {"ruby", "Ruby"}, {"lua", "Lua"}, {"gdscript", "Godot"}, {"sql", "SQL"}, {"powershell", "PowerShell"}, {"batch", "MS-DOS Batch"}, {"bash", "Bash"}, {"yaml", "YAML"},
        {"ini", "INI Files"}, {"innosetup", "InnoSetup"}, {"cmake", "CMake"}, {"glsl", "GLSL"}, {"markdown", "Markdown"}};
    return m.value(id, id);
}

const QSet<QString>& words(const QString& name) {
    static QHash<QString, QSet<QString>> cache;
    auto it = cache.find(name);
    if (it != cache.end()) return *it;
    QSet<QString> s;
    if (!name.isEmpty()) {
        const Definition d = repo().definitionForName(name);
        static const QRegularExpression ok("^[A-Za-z_@#$-][\\w$-]{1,60}$");
        auto add = [&](const Definition& x) {
            for (const QString& l : x.keywordLists()) {
                if (l.contains("alert", Qt::CaseInsensitive)) continue;
                for (const QString& w : x.keywordList(l))
                    if (ok.match(w).hasMatch()) s.insert(w);
            }
        };
        add(d);
        if (s.size() < 20)
            for (const auto& x : d.includedDefinitions())
                if (x.name() != "Alerts" && x.name() != "Comments" && s.size() < 4000) add(x);
    }
    return *cache.insert(name, s);
}

QString Lang::title() const { return syntax::title(name); }

QString Lang::suffix() const {
    static const QHash<QString, QString> best = {{"Python", "py"}, {"C++", "cpp"}, {"C", "c"}, {"Markdown", "md"}, {"HTML", "html"}, {"Bash", "sh"}, {"JavaScript", "js"},
                                                 {"TypeScript", "ts"}, {"Perl", "pl"}, {"Ruby", "rb"}, {"Haskell", "hs"}, {"R Script", "r"}, {"Pascal", "pas"},
                                                 {"MS-DOS Batch", "bat"}, {"PHP (HTML)", "php"}, {"Java", "java"}, {"C#", "cs"}, {"FSharp", "fs"}, {"INI Files", "ini"}};
    if (best.contains(name)) return best[name];
    for (const QString& g : globs)
        if (g.startsWith("*.") && !g.mid(2).contains('*') && !g.mid(2).contains('[')) return g.mid(2);
    return "txt";
}
}  // namespace syntax

#include "settingssearch.h"

#include <QHash>

#include "i18n.h"

namespace settingssearch {
QString plain(const QString& s, QVector<int>* at) {
    QString out;
    out.reserve(s.size());
    QVector<int> from;
    from.reserve(s.size());
    for (int i = 0; i < s.size(); ++i) {
        const QChar c = s[i];
        if (c.unicode() == 0x2019) {  // as typed
            out += '\'';
            from << i;
            continue;
        }
        if (c.unicode() == 0xdf) {
            out += "ss";
            from << i << i;
            continue;
        }
        if (c.unicode() < 128) {
            out += c.toLower();
            from << i;
            continue;
        }
        for (QChar d : QString(c).normalized(QString::NormalizationForm_D).toCaseFolded()) {
            if (d.category() == QChar::Mark_NonSpacing) continue;
            out += d;
            from << i;
        }
    }
    // colour or color, grey or gray
    for (int i = int(out.indexOf("colour")); i >= 0; i = int(out.indexOf("colour", i))) {
        out.remove(i + 4, 1);
        from.removeAt(i + 4);
    }
    for (int i = int(out.indexOf("grey")); i >= 0; i = int(out.indexOf("grey", i))) out[i + 2] = 'a';
    if (at) *at = from;
    return out;
}

QStringList words(const QString& query) {
    QStringList out;
    QString now;
    const QString q = plain(query);
    for (QChar c : q + ' ') {
        // the + of Ctrl+F belongs to the word
        if (c.isLetterOrNumber() || c == '+' || c == '#' || c == '\'') now += c;
        else if (!now.isEmpty()) {
            if (!out.contains(now)) out << now;
            now.clear();
        }
    }
    return out;
}

namespace {
// where a word begins somewhere in the text, or is inside of another
int fit(const QString& hay, const QString& word, int start, int inside) {
    bool in = false;
    for (int i = int(hay.indexOf(word)); i >= 0; i = int(hay.indexOf(word, i + 1))) {
        if (i == 0 || !hay[i - 1].isLetterOrNumber()) return start;
        in = true;
    }
    return in && word.size() >= 3 ? inside : 0;
}

// how many letters are missing, added, wrong or swapped
int distance(QStringView a, QStringView b) {
    const int n = int(a.size()), m = int(b.size());
    QVector<int> before(m + 1), last(m + 1), row(m + 1);
    for (int j = 0; j <= m; ++j) last[j] = j;
    for (int i = 1; i <= n; ++i) {
        row[0] = i;
        for (int j = 1; j <= m; ++j) {
            row[j] = qMin(qMin(last[j] + 1, row[j - 1] + 1), last[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1));
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) row[j] = qMin(row[j], before[j - 2] + 1);
        }
        before = last;
        last = row;
    }
    return last[m];
}

int nearly(const QString& hay, const QString& word, int points) {
    if (word.size() < 4) return 0;
    const int allowed = word.size() >= 8 ? 2 : 1;
    for (const QString& h : words(hay)) {
        if (h.size() + allowed < word.size()) continue;
        // the beginning counts as well: people are still typing
        for (int len = qMax(1, int(word.size()) - allowed); len <= qMin(int(h.size()), int(word.size()) + allowed); ++len)
            if (distance(word, QStringView(h).left(len)) <= allowed) return points;
    }
    return 0;
}
}  // namespace

int score(const Words& w, const QStringList& query, Mode mode) {
    if (query.isEmpty()) return 0;
    int sum = 0;
    for (const QString& q : query) {
        int s = qMax(fit(w.title, q, 100, 60), fit(w.also, q, 70, 30));
        s = qMax(s, fit(w.group, q, 45, 20));
        if (q.size() > 1) s = qMax(s, qMax(fit(w.text, q, 40, q.size() > 3 ? 12 : 0), fit(w.options, q, 35, q.size() > 3 ? 10 : 0)));
        if (q.size() > 1) s = qMax(s, fit(w.page, q, 30, 0));
        if (mode == Typos && !s) s = qMax(nearly(w.title, q, 50), qMax(nearly(w.also, q, 40), nearly(w.group, q, 30)));
        if (mode == Any) {
            if (q.size() < 4 || s < 40) s = 0;
        } else if (!s) {
            return 0;
        }
        sum += s;
    }
    if (!sum) return 0;
    const QString all = query.join(' ');
    if (w.title == all) sum += 120 * int(query.size());
    else if (w.title.startsWith(all)) sum += 60 * int(query.size());
    else if (query.size() > 1 && (w.title.contains(all) || w.also.contains(all))) sum += 30 * int(query.size());
    return qMax(1, sum / int(query.size()));
}

QString marked(const QString& text, const QStringList& query, const QString& style) {
    QVector<int> at;
    const QString p = plain(text, &at);
    QVector<bool> on(text.size(), false);
    bool any = false;
    auto mark = [&](const QString& q, bool insideToo) {
        bool hit = false;
        for (int i = int(p.indexOf(q)); i >= 0; i = int(p.indexOf(q, i + 1))) {
            const bool start = i == 0 || !p[i - 1].isLetterOrNumber();
            if (!start && !insideToo) continue;
            for (int k = at[i]; k <= at[i + q.size() - 1]; ++k) on[k] = true;
            hit = any = true;
        }
        return hit;
    };
    for (const QString& q : query)
        if (!mark(q, false) && q.size() >= 3) mark(q, true);
    if (!any) return {};
    QString out;
    for (int i = 0; i < text.size();) {
        int j = i;
        while (j < text.size() && on[j] == on[i]) ++j;
        QString part = text.mid(i, j - i).toHtmlEscaped();
        part.replace('\n', "<br>");
        out += on[i] ? "<span style=\"" + style + "\">" + part + "</span>" : part;
        i = j;
    }
    return out;
}

QString synonyms(const QString& title) {
    static const QHash<QString, const char*> table = {
        // appearance
        {"Theme", "dark mode, light mode, night, black, white, look, colours"},
        {"Accent colour", "highlight, orange, colours"},
        {"Language", "translation, Spanish, French, German, English"},
        {"Animations", "motion, transitions, effects, speed"},
        {"The text cursor glides", "smooth caret, smooth cursor, animation"},
        {"Menu bar", "hide menus"},
        {"Status bar", "bottom bar, word count"},
        {"Compact layout", "small window, hide panels"},
        // notes
        {"Font", "typeface, text size, letters"},
        {"Your snippets", "snippet, template, abbreviation, shortcut text, expand"},
        {"Colours in code", "color, swatch, hex, rgb, css"},
        {"Keep what isn't saved", "session, restore, reopen, unsaved, close"},
        {"Check spelling", "spell check, spelling mistakes, dictionary"},
        {"Correct common mistakes while typing", "autocorrect, typos"},
        {"Show links", "URL, hyperlinks, web addresses"},
        {"Languages", "dictionary, spell check"},
        {"Show answers", "calculator, calculate, equation, solve, formula, algebra"},
        {"Handwritten math", "handwriting, ink, pen, recognise, recognition"},
        {"Read math on the screen", "screenshot, capture, OCR, global hotkey, shortcut"},
        {"Better reading of formulas", "OCR, LaTeX, model, AI, download"},
        {"Freepad's licence", "license, licence, GPL, open source, free software, warranty"},
        {"Licences of others", "license, licence, Qt, LGPL, open source, third party, credits"},
        {"Angles without a sign", "trigonometry, sine, sin, cos"},
        {"Decimal places", "precision, rounding, round"},
        {"Keep earlier versions", "history, backup, recover"},
        {"Lock protected notes when unused", "password, timeout, security, privacy"},
        {"Notes folder", "location, directory, path"},
        {"Save files by itself", "autosave, automatic saving"},
        {"When Freepad starts", "startup, launch, first page, start screen, restore, reopen, tabs, session"},
        // code
        {"Tab width", "indentation, indent size"},
        {"Indent with spaces", "indentation, tabs"},
        {"Show spaces and tabs", "whitespace, invisible characters"},
        {"Suggestions", "autocomplete, completion, IntelliSense"},
        {"Close brackets and quotes", "auto close, pairs, parentheses"},
        {"Information on hover", "tooltip, documentation, help"},
        {"Minimap", "overview, map"},
        {"Folding", "collapse, hide code"},
        {"Indent guides", "vertical lines, indentation"},
        {"Keep headers in view", "sticky scroll"},
        {"Colours from the language server", "semantic highlighting, syntax colours"},
        {"Hints between words", "inlay hints, type hints"},
        {"Format when saving", "formatter, beautify, tidy"},
        {"Who changed the line", "Git blame, author"},
        {"Shell", "PowerShell, Bash, command line, console"},
        // whiteboard
        {"Select from any layer", "auto select, pick"},
        {"New text boxes get their own layer", "text layer"},
        {"Pen pressure", "stylus, graphics tablet, Wacom"},
        {"Line smoothing", "stabiliser, steady lines, shaky hand, drawing"},
        // window
        {"Always on top", "pin, stay above other windows, float"},
        {"Opacity", "transparency, transparent, see-through"},
        {"Solid while I'm using the window", "fade, transparency, opacity"},
        {"Opacity while clicks go through", "click-through, transparency, transparent"},
        {"Icon next to the clock", "system tray, notification area, taskbar"},
        {"Keep running when the window is closed", "background, minimise to tray, quit"},
        {"Start with Windows", "autostart, startup, boot, sign in, launch"},
        {"Show or hide Freepad", "global hotkey, shortcut"},
        {"New note", "global hotkey, shortcut"},
        {"New whiteboard", "global hotkey, shortcut"},
        {"Let clicks through, on and off", "click-through, global hotkey, shortcut"},
        {"Always on top, on and off", "global hotkey, shortcut, pin"},
        {"Size in a corner", "snap, dock, resize, fit"},
        {"Leave a small gap at the edges", "margin, border, dock"},
        {"Snap when dragged near a corner", "magnet, dock"},
        // accessibility
        {"Size of everything", "zoom, scale, DPI, text size, bigger, larger, interface size"},
        {"High contrast", "visibility, low vision"},
        {"Contrast colours", "visibility, low vision, theme"},
        {"Colours for good and bad", "colour blindness, deuteranopia, protanopia, tritanopia"},
        {"Thickness of the text cursor", "caret, cursor width"},
        {"The text cursor blinks", "caret, flashing"},
        {"The line with the cursor", "current line, highlight line"},
        {"Easier letters", "dyslexia, dyslexic, reading font, OpenDyslexic, typeface"},
        {"In the whole interface", "interface font, dyslexia"},
        {"Room between lines", "line spacing, line height"},
        {"Room between letters", "letter spacing"},
        {"Room between words", "word spacing"},
        {"Only the current paragraph stands out", "focus mode, concentrate, dim"},
        {"Voice", "read aloud, text to speech, TTS"},
        {"Speed", "read aloud, voice, speech rate"},
        {"Loudness", "read aloud, voice, volume"},
        {"Hear the sample", "read aloud, try the voice"},
        {"Mark the word being read", "read aloud, follow, karaoke"},
        {"Tell screen readers what happens", "Narrator, NVDA, JAWS, blind, announcements"},
        {"A sound when something fails", "beep, audio, noise, errors"},
        {"Tab reaches every button", "keyboard navigation, focus"},
        {"A thick frame around what has the keyboard", "focus ring, outline, keyboard navigation"},
        {"Larger scroll bars, handles and rows", "touch, bigger buttons, targets, motor"},
        {"Less motion", "animations, reduce motion, effects"},
        {"Messages stay", "notifications, duration, timeout"},
        {"Every command can have the keys that suit you", "shortcuts, hotkeys, key bindings, remap"},
        // assistant
        {"Use the assistant", "AI, artificial intelligence, chat, Claude, GPT, Copilot"},
        {"Service", "AI, provider, Ollama, OpenAI, local model"},
        {"Address", "URL, endpoint, server"},
        {"Key", "API key, token, password"},
        {"Model", "AI, Claude, GPT"},
        {"How hard it thinks", "effort, reasoning"},
        {"Suggest what comes next", "AI, autocomplete, ghost text, Copilot"},
        {"Another model for that", "AI, autocomplete"},
        // about
        {"Where to look", "update address, new version"},
        {"Look once a day", "automatic updates"},
        {"Newer version", "check for updates, upgrade"},
        // doors to whole pages
        {"Programming languages", "compiler, interpreter, run command, language server, LSP, syntax highlighting"},
        {"Keyboard shortcuts", "hotkeys, key bindings, remap, reset"},
        {"About Freepad", "version, licence, Qt"},
    };
    const char* s = table.value(title);
    if (!s) return {};
    const QString english = QString::fromUtf8(s), own = tx(english);
    return own == english ? english : own + ", " + english;
}
}  // namespace settingssearch

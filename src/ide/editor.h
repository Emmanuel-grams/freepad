// The text editor: a plain notepad, and a code editor when the document has a language.
#pragma once
#include "../motion.h"
#include <QPlainTextEdit>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <functional>

#include "completion.h"
#include "syntax.h"

class QMenu;
class SyntaxHl;
class Minimap;

struct Diagnostic {
    int line = 0, col = 0, endLine = 0, endCol = 0;  // from 0
    int severity = 1;                                // 1 error, 2 warning, 3 information, 4 hint
    QString message, source;
    QJsonObject raw;                                 // as the server sent it
};

// what a language server says about words: their colours, and small hints between them
struct SemToken {
    int col = 0, length = 0, type = 0, mods = 0;
};
struct Inlay {
    int col = 0;
    QString text;
};

class Editor : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit Editor(QWidget* parent = nullptr);
    ~Editor() override;

    void setLanguage(const QString& name);
    const syntax::Lang& language() const { return *lang_; }
    bool codeMode() const { return lang_->isCode(); }
    QString rawText() const;  // toPlainText() turns no-break spaces into spaces; this doesn't
    void loadText(const QString& s);
    std::function<bool(const QMimeData* md)> pasteWanted;  // something else than text: taken care of
    std::function<bool(const QMimeData* md)> pastePossible;

    // appearance (shared settings, applied to every editor)
    struct Look {
        QString noteFont, codeFont;
        double noteSize = 11, codeSize = 10.5;
        int tab = 4;
        bool spaces = true, pairs = true, complete = true, guides = true, whitespace = false, lineNumbers = true,
             noteLineNumbers = false, minimap = true, folding = true, hover = true,
             spelling = true, spellCode = false, autocorrect = true, links = true, sticky = true, inlays = true, semantic = true,
             blame = false, formatOnSave = false, swatches = true;
        int math = 2;  // answers in notes: 0 none, 1 after "=", 2 wherever there is something to work out
        int handwriting = 2;  // math written by hand on whiteboards: 0 isn't read, 1 when it is selected, 2 while it is written
        bool mathDegrees = false;
        int mathDigits = 6;
    };
    static Look look;
    void applyLook();
    void setZoom(int percent);
    int zoom() const { return zoom_; }
    void setWrap(bool on);
    bool wrap() const { return lineWrapMode() != NoWrap; }
    // this document's own indentation, found out when it is loaded
    int tabWidth() const { return tab_; }
    bool useSpaces() const { return spaces_; }
    void setIndent(int width, bool spaces);

    // editing commands
    void toggleComment();
    void indent(bool in);
    void moveLines(int dir);
    void duplicateLines();
    void deleteLines();
    void joinLines();
    void sortLines();
    void changeCase(bool upper);
    void trimTrailing();
    void insertAtCursor(const QString& s);
    void goTo(int line, int col = 0);  // from 0
    void selectRange(int line, int col, int endLine, int endCol);
    void triggerCompletion(bool manual);

    // several cursors
    void addCursorBelow(int dir);
    void addNextOccurrence();
    void selectAllOccurrences();
    void clearExtraCursors();
    int cursorCount() const { return int(extra_.size()) + 1; }

    // folding
    bool foldable(const QTextBlock& b) const;
    bool folded(const QTextBlock& b) const;
    void toggleFold(const QTextBlock& b);
    void foldAll();
    void unfoldAll();
    void reveal(int position);  // unfolds what hides it

    // help from outside (language servers)
    void setDiagnostics(const QVector<Diagnostic>& d);
    const QVector<Diagnostic>& diagnostics() const { return diags_; }
    void addCompletions(const QVector<CompletionItem>& items, int requestId);
    void showHover(const QString& markdown, int requestId);
    void showSignature(const QString& html);
    void hideHelp();
    void setLineChanges(const QMap<int, char>& c);  // line from 0: 'a'dded, 'm'odified, 'd'eleted above
    QPair<int, int> lineCol(int position) const;
    int positionOf(int line, int col) const;
    QString wordAt(int position) const;
    void insertSnippet(const QString& text, int removeBefore);
    bool expandSnippet();  // the word before the cursor is one's own snippet
    QString fileName;      // for snippets
    int swatchAt(const QPoint& p, int* line) const;  // which colour of the line; -1
    void pickSwatch(int line, int n, const QColor& c);

    void setFindSelections(const QList<QTextEdit::ExtraSelection>& s);
    QSize contentSize() const;

    // bookmarks
    void toggleBookmark();
    void goBookmark(int dir);
    void clearBookmarks();
    QList<int> bookmarks() const;
    void setBookmarks(const QList<int>& lines);

    // columns: the same part of several lines
    void selectColumns(int line0, int col0, int line1, int col1);
    void extendColumns(int dLine, int dCol);

    // writing
    bool prose() const { return !codeMode() && !isReadOnly(); }
    bool toggleCheck(int line);  // "- [ ]"
    bool resolveConflict(int line, int which);  // the one that starts there: 0 ours, 1 theirs, 2 both
    int conflictAt(QPoint viewportPos, int* line) const;  // which of its words; -1 none
    QString linkAt(int position) const;
    void refreshMarks();         // spelling and links in what is visible
    void setSpoken(int from, int length);  // the word being read aloud
    void setGhost(const QString& text);    // a suggestion after the cursor: Tab takes it
    QString ghost() const { return ghost_; }
    static std::function<void(QKeyEvent*)> tap;  // records macros

    // answers behind lines that hold a problem
    struct MathMark {
        QString line;        // what the line says: the answer is only as good as that
        QString text, fill;  // what is shown, what Tab writes
        bool asks = false;   // the line ends with an equals sign
        int start = 0, length = 0;  // the problem's part of the line
        bool operator==(const MathMark& o) const { return line == o.line && text == o.text && fill == o.fill && asks == o.asks; }
    };
    void setMath(const QHash<int, MathMark>& m);
    const QHash<int, MathMark>& math() const { return math_; }
    int mathAt(QPoint viewportPos) const;       // the line whose answer is there; -1 none
    QRectF mathRect(int line) const;            // where it is shown
    bool takeMath();                            // writes the answer of the current line

    // debugging
    void setBreakpoints(const QMap<int, int>& lines);  // line -> 0 set, 1 not reachable, 2 with a condition, 3 off
    const QMap<int, int>& breakpoints() const { return breaks_; }
    void setExecutionLine(int line);
    bool takesBreakpoints = false;

    // what others know about the code
    void setSemantic(const QHash<int, QVector<SemToken>>& tokens);
    void setInlays(const QHash<int, QVector<Inlay>>& hints);
    void setBlame(const QHash<int, QString>& lines);  // who wrote it, shown after the current line
    const QHash<int, QVector<Inlay>>& inlays() const { return inlays_; }

    std::function<QString(int)> lineLabel;  // other line numbers (comparing)

    int gutterWidth() const;
    void paintGutter(QPaintEvent* e);
    void gutterPress(QPoint p, bool extend);
    void gutterMove(QPoint p);
    QColor styleColor(int textStyle) const;

signals:
    void zoomChanged(int percent);
    void languageChanged();
    void completionAccepted(const QJsonObject& raw);
    void completionWanted(int line, int col, const QString& trigger, int requestId);
    void hoverWanted(int line, int col, int requestId);
    void signatureWanted(int line, int col);
    void definitionWanted(int line, int col);
    void linkActivated(const QString& link);
    void mathClicked(int line);
    void breakpointToggled(int line);
    void linesShifted(int line, int by);             // what was below that line moved
    void breakpointMenu(int line, const QPoint& global);
    void actionsWanted(const QPoint& global);       // quick fixes
    void menuWanted(QMenu* menu);                   // the window adds what it can do
    void bookmarksChanged();
    void cursorsChanged();

protected:
    void keyPressEvent(QKeyEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void changeEvent(QEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;
    void scrollContentsBy(int dx, int dy) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void insertFromMimeData(const QMimeData* md) override;
    bool canInsertFromMimeData(const QMimeData* md) const override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void inputMethodEvent(QInputMethodEvent* e) override;

private:
    friend class Minimap;
    friend class SyntaxHl;
    friend class StickyLines;
    bool hl_off() const;
    double swatchRoom() const;
    QRectF swatchRect(const QTextBlock& b, int col) const;
    bool style_ = false;  // a language of looks
    void rehighlightLines(const QList<int>& lines);
    void writingKey(QKeyEvent* e);
    bool continueList();
    bool wrapSelection(const QString& typed);
    void paintExtras(QPainter& p, QPaintEvent* e);
    void paintConflicts(QPainter& p, QPaintEvent* e);
    void paintMath(QPainter& p, QPaintEvent* e);
    QRectF mathPlace(const QTextBlock& b, const QRectF& block, const MathMark& m, QString* text) const;
    void shiftLines(int at, int by);
    int gutterLeft() const;  // room for bookmarks and breakpoints
    QVector<int> stickyChain() const;
    int lineHeightOf() const;
    QTimer markTimer_, conflictTimer_;
    QList<QTextEdit::ExtraSelection> marks_;
    QTextCursor spoken_;
    QString ghost_;
    int ghostAt_ = -1;
    QHash<int, MathMark> math_;
    QSet<int> mathNew_;  // those that have just come
    motion::Value mathIn_;
    int mathHover_ = -1;
    class SpacedLayout* spaced_ = nullptr;
    int spacing_ = 100;
    QList<QTextCursor> bookmarks_;
    QMap<int, int> breaks_;
    int execLine_ = -1, lines_ = 1, hoverBreak_ = -1;
    QHash<int, QVector<SemToken>> sem_;
    QHash<int, QVector<Inlay>> inlays_;
    QHash<int, QString> blame_;
    QPoint column_{-1, -1}, columnEnd_{-1, -1};  // column, line
    bool columnDrag_ = false, conflicts_ = false;
    QPoint pressAt_;
    class StickyLines* sticky_ = nullptr;
    void updateGutter();
    void updateExtra();
    bool handleReturn();
    bool handlePair(QKeyEvent* e);
    bool handleBackspace();
    bool handleHome(bool select);
    bool multiKey(QKeyEvent* e);
    void mergeCursors();
    void acceptCompletion();
    void gatherLocal(const QString& prefix);
    QString wordBeforeCursor() const;
    int indentOf(const QString& line) const;
    bool selectedLines(QTextCursor* c, int* first, int* last) const;
    int matchBracket(int pos) const;
    QTextBlock foldEnd(const QTextBlock& b, bool* keepLast) const;
    void refreshFolds(const QTextBlock& from);
    int foldColumn() const;
    bool nextPlaceholder();
    QPoint caretGlobal() const;
    void flashAt(int line);
    QRect flashRect() const;
    void detectIndent(const QString& text);

    QWidget* gutter_ = nullptr;
    Minimap* map_ = nullptr;
    SyntaxHl* hl_;
    const syntax::Lang* lang_;
    CompletionPopup* popup_;
    InfoPopup *hoverBox_, *sigBox_;
    QTimer extraTimer_, hoverTimer_, blink_;
    class GlideCaret* glide_ = nullptr;
    motion::Value flash_;
    int flashLine_ = -1;
    QList<QTextEdit::ExtraSelection> find_;
    QList<QTextCursor> extra_, places_;
    QVector<Diagnostic> diags_;
    QMap<int, char> changes_;
    QPoint hoverAt_;
    int zoom_ = 100, request_ = 0, foldHover_ = -1, tab_ = 4;
    bool spaces_ = true, caretOn_ = true, linkMode_ = false;
    QTextCursor link_;
};

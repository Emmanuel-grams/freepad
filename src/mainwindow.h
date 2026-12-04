#pragma once
#include <QMainWindow>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeySequence>
#include <QSet>
#include <QTimer>
#include <functional>

#include "ide/lsp.h"
#include "palette.h"

class BoardPage;
class BottomPanel;
class CornerDock;
class CornerPopup;
class Explorer;
class Git;
class GitPanel;
class OpacityPopup;
class OutlinePanel;
class Page;
class QFrame;
class QLabel;
class QMenuBar;
class QPropertyAnimation;
class QSettings;
class QSplitter;
class QStackedWidget;
class QTabBar;
class QToolButton;
class SearchPanel;
class WelcomePage;
class TextPage;
class Toast;
namespace motion {
class DropCover;
class SlideMark;
class TabPill;
}

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const QStringList& files = {}, bool extra = false);
    ~MainWindow() override;

    static QString dataDir();

    TextPage* newNote(const QString& language = {});
    TextPage* newCode();
    BoardPage* newBoard();
    class PdfPage* newPdf(bool pictures = false);
    WelcomePage* showStart();
    bool bringBack(const QString& uid);  // one of the tabs that wait
    void bringBackAll();
    void setPinned(Page* p, bool on);
    void bringPinned();
    void fillStart();
    void openFiles(const QStringList& files);
    void openFolder(const QString& dir);
    bool savePage(Page* p, bool as = false);
    bool closePage(Page* p);
    Page* currentPage() const;
    const QVector<Page*>& pages() const { return pages_; }
    bool saveSession();
    void bringToFront();
    QJsonObject sessionState(const QString& dir, QSet<QString>* used, bool* ok);
    void restoreState(const QJsonObject& root, const QString& dir);
    void finishEditing();  // text boxes being typed in
    void setClosingAll(bool kept) { closingAll_ = kept; }
    void openSettings(const QString& page = {});
    Page* takePage(Page* p);  // out of this window, for another one
    void adoptPage(Page* p);
    MainWindow* moveToNewWindow(Page* p);

    // two pages side by side
    bool isSplit() const { return !right_.isEmpty(); }
    bool onRight(Page* p) const { return right_.contains(p); }
    void splitPage(Qt::Orientation o = Qt::Horizontal);  // this document again, next to itself
    void moveToOtherSide(Page* p);
    void closeSplit();
    Page* makeTwin(Page* p);

    // commands and their keys
    struct Command {
        QString id, title, menu;
        QList<QKeySequence> def;
        QAction* action;
    };
    const QVector<Command>& commands() const { return commands_; }
    void applyKeys();
    QAction* command(const QString& id) const;
    int modesOf(QAction* a) const;  // where it applies: 1 notes, 2 code, 4 whiteboards, 8 PDFs
    void notify(const QString& text, const QString& icon = "info");
    void notify(const QString& text, const QString& icon, const QString& action, const std::function<void()>& f, bool announce = true);

    // window
    CornerDock* dock() const { return dock_; }
    void setOnTop(bool on);
    bool onTop() const { return onTop_; }
    void setOpacityPercent(int percent);
    int opacityPercent() const { return opacity_; }
    void setFade(bool on);
    bool fades() const { return fade_; }
    void setClickThrough(bool on);  // the mouse goes through to what is behind
    bool clickThrough() const { return through_; }
    void setThroughOpacity(int percent);
    int throughOpacity() const { return throughOpacity_; }
    void setAutosave(const QString& when);  // "off", "delay", "focus"
    QString autosave() const { return autosave_; }
    bool isCompact() const { return compact_; }
    void setTheme(const QString& theme, const QString& accent);
    void setMenuShown(bool on);
    bool menuShown() const { return showMenu_; }
    void setStatusShown(bool on);
    bool statusShown() const { return showStatus_; }
    void setCompactMode(int m);
    int compactMode() const { return compactMode_; }
    void setRestores(bool on) { restore_ = on; }
    bool restores() const { return restore_; }
    void setStartWith(const QString& s) { startWith_ = s; }
    QString startWith() const { return startWith_; }
    void applyLook();
    QString currentLanguage() const;
    QList<QPair<QString, QString>> shortcutList() const;

    // the IDE around code
    bool ideShown() const { return ide_; }
    QWidget* titleBar() const { return title_; }
    QWidget* sidebar() const { return side_; }
    BottomPanel* bottom() const { return bottom_; }
    Explorer* explorer() const { return explorer_; }
    SearchPanel* searchPanel() const { return search_; }
    OutlinePanel* outline() const { return outline_; }
    Palette* palettePopup() const { return palette_; }
    void openLink(const QString& link);
    void openNote(const QString& name);
    void showPage(Page* p);
    void showNotes(const QString& search = {});
    void makeSticky();
    void fromTemplate();
    void remind();
    void protectPage();
    void lockPages();
    void showHistory();
    void cloneRepository();
    void cloneInto(const QString& url, const QString& parent);
    Git* git() const { return git_; }
    GitPanel* gitPanel() const { return gitPanel_; }
    void insertNoteLink();
    class NotesPanel* notesPanel() const { return notes_; }
    void startMacro();
    void stopMacro();
    bool recordingMacro() const { return recording_; }
    void playMacro(int times = 1, const QString& name = {});
    class ComparePage* compare(TextPage* a, TextPage* b);
    class ComparePage* compareTexts(const QString& titleA, const QString& a, const QString& titleB, TextPage* b);
    void showSide(const QString& which);  // "files", "search", "outline", "git", "" to hide
    void toggleBottom();
    void runCurrent();
    void readAloud();
    void askAssistant(const QString& question, bool wholeFile);
    class AiPanel* assistant() const { return ai_; }
    void aiChanged();
    void nextArea(int dir);
    void runWith();          // arguments, folder, environment
    void debugCurrent();     // or go on
    void debugWith();        // one of the project's configurations
    void toggleBreakpoint();
    void editBreakpoint(const QString& path, int line);
    class Debugger* debugger() const { return dbg_; }
    class DebugPanel* debugPanel() const { return debugPanel_; }
    class DebugConsole* debugConsole() const { return debugConsole_; }
    void runTask();          // pick one
    void runTask(const struct Task& t);
    void build();
    void lastTask();
    class TestPanel* testPanel() const { return tests_; }
    QString projectDir() const;
    void openLocation(const Location& l);
    void applyWorkspaceEdit(const QJsonObject& e);
    void solveMath();
    void refreshMath();
    QVector<PaletteItem> calculate(const QString& problem);
    void openPalette(const QString& initial);
    void pickLanguage();

protected:
    void closeEvent(QCloseEvent* e) override;
    void changeEvent(QEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    QAction* act(QMenu* m, const QString& text, const QList<QKeySequence>& keys, const std::function<void()>& f, bool checkable = false);
    void buildTop();
    void markRail();
    void buildIde();
    void buildMenus();
    void addPage(Page* p, bool activate = true);
    void wire(TextPage* p);
    int indexOf(Page* p) const { return int(pages_.indexOf(p)); }
    void refreshTab(Page* p);
    void pageChanged();
    void dropPage(Page* p);
    void refreshTitle();
    void refreshStatus();
    void refreshActions();
    void refreshWindowButtons();
    void refreshIde();
    void placeSideOverlay();
    void updateCompact();
    void applyFrame();
    void setFrame(const QMargins& margins);
    void toggleFullScreen();
    bool isCaption(const QPoint& local) const;
    void applyOpacity(bool preview = false);
    void keepOnTop();
    void checkDisk();
    void fillRecent(QMenu* m);
    void addRecent(const QString& path, const char* key = "recent");
    static QJsonObject readSession();
    void restoreSession(bool everything);
    Page* restoreTab(const QJsonObject& o, const QString& dir);
    void loadSettings();
    void saveSettings();
    void openDialog();
    void openFolderDialog();
    QString workDir() const;
    struct RunSetup setupOf(const QString& file) const;
    void updateGutterChanges(TextPage* p);
    void removeSpareStart();
    TextPage* textPage() const;
    BoardPage* boardPage() const;
    class PdfPage* pdfPage() const;
    QString freshName(const QString& base) const;

    void autosaveNow(bool all);
    bool quietSave(Page* p);
    void refreshPanes();
    void placeThroughNote();
    QStackedWidget* stackOf(Page* p) const { return right_.contains(p) ? stackR_ : stack_; }

    QSettings* qs_;
    CornerDock* dock_;
    QVector<Page*> pages_;
    QWidget *title_, *topPad_;
    QMenuBar* bar_;
    QTabBar* tabs_;
    QStackedWidget *stack_, *stackR_;
    QFrame *paneL_, *paneR_;
    QSplitter* panes_;
    QSet<Page*> right_;
    QLabel* throughNote_ = nullptr;
    QVector<Command> commands_;
    QToolButton *menuBtn_, *plus_, *findBtn_, *opacityBtn_, *pin_, *cornerBtn_, *min_, *max_, *close_;
    OpacityPopup* opacityPopup_ = nullptr;
    CornerPopup* cornerPopup_ = nullptr;
    Palette* palette_ = nullptr;
    QPropertyAnimation* fadeAnim_;
    Toast* toast_;
    motion::TabPill* pill_;
    motion::SlideMark* railMark_ = nullptr;
    motion::DropCover* drop_ = nullptr;
    QWidget* box_ = nullptr;  // everything below the title bar
    int lastTab_ = 0;
    bool arriving_ = false, leaving_ = false;

    // IDE
    QWidget *rail_, *side_;
    QSplitter *hsplit_, *vsplit_;
    QStackedWidget* sideStack_;
    Git* git_;
    Explorer* explorer_;
    SearchPanel* search_;
    OutlinePanel* outline_;
    GitPanel* gitPanel_;
    class TestPanel* tests_ = nullptr;
    class AiPanel* ai_ = nullptr;
    class Debugger* dbg_ = nullptr;
    class DebugPanel* debugPanel_ = nullptr;
    class DebugConsole* debugConsole_ = nullptr;
    class DebugBar* debugBar_ = nullptr;
    void refreshDebug();
    QPointer<Editor> reading_;
    int readFrom_ = 0;
    QMetaObject::Connection readWord_, readState_;
    void startPlan(const struct DebugPlan& p);
    void showBreakpoints(TextPage* p);
    QString lastTask_;
    class NotesPanel* notes_;
    bool notesSide_ = false, aiSide_ = false;
    QDateTime lastUse_;
    QTimer lockTimer_;
    BottomPanel* bottom_;
    QHash<QString, QToolButton*> railButtons_;
    QToolButton *stBranch_, *stProblems_;
    QString folder_, sideWhich_ = "files", startWith_ = "start";
    bool ide_ = false, sideShown_ = true, bottomShown_ = false, sideOverlay_ = false;
    TextPage* running_ = nullptr;

    QMenu *mFile_, *mEdit_, *mCode_, *mBoard_, *mLayer_, *mPdf_, *mView_, *mWindow_, *mHelp_, *mMain_;
    QList<QAction*> textActions_, codeActions_, boardActions_, pdfActions_, noteActions_, proseActions_, all_;
    bool recording_ = false, playing_ = false;
    QJsonArray macro_;
    QMenu* mFormat_;
    QToolButton* stMacro_;
    QHash<QAction*, QString> menuOf_;
    QAction *aSticky_ = nullptr, *aWrap_, *aOnTop_ = nullptr, *aFade_, *aThrough_, *aMagnet_, *aGap_, *aStatus_, *aMenu_, *aLayers_, *aPreview_, *aBlame_, *aSpell_, *aRecord_, *aProtect_, *aLock_, *aHistory_;
    QMenu* mNotes_;

    bool onTop_ = false, fade_ = false, compact_ = false, showStatus_ = true, showMenu_ = false, restore_ = true, firstShow_ = true, checking_ = false, closing_ = false,
         altAlone_ = false;
    bool through_ = false, topBefore_ = false, closingAll_ = false, extra_ = false;
    bool framed_ = false, keepRect_ = false, toFull_ = false, maxBefore_ = false;  // while the frame changes; before full screen
    bool sideWide_ = false, sideNarrow_ = false;  // whether the side panel was open before the window got small, and big
    int sideWidth_ = 246;
    int opacity_ = 100, throughOpacity_ = 70;
    QString autosave_ = "off";
    QTimer autosaveTimer_;
    int compactMode_ = 0;  // 0 automatic, 1 always, 2 never
    QTimer topTimer_, sessionTimer_, previewTimer_, fitTimer_;
    int fitRevision_ = -1;
    QStringList closed_;
    QHash<Page*, QWidget*> statusBoxes_;
};

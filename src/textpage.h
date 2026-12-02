#pragma once
#include <QTimer>

#include "ide/lsp.h"
#include "page.h"
#include "textio.h"

class Editor;
class NoteMath;
class FindBar;
class QHBoxLayout;
class QLabel;
class QToolButton;

class TextPage : public Page {
    Q_OBJECT
public:
    explicit TextPage(QWidget* parent = nullptr);
    explicit TextPage(TextPage* of);  // a second view of the same text
    ~TextPage() override;

    Kind kind() const override { return Text; }
    QIcon icon() const override;
    bool isModified() const override;
    bool isBlank() const override;
    bool load(const QString& path, QString* err) override;
    bool save(const QString& path, QString* err) override;
    QString saveFilter() const override;
    QString defaultSuffix() const override;
    QJsonObject state(const QString& dir) const override;
    void restore(const QJsonObject& o, const QString& dir) override;
    QSize contentSize() const override;
    void undo() override;
    void redo() override;
    void cut() override;
    void copy() override;
    void paste() override;
    void remove() override;
    void selectAll() override;
    void zoomIn() override;
    void zoomOut() override;
    void zoomReset() override;
    void print() override;
    void setCompact(bool on) override;
    QList<QWidget*> statusWidgets() override;

    Editor* editor() const { return ed_; }
    FindBar* findBar() const { return find_; }
    NoteMath* math() const { return math_; }
    LspDoc* service() const { return lsp_; }
    bool isCode() const;
    void setLanguage(const QString& name, bool byUser);
    // the file to run: saved, or written to a temporary place when it has no name yet
    QString fileForRun(QString* err);
    QString servicePath() const;   // the path language servers know it by
    void goToDialog();
    void renameSymbol();
    void quickFix(const QPoint& global);
    void showDiff(const QString& title, const QString& text);
    void setEol(textio::Eol e);
    void setEncoding(textio::Encoding e);
    void setRunning(bool on);
    void refreshSymbols();
    const QVector<Symbol>& symbols() const { return symbols_; }
    bool isMarkdown() const;
    QString dataKind() const;  // "csv", "json" or nothing
    class DataView* dataView() const { return data_; }
    void replaceRange(int from, int length, const QString& with);
    void setPreview(bool on);
    void placePreview();
    bool previewShown() const { return previewOn_; }
    class MarkdownView* preview() const { return view_; }
    void format(const QString& what);  // "bold", "h1", "check", "table", …
    int words() const;

signals:
    void languagePickRequested();
    void runRequested();
    void stopRequested();
    void debugRequested();
    void symbolsChanged();
    void symbolPickRequested();
    void panelToggleRequested();
    void openLocation(const Location& l);
    void foundReferences(const QString& title, const QList<Location>& l);
    void applyEdit(const QJsonObject& e);
    void diagnosticsChanged();
    void linkActivated(const QString& link);

private:
    void mirror(Editor* from, Editor* to);
    QByteArray contents() override;
    bool setContents(const QByteArray& b) override;
    void emptyOut() override;
    void setDirty(bool on) override;
    void updateStatus();
    void updateService();
    void updateCrumbs();

    void updatePreview();
    void refreshBars();

    Editor* ed_;
    NoteMath* math_;
    class MarkdownView* view_ = nullptr;
    DataView* data_ = nullptr;
    QString dataWas_;
    QToolButton* dataBtn_;
    class QSplitter* vsplit_;
    QWidget* mdBar_;
    QToolButton* previewBtn_;
    QTimer viewTimer_, wordTimer_;
    int wordCount_ = 0, wordRev_ = -1;
    bool previewOn_ = false;
    double share_ = .5;  // what the text has of the width, next to the preview
    FindBar* find_;
    QWidget* bar_;
    QHBoxLayout* crumbs_;
    QToolButton *runBtn_, *stopBtn_, *panelBtn_, *debugBtn_;
    LspDoc* lsp_ = nullptr;
    QTimer symbolTimer_;
    QVector<Symbol> symbols_;
    QString crumbText_;
    textio::Encoding enc_ = textio::Encoding::Utf8;
    textio::Eol eol_ = textio::Eol::CRLF;
    bool mirroring_ = false;
    bool userLang_ = false, metaChanged_ = false, binary_ = false, diff_ = false, compact_ = false;
    QToolButton *pos_, *chars_, *zoom_, *indent_, *eolBtn_, *encBtn_, *langBtn_, *lspBtn_;
};

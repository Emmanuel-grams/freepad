// A PDF in a tab: its pages, the tools above them, and what stands beside them.
#pragma once
#include <QPointer>
#include <QTimer>
#include "../page.h"
#include "pdfview.h"

class ColorButton;
class EmptyState;
class FloatingPanel;
class FontBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QSettings;
class QSlider;
class QSpinBox;
class QSplitter;
class Strip;

namespace pdf {
class Panel;
}

class PdfPage : public Page {
    Q_OBJECT
public:
    explicit PdfPage(QWidget* parent = nullptr);
    ~PdfPage() override;

    Kind kind() const override { return Pdf; }
    QIcon icon() const override;
    bool isModified() const override;
    bool load(const QString& path, QString* err) override;
    bool save(const QString& path, QString* err) override;
    QString saveFilter() const override { return "PDF (*.pdf)"; }
    QString defaultSuffix() const override { return "pdf"; }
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

    pdf::View* view() const { return view_; }
    pdf::Panel* panel() const { return panel_; }
    bool ready() const { return view_->doc() != nullptr; }
    void startEmpty(QSizeF size = QSizeF(595, 842));
    bool startFromPictures(const QStringList& files);
    void fillMenu(QMenu* m);                               // everything that can be done
    void find(int step = 0);
    void togglePanel();
    bool panelShown() const;

    // page tools
    QVector<quint64> chosenPages() const;
    void rotatePages(int by);
    void deletePages();
    void duplicatePages();
    void movePages(const QVector<quint64>& ids, int before);
    void insertBlank(int before);
    bool insertFile(const QString& file, int before, const QVector<int>& pages = {}, bool ask = true);  // a PDF or a picture
    void insertFiles(const QStringList& files, int before);
    QString extractTo(const QString& file, const QVector<int>& pages);  // the error, or nothing
    void numberPages(int place, const QString& form, int start, bool skipFirst, double size);
    void watermark(const QString& text, const QColor& c, double opacity, bool slanted, const QVector<int>& pages);
    QString writeTo(const QString& file, const pdf::Options& o);
    QString exportPictures(const QString& folder, const QString& format, int dpi, const QVector<int>& pages);
    int blackOut();                                        // for good; how many pages
    void readPictures(const QVector<int>& pages);          // recognises what is written on them
    bool reading() const { return reading_; }
    QString allText(const QVector<int>& pages) const;
    void addHeading(const QString& title, int page, double y);

    static void loadOptions(QSettings& qs);
    static void saveOptions(QSettings& qs);

signals:
    void noteWanted(const QString& title, const QString& text);

protected:
    void resizeEvent(QResizeEvent* e) override;
    void showEvent(QShowEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    bool openDoc(const std::function<std::shared_ptr<pdf::Doc>(const QString& password, pdf::File::Error*)>& f, const QString& name, bool modified, QString* err, bool ask = true);
    void took(std::shared_ptr<pdf::Doc> d, bool modified);
    QToolButton* toolButton(const QString& icon, const QString& tip, pdf::Tool t);
    QWidget* group(std::initializer_list<QWidget*> w);
    void buildBar();
    void buildOptions();
    void refreshTools();
    void refreshOptions();
    void refreshStatus();
    void refreshNotice();
    void place();
    pdf::Style* style();
    void setStyle(const std::function<void(pdf::Style&)>& s, const std::function<void(pdf::Mark&)>& m, bool joined = false);
    void contextMenu(const QPoint& at);
    void pagesMenu(QMenu* m);
    void openLink(const QUrl& u);
    void chooseTool(pdf::Tool t);
    void insertPicture();
    void sign();
    void stamp(const QString& text, const QColor& c);
    void fillStamps(QMenu* m);
    bool mayPages();
    void readNext();
    QString suggestName(const QString& more) const;
    QString askFile(const QString& title, const QString& name) const;
    void say(const QString& text) { emit message(text); }
    QWidget* focusField() const;

    pdf::View* view_;
    pdf::Panel* panel_;
    QSplitter* split_;
    QWidget *bar_, *left_;
    Strip *tools_, *options_;
    FloatingPanel *optionsPanel_, *viewPanel_, *notice_;
    QLabel *noticeText_, *pageOf_;
    QPushButton *noticeA_, *noticeB_;
    QToolButton* noticeClose_;
    std::function<void()> noticeDoA_, noticeDoB_;
    QString noticeKind_;
    QSet<QString> noticesSeen_;
    QList<QPair<pdf::Tool, QToolButton*>> toolButtons_;
    QToolButton *panelBtn_, *shapeBtn_, *markBtn_, *coverBtn_, *moreBtn_, *undo_, *redo_, *zoomBtn_, *fitBtn_, *findBtn_;
    pdf::Tool shapeTool_ = pdf::Tool::Rect, markTool_ = pdf::Tool::Underline, coverTool_ = pdf::Tool::Cover;
    QLineEdit* pageField_;
    EmptyState* empty_ = nullptr;
    // how things look
    QWidget *gColor_, *gFill_, *gWidth_, *gOpacity_, *gText_, *gMark_;
    ColorButton *color_, *fill_;
    QList<QToolButton*> swatches_;
    QDoubleSpinBox *width_, *size_;
    QSlider* opacity_;
    FontBox* font_;
    QToolButton *bold_, *italic_, *frame_, *alignL_, *alignM_, *alignR_, *comment_, *front_, *dup_, *del_;
    bool filling_ = false;
    QElapsedTimer styleTime_;
    QToolButton *stPage_, *stZoom_, *stMarks_;
    QTimer placeTimer_;
    bool compact_ = false, showPanel_ = true, overlayShown_ = false, reading_ = false;
    int panelWidth_ = 210;
    bool closing_ = false;
    struct Job {
        QVector<quint64> todo;
        QHash<quint64, QVector<pdf::Word>> found;
        int at = 0;
        bool stop = false;
    };
    std::shared_ptr<Job> job_;  // reading
    // kept for the session
    mutable int stateVersion_ = -1;
    mutable QString stateBase_;
    QJsonObject waiting_;      // not opened yet: its password is needed
    QString waitingDir_;
    bool waitingModified_ = false;
};

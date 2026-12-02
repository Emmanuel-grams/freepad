#include "pdfdialogs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <cmath>

#include "../appcore.h"
#include "../board/boardpage.h"
#include "../i18n.h"
#include "../textio.h"
#include "../theme.h"
#include "../widgets.h"
#include "../winapi.h"

using theme::t;

namespace pdf::dialogs {
namespace {
class Dialog : public QDialog {
public:
    QVBoxLayout* v;
    QPushButton *ok, *cancel;
    Dialog(QWidget* w, const QString& title, const QString& text, const QString& yes, int width = 400) : QDialog(w) {
        setWindowTitle(title);
        setMinimumWidth(width);
        auto* all = new QVBoxLayout(this);
        all->setContentsMargins(20, 18, 20, 18);
        all->setSpacing(12);
        auto* h = theme::label({}, theme::Type::Title);
        h->setText(title);
        all->addWidget(h);
        if (!text.isEmpty()) {
            auto* l = theme::label({}, theme::Type::Body, "dim");
            l->setText(text);
            l->setWordWrap(true);
            all->addWidget(l);
        }
        v = new QVBoxLayout;
        v->setSpacing(10);
        all->addLayout(v);
        auto* row = new QHBoxLayout;
        row->addStretch(1);
        cancel = new QPushButton(tx("Cancel"));
        ok = new QPushButton(yes);
        ok->setProperty("accent", true);
        ok->setDefault(true);
        row->addWidget(cancel);
        row->addWidget(ok);
        all->addLayout(row);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(ok, &QPushButton::clicked, this, &QDialog::accept);
        winapi::setCaptionColor(winId(), t().panel);
    }
    QFormLayout* form() {
        auto* f = new QFormLayout;
        f->setHorizontalSpacing(14);
        f->setVerticalSpacing(10);
        f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        v->addLayout(f);
        return f;
    }
};
QLabel* dim(const QString& s) {
    auto* l = theme::label({}, theme::Type::Body, "dim");
    l->setText(s);
    return l;
}
QLabel* hint(const QString& s) {
    auto* l = theme::label({}, theme::Type::Caption, "dim");
    l->setText(s);
    l->setWordWrap(true);
    return l;
}
// a line that says which pages, and whether it can be read
QLineEdit* pagesField(Dialog* d, int count, const QString& text, QVector<int>* out) {
    auto* e = new QLineEdit(text);
    e->setPlaceholderText(tx("All, or like 1-3, 7, 9-"));
    e->setMinimumHeight(30);
    e->setAccessibleName(tx("Pages"));
    auto read = [=] {
        bool ok = false;
        *out = pagesOf(e->text(), count, &ok);
        d->ok->setEnabled(ok && !out->isEmpty());
    };
    QObject::connect(e, &QLineEdit::textChanged, d, read);
    read();
    return e;
}
}  // namespace

QVector<int> pagesOf(const QString& text, int count, bool* ok) {
    *ok = true;
    QVector<int> out;
    const QString s = text.trimmed();
    if (s.isEmpty() || s.compare(tx("All"), Qt::CaseInsensitive) == 0) {
        for (int i = 0; i < count; ++i) out << i;
        return out;
    }
    static const QRegularExpression one("^(\\d*)\\s*[-–]\\s*(\\d*)$");
    for (const QString& p : s.split(QRegularExpression("[,;]"), Qt::SkipEmptyParts)) {
        const QString q = p.trimmed();
        if (q.isEmpty()) continue;
        bool num = false;
        const int single = q.toInt(&num);
        int a = single, b = single;
        if (!num) {
            const auto m = one.match(q);
            if (!m.hasMatch() || (m.captured(1).isEmpty() && m.captured(2).isEmpty())) return *ok = false, QVector<int>();
            a = m.captured(1).isEmpty() ? 1 : m.captured(1).toInt();
            b = m.captured(2).isEmpty() ? count : m.captured(2).toInt();
        }
        if (a < 1 || b < 1 || a > count || b > count) return *ok = false, QVector<int>();
        for (int i = a;; i += a <= b ? 1 : -1) {
            if (!out.contains(i - 1)) out << i - 1;
            if (i == b) break;
        }
    }
    *ok = !out.isEmpty();
    return out;
}

QString pagesText(const QVector<int>& pages) {
    QStringList out;
    for (int i = 0; i < pages.size();) {
        int k = i;
        while (k + 1 < pages.size() && pages[k + 1] == pages[k] + 1) ++k;
        out << (k > i ? QString("%1-%2").arg(pages[i] + 1).arg(pages[k] + 1) : QString::number(pages[i] + 1));
        i = k + 1;
    }
    return out.join(", ");
}

bool askPages(QWidget* w, const QString& title, const QString& text, int count, const QString& suggestion, QVector<int>* out) {
    Dialog d(w, title, text, tx("OK"));
    auto* e = pagesField(&d, count, suggestion, out);
    d.v->addWidget(e);
    d.v->addWidget(hint(tx("The PDF has %1 pages.").arg(count)));
    e->setFocus();
    e->selectAll();
    return d.exec() == QDialog::Accepted;
}

bool askSplit(QWidget* w, int count, bool headings, QVector<QVector<int>>* parts, bool* atHeadings) {
    Dialog d(w, tx("Split into several PDFs"), tx("Each part becomes a file of its own. This one stays as it is."), tx("Split…"));
    auto* each = new QRadioButton(tx("Every so many pages"));
    auto* ranges = new QRadioButton(tx("These parts"));
    auto* heads = new QRadioButton(tx("At the headings of its contents"));
    each->setChecked(true);
    heads->setEnabled(headings);
    auto* n = new QSpinBox;
    n->setRange(1, qMax(1, count - 1));
    n->setMinimumHeight(30);
    auto* r = new QLineEdit;
    r->setPlaceholderText(tx("1-3; 4-10; 11-"));
    r->setMinimumHeight(30);
    r->setEnabled(false);
    d.v->addWidget(each);
    d.v->addWidget(n);
    d.v->addWidget(ranges);
    d.v->addWidget(r);
    d.v->addWidget(heads);
    auto* note = hint({});
    d.v->addWidget(note);
    auto read = [&] {
        n->setEnabled(each->isChecked());
        r->setEnabled(ranges->isChecked());
        parts->clear();
        bool ok = true;
        if (each->isChecked()) {
            for (int i = 0; i < count; ++i) {
                if (i % n->value() == 0) parts->append(QVector<int>());
                parts->last() << i;
            }
        } else if (ranges->isChecked()) {
            for (const QString& p : r->text().split(';', Qt::SkipEmptyParts)) {
                if (p.trimmed().isEmpty()) continue;
                bool good = false;
                const auto one = pagesOf(p, count, &good);
                if (!good) ok = false;
                parts->append(one);
            }
            ok = ok && !parts->isEmpty();
        }
        *atHeadings = heads->isChecked();
        d.ok->setEnabled(ok);
        note->setText(heads->isChecked() || !ok ? QString() : tx("%1 files").arg(parts->size()));
    };
    for (auto* b : {each, ranges, heads}) QObject::connect(b, &QRadioButton::toggled, &d, read);
    QObject::connect(n, &QSpinBox::valueChanged, &d, read);
    QObject::connect(r, &QLineEdit::textChanged, &d, read);
    read();
    return d.exec() == QDialog::Accepted;
}

QString askPassword(QWidget* w, const QString& name, bool wrong, bool* ok) {
    Dialog d(w, tx("This PDF has a password"), name, tx("Open"), 360);
    auto* e = new QLineEdit;
    e->setEchoMode(QLineEdit::Password);
    e->setPlaceholderText(tx("Password"));
    e->setAccessibleName(tx("Password"));
    e->setMinimumHeight(30);
    d.v->addWidget(e);
    if (wrong) {
        auto* l = hint(QString("<span style='color:%1'>%2</span>").arg(t().warn.name(), tx("That isn't the password.")));
        d.v->addWidget(l);
    }
    e->setFocus();
    *ok = d.exec() == QDialog::Accepted;
    return e->text();
}

// ---------------------------------------------------------------- numbers and watermarks
bool askNumbers(QWidget* w, int count, Numbers* n) {
    Dialog d(w, tx("Page numbers"), {}, tx("Add"));
    auto* f = d.form();
    auto* place = new QComboBox;
    place->addItems({tx("Top left"), tx("Top, in the middle"), tx("Top right"), tx("Bottom left"), tx("Bottom, in the middle"), tx("Bottom right")});
    place->setCurrentIndex(n->place);
    auto* form = new QComboBox;
    const QStringList forms{"%1", "%1 / %2", tx("Page %1"), tx("Page %1 of %2"), "– %1 –"};
    for (const QString& s : forms) {
        QString shown = s;
        form->addItem(shown.replace("%1", "1").replace("%2", QString::number(count)));
    }
    auto* start = new QSpinBox;
    start->setRange(0, 99999);
    start->setValue(n->start);
    auto* size = new QDoubleSpinBox;
    size->setRange(5, 40);
    size->setDecimals(0);
    size->setSuffix(" " + tx("pt"));
    size->setValue(n->size);
    auto* skip = new QCheckBox(tx("Not on the first page"));
    f->addRow(dim(tx("Where")), place);
    f->addRow(dim(tx("Look")), form);
    f->addRow(dim(tx("First number")), start);
    f->addRow(dim(tx("Size")), size);
    d.v->addWidget(skip);
    if (d.exec() != QDialog::Accepted) return false;
    n->place = place->currentIndex();
    n->form = forms[form->currentIndex()];
    n->start = start->value();
    n->size = size->value();
    n->skipFirst = skip->isChecked();
    return true;
}

bool askWatermark(QWidget* w, int count, Water* x) {
    Dialog d(w, tx("Watermark"), {}, tx("Add"));
    auto* f = d.form();
    auto* text = new QComboBox;
    text->setEditable(true);
    text->addItems({tx("DRAFT"), tx("CONFIDENTIAL"), tx("COPY"), tx("SAMPLE"), tx("DO NOT COPY")});
    text->setMinimumHeight(30);
    auto* color = new ColorButton(tx("Colour"), false);
    color->setColor(x->color);
    auto* op = new QSlider(Qt::Horizontal);
    op->setRange(5, 100);
    op->setValue(int(x->opacity * 100));
    auto* slant = new QCheckBox(tx("Slanted"));
    slant->setChecked(x->slanted);
    auto* pages = pagesField(&d, count, {}, &x->pages);
    f->addRow(dim(tx("Text")), text);
    f->addRow(dim(tx("Colour")), color);
    f->addRow(dim(tx("Strength")), op);
    f->addRow(dim(tx("Pages")), pages);
    d.v->addWidget(slant);
    QObject::connect(color, &ColorButton::picked, &d, [&](const QColor& c) { x->color = c; });
    QObject::connect(text, &QComboBox::editTextChanged, &d, [&](const QString& s) { d.ok->setEnabled(!s.trimmed().isEmpty() && !x->pages.isEmpty()); });
    if (d.exec() != QDialog::Accepted) return false;
    x->text = text->currentText().trimmed();
    x->opacity = op->value() / 100.;
    x->slanted = slant->isChecked();
    return true;
}

// ---------------------------------------------------------------- protecting
bool askProtect(QWidget* w, Protect* p) {
    Dialog d(w, tx("Protect with a password"), tx("It is needed to open the PDF from then on. Nobody can reset it. The file is encrypted with AES-256, which every recent PDF reader knows."), tx("Protect"), 430);
    auto* a = new QLineEdit;
    auto* b = new QLineEdit;
    for (auto* e : {a, b}) {
        e->setEchoMode(QLineEdit::Password);
        e->setMinimumHeight(30);
    }
    a->setPlaceholderText(tx("Password"));
    b->setPlaceholderText(tx("The same again"));
    a->setAccessibleName(tx("Password"));
    b->setAccessibleName(tx("The same password again"));
    d.v->addWidget(a);
    d.v->addWidget(b);
    auto* note = hint({});
    d.v->addWidget(note);
    auto* limit = new QCheckBox(tx("Limit what others may do with it"));
    d.v->addWidget(limit);
    auto* box = new QWidget;
    auto* bv = new QVBoxLayout(box);
    bv->setContentsMargins(22, 0, 0, 0);
    auto* print = new QCheckBox(tx("They may print it"));
    auto* copy = new QCheckBox(tx("They may copy its text"));
    auto* comment = new QCheckBox(tx("They may add notes and fill in forms"));
    auto* change = new QCheckBox(tx("They may change it"));
    for (auto* c : {print, copy, comment, change}) {
        c->setChecked(c != change);
        bv->addWidget(c);
    }
    auto* o = new QLineEdit;
    o->setEchoMode(QLineEdit::Password);
    o->setMinimumHeight(30);
    o->setPlaceholderText(tx("Another password, that allows everything"));
    o->setAccessibleName(tx("Another password, that allows everything"));
    bv->addWidget(o);
    bv->addWidget(hint(tx("Readers are asked to keep to this; it can't be enforced.")));
    box->hide();
    d.v->addWidget(box);
    auto read = [&] {
        QString s;
        QColor c = t().text3;
        const QString x = a->text();
        if (!b->text().isEmpty() && x != b->text()) s = tx("The two are different."), c = t().warn;
        else if (!x.isEmpty() && x.size() < 8) s = tx("Short passwords can be guessed. Use at least 8 characters, better a few words."), c = t().warn;
        else if (!x.isEmpty()) s = tx("Good"), c = t().good;
        bool ok = !x.isEmpty() && x == b->text();
        if (limit->isChecked() && (o->text().isEmpty() || o->text() == x)) {
            ok = false;
            if (!x.isEmpty() && x == b->text()) s = tx("The other password has to be a different one."), c = t().text2;
        }
        note->setText(QString("<span style='color:%1'>%2</span>").arg(c.name(), s));
        d.ok->setEnabled(ok);
    };
    for (auto* e : {a, b, o}) QObject::connect(e, &QLineEdit::textChanged, &d, read);
    QObject::connect(limit, &QCheckBox::toggled, &d, [&](bool on) {
        box->setVisible(on);
        read();
        d.adjustSize();
    });
    read();
    if (d.exec() != QDialog::Accepted) return false;
    p->user = a->text();
    p->owner = limit->isChecked() ? o->text() : QString();
    p->permissions = -4;
    if (limit->isChecked()) {
        auto off = [&](int bit) { p->permissions &= ~(1 << (bit - 1)); };
        if (!print->isChecked()) off(3), off(12);
        if (!copy->isChecked()) off(5);
        if (!comment->isChecked()) off(6), off(9);
        if (!change->isChecked()) off(4), off(11);
    }
    return true;
}

bool askProperties(QWidget* w, const Doc& doc, const State& s, const QString& path, QMap<QByteArray, QString>* info, bool* remove) {
    Dialog d(w, tx("Properties"), {}, tx("Apply"), 460);
    auto* f = d.form();
    QHash<QByteArray, QLineEdit*> fields;
    for (auto& [key, name] : QVector<QPair<QByteArray, QString>>{{"Title", tx("Title")}, {"Author", tx("Author")}, {"Subject", tx("Subject")}, {"Keywords", tx("Keywords")}}) {
        auto* e = new QLineEdit(s.info.value(key));
        e->setMinimumHeight(30);
        f->addRow(dim(name), e);
        fields.insert(key, e);
    }
    auto row = [&](const QString& name, const QString& value) {
        if (value.isEmpty()) return;
        auto* l = theme::label({}, theme::Type::Body);
        l->setText(value.toHtmlEscaped());
        l->setWordWrap(true);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        f->addRow(dim(name), l);
    };
    const QSizeF page = s.pages.isEmpty() ? QSizeF() : s.pages[0].shown();
    row(tx("Pages"), QString::number(s.pages.size()) + "  ·  " + QString("%1 × %2 mm").arg(qRound(page.width() / 72 * 25.4)).arg(qRound(page.height() / 72 * 25.4)));
    if (!path.isEmpty()) row(tx("Size"), QLocale().formattedDataSize(QFileInfo(path).size()));
    row(tx("Made with"), s.info.value("Creator"));
    row(tx("Written by"), s.info.value("Producer"));
    for (auto& [key, name] : QVector<QPair<QByteArray, QString>>{{"CreationDate", tx("Made")}, {"ModDate", tx("Changed")}})
        if (const QDateTime when = dateOf(s.info.value(key)); when.isValid()) row(name, QLocale().toString(when, QLocale::ShortFormat));
    QStringList may;
    if (doc.file().encrypted()) may << (doc.file().encryption() == 5 ? tx("Password, AES-256") : tx("Password"));
    if (!doc.may(4) && !doc.may(6)) may << tx("can't be changed");
    if (!doc.may(5)) may << tx("text can't be copied");
    if (!doc.may(3)) may << tx("can't be printed");
    if (doc.isSigned) may << tx("digitally signed");
    row(tx("Protection"), may.join(", "));
    auto* del = new QCheckBox(tx("Remove all of this: title, author, programs, dates"));
    d.v->addWidget(del);
    QObject::connect(del, &QCheckBox::toggled, &d, [&](bool on) {
        for (auto* e : std::as_const(fields)) e->setEnabled(!on);
    });
    const bool can = doc.may(4);
    for (auto* e : std::as_const(fields)) e->setReadOnly(!can);
    del->setVisible(can);
    d.ok->setVisible(can);
    d.cancel->setText(can ? tx("Cancel") : tx("Close"));
    if (d.exec() != QDialog::Accepted) return false;
    *remove = del->isChecked();
    for (auto it = fields.begin(); it != fields.end(); ++it) info->insert(it.key(), it.value()->text().trimmed());
    return true;
}

int askSmaller(QWidget* w) {
    Dialog d(w, tx("A smaller copy"), tx("Saved beside the PDF; this one stays as it is."), tx("Save…"));
    auto* a = new QRadioButton(tx("Pictures stay as they are: only what isn't needed goes"));
    auto* b = new QRadioButton(tx("Pictures for printing (200 dots an inch)"));
    auto* c = new QRadioButton(tx("Pictures for the screen (120 dots an inch)"));
    auto* e = new QRadioButton(tx("As small as possible (72 dots an inch)"));
    c->setChecked(true);
    for (auto* r : {a, b, c, e}) d.v->addWidget(r);
    if (d.exec() != QDialog::Accepted) return 0;
    return a->isChecked() ? -1 : b->isChecked() ? 200 : c->isChecked() ? 120 : 72;
}

bool askLink(QWidget* w, int count, QString* target) {
    Dialog d(w, tx("Link"), {}, tx("OK"));
    auto* url = new QRadioButton(tx("To an address"));
    auto* page = new QRadioButton(tx("To a page"));
    auto* e = new QLineEdit;
    e->setPlaceholderText("https://");
    e->setMinimumHeight(30);
    auto* n = new QSpinBox;
    n->setRange(1, count);
    n->setMinimumHeight(30);
    const bool toPage = target->startsWith('#');
    (toPage ? page : url)->setChecked(true);
    if (toPage) n->setValue(target->mid(1).toInt() + 1);
    else e->setText(*target);
    d.v->addWidget(url);
    d.v->addWidget(e);
    d.v->addWidget(page);
    d.v->addWidget(n);
    auto read = [&] {
        e->setEnabled(url->isChecked());
        n->setEnabled(page->isChecked());
        d.ok->setEnabled(page->isChecked() || !e->text().trimmed().isEmpty());
    };
    QObject::connect(url, &QRadioButton::toggled, &d, read);
    QObject::connect(e, &QLineEdit::textChanged, &d, read);
    read();
    if (url->isChecked()) e->setFocus();
    if (d.exec() != QDialog::Accepted) return false;
    if (page->isChecked()) {
        *target = "#" + QString::number(n->value() - 1);
    } else {
        QString s = e->text().trimmed();
        if (s.contains('@') && !s.contains(':')) s = "mailto:" + s;
        else if (!s.contains(':')) s = "https://" + s;
        *target = s;
    }
    return true;
}

bool askPictures(QWidget* w, int count, const QString& suggestion, Pictures* p) {
    Dialog d(w, tx("Pages as pictures"), {}, tx("Save…"));
    auto* f = d.form();
    auto* kind = new QComboBox;
    kind->addItem("PNG", "png");
    kind->addItem("JPEG", "jpg");
    auto* dpi = new QSpinBox;
    dpi->setRange(36, 600);
    dpi->setValue(p->dpi);
    dpi->setSuffix(" " + tx("dots an inch"));
    auto* pages = pagesField(&d, count, suggestion, &p->pages);
    f->addRow(dim(tx("Kind")), kind);
    f->addRow(dim(tx("Sharpness")), dpi);
    f->addRow(dim(tx("Pages")), pages);
    if (d.exec() != QDialog::Accepted) return false;
    p->format = kind->currentData().toString();
    p->dpi = dpi->value();
    return true;
}

// ---------------------------------------------------------------- signing
namespace {
class SignPad : public QWidget {
public:
    QVector<QPolygonF> lines;
    std::function<void()> changed;
    QColor ink = QColor(20, 40, 120);
    SignPad() {
        setFixedHeight(170);
        setCursor(Qt::CrossCursor);
        setAttribute(Qt::WA_AcceptTouchEvents, false);
        setAccessibleName(tx("Draw your signature"));
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(t().border, 1));
        p.setBrush(Qt::white);
        p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 8, 8);
        p.setPen(QPen(QColor(200, 200, 205), 1, Qt::DashLine));
        p.drawLine(24, height() - 46, width() - 24, height() - 46);
        if (lines.isEmpty()) {
            p.setPen(QColor(150, 150, 155));
            p.drawText(rect().adjusted(0, 0, 0, -20), Qt::AlignCenter, tx("Sign here with the mouse, a pen or a finger"));
        }
        p.setPen(QPen(ink, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        for (const auto& l : std::as_const(lines)) p.drawPath(smooth(l));
    }
    void mousePressEvent(QMouseEvent* e) override {
        lines << QPolygonF{e->position()};
        update();
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (!(e->buttons() & Qt::LeftButton) || lines.isEmpty()) return;
        const QPointF d = e->position() - lines.last().last();
        if (d.manhattanLength() < 1.2) return;
        lines.last() << e->position();
        update();
    }
    void mouseReleaseEvent(QMouseEvent*) override {
        if (changed) changed();
    }
};

QString keptFile() { return AppCore::dataDir() + "/signature.json"; }
}  // namespace

QVector<Mark> keptSignature() {
    QByteArray b;
    if (!QFileInfo::exists(keptFile()) || !textio::readFile(keptFile(), &b, nullptr)) return {};
    QVector<Mark> out;
    for (const auto& v : QJsonDocument::fromJson(b).array()) {
        const QJsonObject o = v.toObject();
        Mark m;
        m.kind = o["kind"].toString() == "ink" ? Mark::Ink : o["kind"].toString() == "text" ? Mark::Text : Mark::Picture;
        m.color = QColor(o["color"].toString());
        m.width = o["width"].toDouble(1);
        m.text = o["text"].toString();
        m.font = o["font"].toString();
        m.size = qBound(4., o["size"].toDouble(30), 300.);
        m.image = QByteArray::fromBase64(o["image"].toString().toLatin1());
        const QJsonArray r = o["box"].toArray();
        if (r.size() == 4) m.box = QRectF(r[0].toDouble(), r[1].toDouble(), r[2].toDouble(), r[3].toDouble());
        for (const auto& l : o["lines"].toArray()) {
            QPolygonF p;
            const QJsonArray a = l.toArray();
            for (int i = 0; i + 1 < a.size(); i += 2) p << QPointF(a[i].toDouble(), a[i + 1].toDouble());
            if (!p.isEmpty()) m.lines << p;
        }
        if (m.kind == Mark::Ink ? m.lines.isEmpty() : m.box.isEmpty()) continue;
        out << m;
    }
    return out;
}

void forgetSignature() { QFile::remove(keptFile()); }

bool askSignature(QWidget* w, QVector<Mark>* out) {
    Dialog d(w, tx("Signature"), tx("It is put onto the page like a drawing. It is no digital signature, which proves who signed."), tx("Use"), 470);
    auto* tabs = new Segmented;
    tabs->addOption(tx("Draw"), "draw");
    tabs->addOption(tx("Type"), "type");
    tabs->addOption(tx("Picture"), "picture");
    tabs->setCurrent("draw");
    d.v->addWidget(tabs);
    auto* stack = new QStackedWidget;
    auto* pad = new SignPad;
    auto* dw = new QWidget;
    auto* dv = new QVBoxLayout(dw);
    dv->setContentsMargins(0, 0, 0, 0);
    dv->addWidget(pad);
    auto* dr = new QHBoxLayout;
    auto* color = new ColorButton(tx("Colour"), false);
    color->setColor(pad->ink);
    auto* clear = new QPushButton(tx("Clear"));
    dr->addWidget(color);
    dr->addStretch(1);
    dr->addWidget(clear);
    dv->addLayout(dr);
    stack->addWidget(dw);
    auto* tw = new QWidget;
    auto* tv = new QVBoxLayout(tw);
    tv->setContentsMargins(0, 0, 0, 0);
    auto* name = new QLineEdit;
    name->setPlaceholderText(tx("Your name"));
    name->setMinimumHeight(30);
    auto* fonts = new QListWidget;
    fonts->setFixedHeight(150);
    for (const char* f : {"Segoe Script", "Ink Free", "Gabriola", "Brush Script MT", "Lucida Handwriting", "Segoe Print"})
        if (QFontDatabase::hasFamily(f)) {
            auto* it = new QListWidgetItem(f, fonts);
            QFont q(f);
            q.setPixelSize(26);
            it->setFont(q);
            it->setData(Qt::UserRole, f);
            it->setSizeHint(QSize(100, 44));
        }
    fonts->setCurrentRow(0);
    tv->addWidget(name);
    tv->addWidget(fonts);
    stack->addWidget(tw);
    auto* pw = new QWidget;
    auto* pv = new QVBoxLayout(pw);
    pv->setContentsMargins(0, 0, 0, 0);
    auto* shown = new QLabel;
    shown->setFixedHeight(150);
    shown->setAlignment(Qt::AlignCenter);
    shown->setText(tx("A photo or scan of it, on white paper"));
    auto* choose = new QPushButton(tx("Choose a picture…"));
    auto* white = new QCheckBox(tx("Leave out the white paper"));
    white->setChecked(true);
    pv->addWidget(shown);
    pv->addWidget(choose);
    pv->addWidget(white);
    stack->addWidget(pw);
    d.v->addWidget(stack);
    auto* keep = new QCheckBox(tx("Remember it on this PC"));
    keep->setToolTip(tx("It is kept in Freepad's own folder, not encrypted."));
    d.v->addWidget(keep);
    QImage picture;
    auto clean = [&] {
        QImage img = picture.convertToFormat(QImage::Format_ARGB32);
        if (white->isChecked())
            for (int y = 0; y < img.height(); ++y) {
                QRgb* l = reinterpret_cast<QRgb*>(img.scanLine(y));
                for (int x = 0; x < img.width(); ++x) {
                    const int g = qGray(l[x]);
                    const int a = g > 215 ? 0 : g > 150 ? (215 - g) * 255 / 65 : 255;
                    l[x] = qRgba(qRed(l[x]), qGreen(l[x]), qBlue(l[x]), qMin(a, qAlpha(l[x])));
                }
            }
        return img;
    };
    auto read = [&] {
        for (int i = 0; i < fonts->count(); ++i) fonts->item(i)->setText(name->text().trimmed().isEmpty() ? tx("Your name") : name->text().trimmed());
        const QString c = tabs->current();
        d.ok->setEnabled(c == "draw" ? !pad->lines.isEmpty() : c == "type" ? !name->text().trimmed().isEmpty() : !picture.isNull());
    };
    pad->changed = read;
    QObject::connect(tabs, &Segmented::picked, &d, [&](const QString& id) {
        stack->setCurrentIndex(id == "draw" ? 0 : id == "type" ? 1 : 2);
        read();
    });
    QObject::connect(clear, &QPushButton::clicked, &d, [&] {
        pad->lines.clear();
        pad->update();
        read();
    });
    QObject::connect(color, &ColorButton::picked, &d, [&](const QColor& c) {
        pad->ink = c;
        pad->update();
    });
    QObject::connect(name, &QLineEdit::textChanged, &d, read);
    auto showPicture = [&] {
        if (!picture.isNull()) shown->setPixmap(QPixmap::fromImage(clean().scaled(420, 146, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    };
    QObject::connect(choose, &QPushButton::clicked, &d, [&] {
        const QString f = QFileDialog::getOpenFileName(&d, tx("Choose a picture…"), {}, "Pictures (*.png *.jpg *.jpeg *.bmp *.webp)");
        if (f.isEmpty()) return;
        QImageReader r(f);
        r.setAutoTransform(true);
        picture = r.read();
        if (picture.width() > 1600) picture = picture.scaledToWidth(1600, Qt::SmoothTransformation);
        showPicture();
        read();
    });
    QObject::connect(white, &QCheckBox::toggled, &d, showPicture);
    read();
    if (d.exec() != QDialog::Accepted) return false;
    out->clear();
    Mark m;
    m.made = QDateTime::currentDateTime();
    if (tabs->current() == "draw") {
        m.kind = Mark::Ink;
        m.color = pad->ink;
        m.lines = pad->lines;
        m.width = 2.6;
        // about as big as one signs
        const QRectF b = bounds(m);
        const double k = qMin(150 / qMax(1., b.width()), 60 / qMax(1., b.height()));
        m.width *= k;
        scaleTo(&m, b, QRectF(0, 0, b.width() * k, b.height() * k));
    } else if (tabs->current() == "type") {
        m.kind = Mark::Text;
        m.color = pad->ink;
        m.text = name->text().trimmed();
        m.font = fonts->currentItem() ? fonts->currentItem()->data(Qt::UserRole).toString() : "Segoe Script";
        m.size = 24;
        const double width = textWidth(m) + 4;
        m.box = QRectF(0, 0, width, textHeight(m, width));
    } else {
        m.kind = Mark::Picture;
        // only what there is of it
        QImage img = clean();
        QRect r;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                if (qAlpha(img.pixel(x, y)) > 30) r = r.united(QRect(x, y, 1, 1));
        if (!r.isEmpty()) img = img.copy(r.adjusted(-4, -4, 4, 4).intersected(img.rect()));
        m.image = Doc::pngOrJpeg(img);
        m.box = QRectF({0, 0}, QSizeF(img.size()).scaled(150, 60, Qt::KeepAspectRatio));
    }
    *out << m;
    if (keep->isChecked()) {
        QJsonArray a;
        for (const Mark& x : std::as_const(*out)) {
            QJsonArray lines;
            for (const auto& l : x.lines) {
                QJsonArray p;
                for (const QPointF& q : l) p << q.x() << q.y();
                lines << p;
            }
            a << QJsonObject{{"kind", x.kind == Mark::Ink ? "ink" : x.kind == Mark::Text ? "text" : "picture"}, {"color", x.color.name()}, {"width", x.width}, {"text", x.text}, {"font", x.font}, {"size", x.size},
                             {"image", QString::fromLatin1(x.image.toBase64())}, {"box", QJsonArray{x.box.x(), x.box.y(), x.box.width(), x.box.height()}}, {"lines", lines}};
        }
        QString err;
        textio::writeFile(keptFile(), QJsonDocument(a).toJson(QJsonDocument::Compact), &err);
    }
    return true;
}
}  // namespace pdf::dialogs

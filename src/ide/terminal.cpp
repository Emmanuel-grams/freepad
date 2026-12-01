#include "terminal.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileInfo>
#include <QInputMethodEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollBar>
#include <atomic>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../theme.h"
#include "tools.h"

using theme::t;

QString Terminal::shell;

// ---------------------------------------------------------------- pseudo console
#ifndef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
#define PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE 0x00020016
#endif

namespace {
using CreateFn = HRESULT(WINAPI*)(COORD, HANDLE, HANDLE, DWORD, void**);
using ResizeFn = HRESULT(WINAPI*)(void*, COORD);
using CloseFn = void(WINAPI*)(void*);

struct Api {
    CreateFn create = nullptr;
    ResizeFn resize = nullptr;
    CloseFn close = nullptr;
    Api() {
        const HMODULE k = GetModuleHandleW(L"kernel32.dll");
        create = reinterpret_cast<CreateFn>(reinterpret_cast<void*>(GetProcAddress(k, "CreatePseudoConsole")));
        resize = reinterpret_cast<ResizeFn>(reinterpret_cast<void*>(GetProcAddress(k, "ResizePseudoConsole")));
        close = reinterpret_cast<CloseFn>(reinterpret_cast<void*>(GetProcAddress(k, "ClosePseudoConsole")));
    }
};

const Api& api() {
    static const Api a;
    return a;
}
}  // namespace

struct Pty::Impl {
    void* pc = nullptr;
    HANDLE in = nullptr, out = nullptr, job = nullptr;
    PROCESS_INFORMATION pi{};
    std::thread reader, waiter;
    std::shared_ptr<QSemaphore> room = std::make_shared<QSemaphore>(16);  // don't read faster than the window can show
    std::shared_ptr<std::atomic_bool> stop = std::make_shared<std::atomic_bool>(false);
    bool running = false;
};

Pty::Pty(QObject* parent) : QObject(parent), d_(new Impl) {}

Pty::~Pty() {
    *d_->stop = true;
    d_->room->release(1000);
    kill();
    if (d_->pc) {
        // closing can wait for output to be read; the reader is still there for that
        void* pc = d_->pc;
        std::thread([pc] { api().close(pc); }).detach();
    }
    if (d_->waiter.joinable()) d_->waiter.join();
    if (d_->in) CloseHandle(d_->in);
    if (d_->reader.joinable()) d_->reader.detach();
    if (d_->pi.hProcess) CloseHandle(d_->pi.hProcess);
    if (d_->pi.hThread) CloseHandle(d_->pi.hThread);
    if (d_->job) CloseHandle(d_->job);
}

bool Pty::start(const QString& cmd, const QString& dir, int cols, int rows, QString* err, const QMap<QString, QString>& more) {
    if (!api().create) {
        *err = "This needs Windows 10 version 1809 or newer.";
        return false;
    }
    HANDLE inR = nullptr, outW = nullptr;
    if (!CreatePipe(&inR, &d_->in, nullptr, 0) || !CreatePipe(&d_->out, &outW, nullptr, 0)) {
        *err = "No pipe";
        return false;
    }
    const COORD size{SHORT(cols), SHORT(rows)};
    const HRESULT hr = api().create(size, inR, outW, 0, &d_->pc);
    CloseHandle(inR);
    CloseHandle(outW);
    if (FAILED(hr)) {
        *err = QString("Pseudo console error %1").arg(quint32(hr), 8, 16);
        return false;
    }
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;  // or it would inherit ours
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<char> list(bytes);
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(list.data());
    InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &bytes);
    UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, d_->pc, sizeof(void*), nullptr, nullptr);

    // our environment, plus what makes programs print UTF-8 and colours
    QMap<QString, QString> env;
    LPWCH block = GetEnvironmentStringsW();
    for (const wchar_t* p = block; *p; p += wcslen(p) + 1) {
        const QString s = QString::fromWCharArray(p);
        const qsizetype eq = s.indexOf('=', 1);
        if (eq > 0) env[s.left(eq)] = s.mid(eq + 1);
    }
    FreeEnvironmentStringsW(block);
    env["PYTHONUTF8"] = "1";
    env["PYTHONUNBUFFERED"] = "1";
    env["TERM"] = "xterm-256color";
    env["COLORTERM"] = "truecolor";
    env["TERM_PROGRAM"] = "Freepad";
    for (auto it = more.begin(); it != more.end(); ++it) env[it.key()] = it.value();
    std::wstring envBlock;
    for (auto it = env.begin(); it != env.end(); ++it) {
        envBlock += (it.key() + "=" + it.value()).toStdWString();
        envBlock.push_back(L'\0');
    }
    envBlock.push_back(L'\0');

    std::wstring line = cmd.toStdWString();
    const std::wstring wd = QDir::toNativeSeparators(dir).toStdWString();
    const BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED,
                                   envBlock.data(), wd.empty() ? nullptr : wd.c_str(), &si.StartupInfo, &d_->pi);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    if (!ok) {
        *err = QString("Couldn't start (error %1)").arg(GetLastError());
        return false;
    }
    // whatever it starts ends with it
    d_->job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
    lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(d_->job, JobObjectExtendedLimitInformation, &lim, sizeof(lim));
    AssignProcessToJobObject(d_->job, d_->pi.hProcess);
    ResumeThread(d_->pi.hThread);
    d_->running = true;

    QPointer<Pty> self(this);
    auto room = d_->room;
    auto stop = d_->stop;
    const HANDLE out = d_->out;
    d_->reader = std::thread([self, room, stop, out] {
        char buf[32768];
        DWORD n = 0;
        while (ReadFile(out, buf, sizeof(buf), &n, nullptr) && n) {
            if (*stop) continue;  // drain, so closing doesn't hang
            room->acquire();
            const QByteArray b(buf, int(n));
            QMetaObject::invokeMethod(qApp, [self, room, b] {
                room->release();
                if (self) emit self->data(b);
            }, Qt::QueuedConnection);
        }
        CloseHandle(out);
    });
    const HANDLE proc = d_->pi.hProcess;
    d_->waiter = std::thread([self, proc, stop] {
        WaitForSingleObject(proc, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(proc, &code);
        if (*stop) return;
        Sleep(120);  // let the last output through
        QMetaObject::invokeMethod(qApp, [self, code] {
            if (!self) return;
            self->d_->running = false;
            emit self->finished(int(code));
        }, Qt::QueuedConnection);
    });
    return true;
}

void Pty::write(const QByteArray& b) {
    if (!d_->in || !d_->running) return;
    DWORD n = 0;
    WriteFile(d_->in, b.constData(), DWORD(b.size()), &n, nullptr);
}

void Pty::resize(int cols, int rows) {
    if (d_->pc) api().resize(d_->pc, COORD{SHORT(cols), SHORT(rows)});
}

void Pty::kill() {
    if (d_->job) TerminateJobObject(d_->job, 1);
}

bool Pty::running() const { return d_->running; }
quint32 Pty::pid() const { return d_->pi.dwProcessId; }

// ---------------------------------------------------------------- widget
namespace {
int wide(char32_t c) {  // how many columns a character takes
    if (c < 0x1100) return 1;
    const bool w = (c <= 0x115f) || (c >= 0x2e80 && c <= 0xa4cf && c != 0x303f) || (c >= 0xac00 && c <= 0xd7a3) || (c >= 0xf900 && c <= 0xfaff) || (c >= 0xfe30 && c <= 0xfe6f) ||
                   (c >= 0xff00 && c <= 0xff60) || (c >= 0xffe0 && c <= 0xffe6) || (c >= 0x1f300 && c <= 0x1f64f) || (c >= 0x1f900 && c <= 0x1f9ff) || (c >= 0x20000 && c <= 0x3fffd);
    return w ? 2 : 1;
}

bool combining(char32_t c) { return (c >= 0x300 && c <= 0x36f) || (c >= 0xfe00 && c <= 0xfe0f) || c == 0x200d || c == 0x200b; }
}  // namespace

Terminal::Terminal(QWidget* parent) : QAbstractScrollArea(parent) {
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    viewport()->setMouseTracking(true);
    viewport()->setCursor(Qt::IBeamCursor);
    screen_.resize(rows_);
    for (auto& l : screen_) l.resize(cols_);
    blinkTimer_.setInterval(530);
    connect(&blinkTimer_, &QTimer::timeout, this, [this] {
        blink_ = !blink_;
        viewport()->update();
    });
    blinkTimer_.start();
    paintTimer_.setSingleShot(true);
    paintTimer_.setInterval(12);
    connect(&paintTimer_, &QTimer::timeout, this, [this] {
        updateScroll();
        viewport()->update();
    });
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int v) {
        stick_ = v >= verticalScrollBar()->maximum();
        viewport()->update();
    });
    connect(theme::notifier(), &theme::Notifier::changed, this, [this] { viewport()->update(); });
    applyLook();
}

Terminal::~Terminal() = default;

void Terminal::applyLook() {
    font_ = QFont(theme::monoFamily());
    font_.setPointSizeF(10);
    font_.setStyleHint(QFont::Monospace);
    const QFontMetricsF fm(font_);
    cw_ = fm.horizontalAdvance('M');
    ch_ = int(std::ceil(fm.height())) + 1;
    asc_ = int(std::ceil(fm.ascent()));
    fitGrid();
}

void Terminal::startShell(const QString& dir) {
    QString sh = shell;
    if (sh.isEmpty()) sh = tools::find("pwsh").isEmpty() ? QString("powershell.exe -NoLogo") : "\"" + tools::find("pwsh") + "\" -NoLogo";
    title_ = QFileInfo(sh.section(".exe", 0, 0).remove('"')).fileName();
    if (title_.compare("pwsh", Qt::CaseInsensitive) == 0 || title_.compare("powershell", Qt::CaseInsensitive) == 0) title_ = "PowerShell";
    dir_ = dir;
    fitGrid();
    pty_ = std::make_unique<Pty>();
    connect(pty_.get(), &Pty::data, this, &Terminal::feed);
    connect(pty_.get(), &Pty::finished, this, &Terminal::ended);
    QString err;
    if (!pty_->start(sh, dir, cols_, rows_, &err)) feed(("\x1b[31m" + err + "\x1b[0m\r\n").toUtf8());
    emit titleChanged();
}

void Terminal::run(const QString& command, const QString& dir, const QString& title, const QMap<QString, QString>& env, const QString& shown) {
    isRun_ = true;
    title_ = title;
    dir_ = dir;
    clearAll();
    fitGrid();
    const QColor dim = t().text3;
    feed(QString("\x1b[38;2;%1;%2;%3m> %4\x1b[0m\r\n").arg(dim.red()).arg(dim.green()).arg(dim.blue()).arg(shown.isEmpty() ? command : shown).toUtf8());
    pty_ = std::make_unique<Pty>();
    connect(pty_.get(), &Pty::data, this, &Terminal::feed);
    connect(pty_.get(), &Pty::finished, this, &Terminal::ended);
    clock_.start();
    QString err;
    // UTF-8 for programs that write bytes as they are
    const QString line = "cmd.exe /d /s /c \"chcp 65001>nul & " + command + "\"";
    if (!pty_->start(line, dir, cols_, rows_, &err, env)) {
        feed(("\x1b[31m" + err + "\x1b[0m\r\n").toUtf8());
        pty_.reset();
    }
    emit titleChanged();
}

void Terminal::ended(int code) {
    exit_ = code;
    if (isRun_) {
        const QColor c = code == 0 ? t().good : t().bad;
        QString secs = QString::number(clock_.elapsed() / 1000.0, 'f', 2);
        feed(QString("%1\x1b[38;2;%2;%3;%4m%5\x1b[0m\r\n").arg(cx_ > 0 ? "\r\n" : "").arg(c.red()).arg(c.green()).arg(c.blue())
                 .arg(code == 0 ? QString("Finished in %1 s").arg(secs) : QString("Ended with code %1 after %2 s").arg(code).arg(secs)).toUtf8());
    } else {
        feed("\r\n\x1b[90mThe shell has ended. Press Enter to start it again.\x1b[0m\r\n");
    }
    emit titleChanged();
    emit finished(code);
}

void Terminal::sendText(const QString& s) {
    if (pty_) pty_->write(s.toUtf8());
}

void Terminal::stop() {
    if (pty_) pty_->kill();
}

bool Terminal::running() const { return pty_ && pty_->running(); }

void Terminal::clearAll() {
    history_.clear();
    for (auto& l : screen_) l.fill(Cell());
    cx_ = cy_ = 0;
    pen_ = Cell();
    selA_ = selB_ = QPoint(-1, -1);
    updateScroll();
    viewport()->update();
}

// ---- screen
Terminal::Cell Terminal::blank() const {
    Cell c;
    c.bg = pen_.bg;
    return c;
}

void Terminal::scrollUp(int top, int bottom, int n) {
    n = qMin(n, bottom - top + 1);
    for (int i = 0; i < n; ++i) {
        if (top == 0 && !alt_) {
            history_.push_back(screen_[0]);
            if (history_.size() > 8000) {
                history_.pop_front();
                if (selA_.y() >= 0) {
                    selA_.ry()--;
                    selB_.ry()--;
                }
            }
        }
        screen_.removeAt(top);
        screen_.insert(bottom, Line(cols_, blank()));
    }
}

void Terminal::scrollDown(int top, int bottom, int n) {
    n = qMin(n, bottom - top + 1);
    for (int i = 0; i < n; ++i) {
        screen_.removeAt(bottom);
        screen_.insert(top, Line(cols_, blank()));
    }
}

void Terminal::newLine() {
    if (cy_ == bottom_) scrollUp(top_, bottom_, 1);
    else if (cy_ < rows_ - 1) ++cy_;
}

void Terminal::eraseCells(int row, int from, int to) {
    if (row < 0 || row >= rows_) return;
    for (int x = qMax(0, from); x <= qMin(cols_ - 1, to); ++x) screen_[row][x] = blank();
}

void Terminal::put(char32_t c) {
    if (combining(c)) return;
    const int w = wide(c);
    if (wrapNext_ || cx_ + w > cols_) {
        if (autoWrap_) {
            cx_ = 0;
            newLine();
        } else {
            cx_ = cols_ - w;
        }
        wrapNext_ = false;
    }
    Cell cell = pen_;
    cell.ch = c;
    if (w == 2) cell.flags |= 64;
    screen_[cy_][cx_] = cell;
    if (w == 2 && cx_ + 1 < cols_) {
        Cell h = pen_;
        h.ch = 0;
        h.flags |= 128;
        screen_[cy_][cx_ + 1] = h;
    }
    cx_ += w;
    if (cx_ >= cols_) {
        cx_ = cols_ - 1;
        wrapNext_ = true;
    }
}

void Terminal::control(char32_t c) {
    switch (c) {
    case '\r':
        cx_ = 0;
        wrapNext_ = false;
        break;
    case '\n':
    case 0x0b:
    case 0x0c:
        newLine();
        wrapNext_ = false;
        break;
    case '\b':
        if (cx_ > 0) --cx_;
        wrapNext_ = false;
        break;
    case '\t': cx_ = qMin(cols_ - 1, (cx_ / 8 + 1) * 8); break;
    default: break;
    }
}

int Terminal::param(int i, int def) const {
    const QStringList l = QString(params_).remove('?').remove('>').split(';');
    if (i >= l.size() || l[i].isEmpty()) return def;
    const int v = l[i].section(':', 0, 0).toInt();
    return v == 0 && def > 0 ? def : v;
}

void Terminal::sgr() {
    QStringList l = params_.split(QRegularExpression("[;:]"));
    for (int i = 0; i < l.size(); ++i) {
        const int n = l[i].toInt();
        auto ext = [&](quint32& target) {
            const int kind = l.value(i + 1).toInt();
            if (kind == 5) {
                target = 1u << 24 | quint32(l.value(i + 2).toInt() & 255);
                i += 2;
            } else if (kind == 2) {
                target = 2u << 24 | quint32(l.value(i + 2).toInt() & 255) << 16 | quint32(l.value(i + 3).toInt() & 255) << 8 | quint32(l.value(i + 4).toInt() & 255);
                i += 4;
            }
        };
        if (n == 0) pen_ = Cell();
        else if (n == 1) pen_.flags |= 1;
        else if (n == 2) pen_.flags |= 16;
        else if (n == 3) pen_.flags |= 2;
        else if (n == 4) pen_.flags |= 4;
        else if (n == 7) pen_.flags |= 8;
        else if (n == 9) pen_.flags |= 32;
        else if (n == 22) pen_.flags &= ~(1 | 16);
        else if (n == 23) pen_.flags &= ~2;
        else if (n == 24) pen_.flags &= ~4;
        else if (n == 27) pen_.flags &= ~8;
        else if (n == 29) pen_.flags &= ~32;
        else if (n >= 30 && n <= 37) pen_.fg = 1u << 24 | quint32(n - 30);
        else if (n == 38) ext(pen_.fg);
        else if (n == 39) pen_.fg = 0;
        else if (n >= 40 && n <= 47) pen_.bg = 1u << 24 | quint32(n - 40);
        else if (n == 48) ext(pen_.bg);
        else if (n == 49) pen_.bg = 0;
        else if (n >= 90 && n <= 97) pen_.fg = 1u << 24 | quint32(n - 90 + 8);
        else if (n >= 100 && n <= 107) pen_.bg = 1u << 24 | quint32(n - 100 + 8);
    }
}

void Terminal::csi(QChar f) {
    const bool priv = params_.startsWith('?');
    switch (f.unicode()) {
    case 'A': cy_ = qMax(cy_ >= top_ ? top_ : 0, cy_ - param(0, 1)); break;
    case 'B': case 'e': cy_ = qMin(cy_ <= bottom_ ? bottom_ : rows_ - 1, cy_ + param(0, 1)); break;
    case 'C': case 'a': cx_ = qMin(cols_ - 1, cx_ + param(0, 1)); break;
    case 'D': cx_ = qMax(0, cx_ - param(0, 1)); break;
    case 'E': cy_ = qMin(rows_ - 1, cy_ + param(0, 1)); cx_ = 0; break;
    case 'F': cy_ = qMax(0, cy_ - param(0, 1)); cx_ = 0; break;
    case 'G': case '`': cx_ = qBound(0, param(0, 1) - 1, cols_ - 1); break;
    case 'H': case 'f':
        cy_ = qBound(0, param(0, 1) - 1, rows_ - 1);
        cx_ = qBound(0, param(1, 1) - 1, cols_ - 1);
        break;
    case 'd': cy_ = qBound(0, param(0, 1) - 1, rows_ - 1); break;
    case 'J': {
        const int m = param(0, 0);
        if (m == 0) {
            eraseCells(cy_, cx_, cols_ - 1);
            for (int r = cy_ + 1; r < rows_; ++r) eraseCells(r, 0, cols_ - 1);
        } else if (m == 1) {
            for (int r = 0; r < cy_; ++r) eraseCells(r, 0, cols_ - 1);
            eraseCells(cy_, 0, cx_);
        } else {
            for (int r = 0; r < rows_; ++r) eraseCells(r, 0, cols_ - 1);
            if (m == 3) history_.clear();
        }
        break;
    }
    case 'K': {
        const int m = param(0, 0);
        eraseCells(cy_, m == 0 ? cx_ : 0, m == 1 ? cx_ : cols_ - 1);
        break;
    }
    case 'L': if (cy_ >= top_ && cy_ <= bottom_) scrollDown(cy_, bottom_, param(0, 1)); break;
    case 'M':
        if (cy_ >= top_ && cy_ <= bottom_) {
            const int n = qMin(param(0, 1), bottom_ - cy_ + 1);
            for (int i = 0; i < n; ++i) {
                screen_.removeAt(cy_);
                screen_.insert(bottom_, Line(cols_, blank()));
            }
        }
        break;
    case 'P': {
        const int n = qMin(param(0, 1), cols_ - cx_);
        screen_[cy_].remove(cx_, n);
        screen_[cy_].insert(cols_ - n, n, blank());
        break;
    }
    case '@': {
        const int n = qMin(param(0, 1), cols_ - cx_);
        screen_[cy_].insert(cx_, n, blank());
        screen_[cy_].resize(cols_);
        break;
    }
    case 'X': eraseCells(cy_, cx_, cx_ + param(0, 1) - 1); break;
    case 'S': if (!priv) scrollUp(top_, bottom_, param(0, 1)); break;
    case 'T': scrollDown(top_, bottom_, param(0, 1)); break;
    case 'm': if (!params_.startsWith('>')) sgr(); break;
    case 'r':
        if (!priv) {
            top_ = qBound(0, param(0, 1) - 1, rows_ - 1);
            bottom_ = qBound(top_, param(1, rows_) - 1, rows_ - 1);
            cx_ = cy_ = 0;
        }
        break;
    case 's': sx_ = cx_; sy_ = cy_; break;
    case 'u': cx_ = qMin(sx_, cols_ - 1); cy_ = qMin(sy_, rows_ - 1); break;
    case 'n':
        if (pty_ && param(0, 0) == 6) pty_->write(QString("\x1b[%1;%2R").arg(cy_ + 1).arg(cx_ + 1).toLatin1());
        else if (pty_ && param(0, 0) == 5) pty_->write("\x1b[0n");
        break;
    case 'c': if (pty_ && !priv && !params_.startsWith('>')) pty_->write("\x1b[?62;22c"); break;
    case 'h':
    case 'l': {
        const bool on = f == 'h';
        if (!priv) break;
        for (const QString& s : QString(params_).remove('?').split(';')) switch (s.toInt()) {
            case 1: appKeys_ = on; break;
            case 7: autoWrap_ = on; break;
            case 25: cursorOn_ = on; break;
            case 2004: bracketed_ = on; break;
            case 47:
            case 1047:
            case 1049:
                if (on == alt_) break;
                alt_ = on;
                if (on) {
                    saved_ = screen_;
                    sx_ = cx_;
                    sy_ = cy_;
                    for (auto& l : screen_) l.fill(Cell());
                } else {
                    screen_ = saved_;
                    screen_.resize(rows_);
                    for (auto& l : screen_) l.resize(cols_);
                    cx_ = qMin(sx_, cols_ - 1);
                    cy_ = qMin(sy_, rows_ - 1);
                }
                top_ = 0;
                bottom_ = rows_ - 1;
                break;
            default: break;
            }
        break;
    }
    default: break;
    }
    if (f != 'm') wrapNext_ = false;
}

void Terminal::osc() {
    const int semi = int(params_.indexOf(';'));
    const int n = params_.left(semi).toInt();
    if ((n == 0 || n == 2) && semi > 0 && !isRun_) {
        // a path as a title says little; the shell's name does
        const QString s = params_.mid(semi + 1).trimmed();
        if (!s.isEmpty() && !s.contains(":\\") && s.size() < 60) {
            title_ = s;
            emit titleChanged();
        }
    }
}

void Terminal::feed(const QByteArray& d) {
    const QString s = dec_.decode(d);
    for (QChar q : s) {
        char32_t c = q.unicode();
        if (q.isHighSurrogate()) {
            high_ = q.unicode();
            continue;
        }
        if (q.isLowSurrogate() && high_) {
            c = QChar::surrogateToUcs4(high_, q.unicode());
            high_ = 0;
        }
        switch (state_) {
        case Ground:
            if (c == 0x1b) state_ = Esc;
            else if (c < 0x20) control(c);
            else if (c != 0x7f) put(c);
            break;
        case Esc:
            params_.clear();
            state_ = Ground;
            if (c == '[') state_ = Csi;
            else if (c == ']') state_ = Osc;
            else if (c == 'P' || c == 'X' || c == '^' || c == '_') state_ = Skip;
            else if (c == '(' || c == ')' || c == '*' || c == '+' || c == '#' || c == '%') state_ = Charset;
            else if (c == '7') { sx_ = cx_; sy_ = cy_; }
            else if (c == '8') { cx_ = qMin(sx_, cols_ - 1); cy_ = qMin(sy_, rows_ - 1); }
            else if (c == 'D') newLine();
            else if (c == 'E') { cx_ = 0; newLine(); }
            else if (c == 'M') { if (cy_ == top_) scrollDown(top_, bottom_, 1); else if (cy_ > 0) --cy_; }
            else if (c == 'c') { pen_ = Cell(); for (auto& l : screen_) l.fill(Cell()); cx_ = cy_ = 0; top_ = 0; bottom_ = rows_ - 1; }
            break;
        case Charset: state_ = Ground; break;
        case Csi:
            if (c >= 0x40 && c <= 0x7e) {
                csi(QChar(char16_t(c)));
                state_ = Ground;
            } else if (c == 0x1b) {
                state_ = Esc;
            } else if (c < 0x20) {
                control(c);
            } else if (params_.size() < 200) {
                params_ += QChar(char16_t(c));
            }
            break;
        case Osc:
            if (c == 0x07) {
                osc();
                state_ = Ground;
            } else if (c == 0x1b) {
                state_ = OscEsc;
            } else if (params_.size() < 4000) {
                params_ += q;
            }
            break;
        case OscEsc:
            osc();
            state_ = c == '\\' ? Ground : c == 0x1b ? Esc : Ground;
            break;
        case Skip:
            if (c == 0x07) state_ = Ground;
            else if (c == 0x1b) state_ = OscEsc, params_.clear();
            break;
        }
    }
    blink_ = true;
    if (!paintTimer_.isActive()) paintTimer_.start();
}

// ---- geometry
void Terminal::fitGrid() {
    const int cols = qMax(8, int((viewport()->width() - 16) / cw_)), rows = qMax(2, (viewport()->height() - 8) / ch_);
    if (cols == cols_ && rows == rows_) return;
    // keep the cursor's line: lines above go to the history, or come back from it
    while (screen_.size() > rows) {
        if (cy_ < rows && screen_.size() - 1 > cy_) screen_.removeLast();
        else {
            if (!alt_) history_.push_back(screen_.first());
            screen_.removeFirst();
            --cy_;
        }
    }
    while (screen_.size() < rows) screen_.append(Line(cols));
    for (auto& l : screen_) l.resize(cols);
    cols_ = cols;
    rows_ = rows;
    cx_ = qBound(0, cx_, cols_ - 1);
    cy_ = qBound(0, cy_, rows_ - 1);
    top_ = 0;
    bottom_ = rows_ - 1;
    if (pty_) pty_->resize(cols_, rows_);
    updateScroll();
}

void Terminal::resizeEvent(QResizeEvent*) { fitGrid(); }

void Terminal::updateScroll() {
    auto* sb = verticalScrollBar();
    sb->setPageStep(rows_);
    sb->setRange(0, int(history_.size()));
    if (stick_) sb->setValue(sb->maximum());
}

const Terminal::Line& Terminal::lineAt(int abs) const {
    static const Line none;
    if (abs < 0 || abs >= totalLines()) return none;
    return abs < int(history_.size()) ? history_[size_t(abs)] : screen_[abs - int(history_.size())];
}

QColor Terminal::color(quint32 c, bool fg) const {
    if (c == 0) return fg ? t().text : t().editor;
    if (c >> 24 == 2) return QColor(int(c >> 16 & 255), int(c >> 8 & 255), int(c & 255));
    static const char* dark[] = {"#3a3a42", "#ff6b5e", "#6ccf95", "#f0b95c", "#6aa8ff", "#c792ea", "#5ac8d8", "#c8c8d0",
                                 "#74747e", "#ff8a80", "#8fe0b0", "#ffd080", "#8fc0ff", "#dab0f5", "#8fe0ea", "#f4f4f6"};
    static const char* light[] = {"#1d1d22", "#c0281c", "#1f7a48", "#9a6200", "#1a5fc0", "#7a3fb8", "#0f7b8a", "#6a6a74",
                                  "#85858f", "#d8432f", "#2a945a", "#b87700", "#2f78dc", "#9455d6", "#1a94a4", "#2a2a30"};
    const int i = int(c & 255);
    if (i < 16) return QColor(QLatin1String((t().dark ? dark : light)[i]));
    if (i < 232) {
        const int k = i - 16, r = k / 36, g = k / 6 % 6, b = k % 6;
        auto v = [](int x) { return x ? 55 + x * 40 : 0; };
        return QColor(v(r), v(g), v(b));
    }
    const int v = 8 + (i - 232) * 10;
    return QColor(v, v, v);
}

void Terminal::paintEvent(QPaintEvent*) {
    QPainter p(viewport());
    p.fillRect(viewport()->rect(), t().editor);
    const int first = verticalScrollBar()->value();
    QColor sel = t().accent;
    sel.setAlpha(90);
    QPoint a = selA_, b = selB_;
    if (b.y() < a.y() || (b.y() == a.y() && b.x() < a.x())) std::swap(a, b);
    QString lf;
    int ll, lc, lfrom = -1, lto = -1;
    const bool link = hoverLink_.y() >= 0 && linkAt(hoverLink_, &lf, &ll, &lc, &lfrom, &lto);
    for (int r = 0; r <= rows_; ++r) {
        const int abs = first + r;
        const Line& l = lineAt(abs);
        const int y = 4 + r * ch_;
        int x = 0;
        while (x < l.size()) {
            // a run of cells that look the same
            const Cell& c = l[x];
            int e = x;
            QString text;
            while (e < l.size() && l[e].fg == c.fg && l[e].bg == c.bg && (l[e].flags & 63) == (c.flags & 63) && !(l[e].flags & 64) && !(l[e].flags & 128) && l[e].ch < 0x250) text += QChar(char16_t(l[e++].ch));
            if (e == x) {
                if (!(c.flags & 128)) text = QString::fromUcs4(&c.ch, 1);
                e = x + (c.flags & 64 ? 2 : 1);
            }
            QColor fg = color(c.fg, true), bg = color(c.bg, false);
            if (c.flags & 1 && c.fg >> 24 == 1 && (c.fg & 255) < 8) fg = color(1u << 24 | ((c.fg & 255) + 8), true);
            if (c.flags & 8) std::swap(fg, bg);
            if (c.flags & 16) fg.setAlpha(150);
            const QRectF box(8 + x * cw_, y, (e - x) * cw_, ch_);
            if (c.bg || c.flags & 8) p.fillRect(box, bg);
            if (!text.trimmed().isEmpty()) {
                QFont f = font_;
                f.setBold(c.flags & 1);
                f.setItalic(c.flags & 2);
                f.setUnderline(c.flags & 4);
                f.setStrikeOut(c.flags & 32);
                p.setFont(f);
                p.setPen(fg);
                p.drawText(QPointF(box.x(), y + asc_), text);
            }
            x = e;
        }
        if (a.y() >= 0 && abs >= a.y() && abs <= b.y() && a != b) {
            const int from = abs == a.y() ? a.x() : 0, to = abs == b.y() ? b.x() : cols_;
            p.fillRect(QRectF(8 + from * cw_, y, (to - from) * cw_, ch_), sel);
        }
        if (link && abs == hoverLink_.y()) {
            p.setPen(t().info);
            p.drawLine(QPointF(8 + lfrom * cw_, y + asc_ + 2), QPointF(8 + lto * cw_, y + asc_ + 2));
        }
    }
    if (cursorOn_ && running()) {
        const int r = int(history_.size()) + cy_ - first;
        const QRectF box(8 + cx_ * cw_, 4 + r * ch_, cw_, ch_);
        if (hasFocus() && blink_) p.fillRect(QRectF(box.x(), box.y(), 2, ch_), t().accent);
        else if (!hasFocus()) {
            p.setPen(t().text3);
            p.drawRect(box.adjusted(0, 0, -1, -1));
        }
    }
}

// ---- selection and links
QPoint Terminal::cellAt(QPoint p) const {
    return QPoint(qBound(0, int((p.x() - 8) / cw_ + .4), cols_), qBound(0, verticalScrollBar()->value() + (p.y() - 4) / ch_, totalLines() - 1));
}

QString Terminal::lineText(int abs) const {
    QString s;
    for (auto& c : lineAt(abs))
        if (!(c.flags & 128)) s += QString::fromUcs4(&c.ch, 1);
    return s;
}

QString Terminal::screenText() const {
    QStringList l;
    for (int i = 0; i < totalLines(); ++i) {
        QString s = lineText(i);
        while (s.endsWith(' ')) s.chop(1);
        l << s;
    }
    while (!l.isEmpty() && l.last().isEmpty()) l.removeLast();
    return l.join('\n');
}

int Terminal::textCursorPosition() const {
    int at = 0;
    const int row = int(history_.size()) + cy_;
    for (int i = 0; i < row; ++i) {
        QString s = lineText(i);
        while (s.endsWith(' ')) s.chop(1);
        at += int(s.size()) + 1;
    }
    return at + cx_;
}

QString Terminal::selectedText() const {
    QPoint a = selA_, b = selB_;
    if (a.y() < 0 || a == b) return {};
    if (b.y() < a.y() || (b.y() == a.y() && b.x() < a.x())) std::swap(a, b);
    QStringList out;
    for (int y = a.y(); y <= b.y(); ++y) {
        const Line& l = lineAt(y);
        QString s;
        for (int x = y == a.y() ? a.x() : 0; x < qMin(int(l.size()), y == b.y() ? b.x() : cols_); ++x)
            if (!(l[x].flags & 128)) s += QString::fromUcs4(&l[x].ch, 1);
        while (s.endsWith(' ')) s.chop(1);
        out << s;
    }
    return out.join('\n');
}

void Terminal::copy() {
    const QString s = selectedText();
    if (!s.isEmpty()) QApplication::clipboard()->setText(s);
}

void Terminal::paste() {
    QString s = QApplication::clipboard()->text();
    s.replace("\r\n", "\r");
    s.replace('\n', '\r');
    sendText(bracketed_ ? "\x1b[200~" + s + "\x1b[201~" : s);
}

bool Terminal::linkAt(QPoint cell, QString* file, int* line, int* col, int* from, int* to) const {
    static const QRegularExpression py(R"re(File "([^"]+)", line (\d+))re"),
        gcc(R"re(((?:[A-Za-z]:)?[^\s:"'()<>|*?]+\.[A-Za-z0-9_+]+)[:(](\d+)(?:[:,](\d+))?)re");
    const QString s = lineText(cell.y());
    for (auto* re : {&py, &gcc}) {
        auto it = re->globalMatch(s);
        while (it.hasNext()) {
            const auto m = it.next();
            if (cell.x() < m.capturedStart() || cell.x() > m.capturedEnd()) continue;
            QString f = m.captured(1);
            if (QFileInfo(f).isRelative()) f = dir_ + "/" + f;
            if (!QFileInfo::exists(f)) continue;
            *file = f;
            *line = qMax(1, m.captured(2).toInt());
            *col = qMax(1, m.captured(3).toInt());
            if (from) *from = int(m.capturedStart());
            if (to) *to = int(m.capturedEnd());
            return true;
        }
    }
    return false;
}

void Terminal::mousePressEvent(QMouseEvent* e) {
    setFocus();
    if (e->button() == Qt::LeftButton) {
        QString f;
        int l, c;
        if (linkAt(QPoint(int((e->position().x() - 8) / cw_), cellAt(e->position().toPoint()).y()), &f, &l, &c) && !(e->modifiers() & Qt::ShiftModifier)) {
            emit linkClicked(f, l, c);
            return;
        }
        selA_ = selB_ = cellAt(e->position().toPoint());
        selecting_ = true;
        viewport()->update();
    } else if (e->button() == Qt::MiddleButton) {
        paste();
    }
}

void Terminal::mouseMoveEvent(QMouseEvent* e) {
    if (selecting_) {
        selB_ = cellAt(e->position().toPoint());
        viewport()->update();
        return;
    }
    const QPoint cell(int((e->position().x() - 8) / cw_), cellAt(e->position().toPoint()).y());
    QString f;
    int l, c;
    const bool on = linkAt(cell, &f, &l, &c);
    const QPoint now = on ? cell : QPoint(-1, -1);
    if (now != hoverLink_) {
        hoverLink_ = now;
        viewport()->setCursor(on ? Qt::PointingHandCursor : Qt::IBeamCursor);
        viewport()->update();
    }
}

void Terminal::mouseReleaseEvent(QMouseEvent*) { selecting_ = false; }

void Terminal::mouseDoubleClickEvent(QMouseEvent* e) {
    const QPoint c = cellAt(e->position().toPoint());
    const QString s = lineText(c.y());
    auto word = [&](int i) { return i >= 0 && i < s.size() && (s[i].isLetterOrNumber() || QStringView(u"_-./\\:~").contains(s[i])); };
    int a = qMin(c.x(), int(s.size()) - 1), b = a;
    if (!word(a)) return;
    while (word(a - 1)) --a;
    while (word(b)) ++b;
    selA_ = QPoint(a, c.y());
    selB_ = QPoint(b, c.y());
    viewport()->update();
}

void Terminal::contextMenuEvent(QContextMenuEvent* e) {
    QMenu m(this);
    m.addAction("Copy", this, &Terminal::copy)->setEnabled(!selectedText().isEmpty());
    m.addAction("Paste", this, &Terminal::paste);
    m.addSeparator();
    m.addAction("Clear", this, [this] {
        if (isRun_ && !running()) return clearAll();
        history_.clear();
        sendText("\x0c");
        updateScroll();
    });
    if (running()) m.addAction("Stop", this, &Terminal::stop);
    m.exec(e->globalPos());
}

// ---- keys
bool Terminal::event(QEvent* e) {
    if (e->type() == QEvent::ShortcutOverride && running()) {
        auto* k = static_cast<QKeyEvent*>(e);
        const auto mod = k->modifiers() & ~Qt::KeypadModifier;
        const bool fkey = k->key() >= Qt::Key_F1 && k->key() <= Qt::Key_F35;
        // what programs in a terminal need; the window keeps its Ctrl+Shift shortcuts and F keys
        if (!fkey && (mod == Qt::NoModifier || mod == Qt::ShiftModifier || (mod == Qt::ControlModifier && k->key() >= Qt::Key_A && k->key() <= Qt::Key_Z) ||
                      (mod == Qt::ControlModifier && (k->key() == Qt::Key_Left || k->key() == Qt::Key_Right || k->key() == Qt::Key_Space)))) {
            e->accept();
            return true;
        }
    }
    return QAbstractScrollArea::event(e);
}

void Terminal::keyPressEvent(QKeyEvent* e) {
    const auto mod = e->modifiers() & ~Qt::KeypadModifier;
    const bool ctrl = mod & Qt::ControlModifier, shift = mod & Qt::ShiftModifier, alt = mod & Qt::AltModifier;
    if (ctrl && e->key() == Qt::Key_C && (shift || !selectedText().isEmpty())) {
        copy();
        selA_ = selB_ = QPoint(-1, -1);
        viewport()->update();
        return;
    }
    if (ctrl && e->key() == Qt::Key_V) return paste();
    if (shift && e->key() == Qt::Key_Insert) return paste();
    if (shift && e->key() == Qt::Key_PageUp) return verticalScrollBar()->setValue(verticalScrollBar()->value() - rows_ + 1);
    if (shift && e->key() == Qt::Key_PageDown) return verticalScrollBar()->setValue(verticalScrollBar()->value() + rows_ - 1);
    if (!running()) {
        if (!isRun_ && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)) startShell(dir_);
        return QAbstractScrollArea::keyPressEvent(e);
    }
    stick_ = true;
    updateScroll();
    const int m = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0);
    auto arrow = [&](char c) { return m > 1 ? QString("\x1b[1;%1%2").arg(m).arg(QChar(c)) : QString(appKeys_ ? "\x1bO" : "\x1b[") + QChar(c); };
    auto tilde = [&](int n) { return m > 1 ? QString("\x1b[%1;%2~").arg(n).arg(m) : QString("\x1b[%1~").arg(n); };
    QString s;
    switch (e->key()) {
    case Qt::Key_Up: s = arrow('A'); break;
    case Qt::Key_Down: s = arrow('B'); break;
    case Qt::Key_Right: s = arrow('C'); break;
    case Qt::Key_Left: s = arrow('D'); break;
    case Qt::Key_Home: s = arrow('H'); break;
    case Qt::Key_End: s = arrow('F'); break;
    case Qt::Key_Insert: s = tilde(2); break;
    case Qt::Key_Delete: s = tilde(3); break;
    case Qt::Key_PageUp: s = tilde(5); break;
    case Qt::Key_PageDown: s = tilde(6); break;
    case Qt::Key_Backspace: s = ctrl ? "\x08" : "\x7f"; break;
    case Qt::Key_Tab: s = "\t"; break;
    case Qt::Key_Backtab: s = "\x1b[Z"; break;
    case Qt::Key_Return:
    case Qt::Key_Enter: s = "\r"; break;
    case Qt::Key_Escape: s = "\x1b"; break;
    default:
        if (ctrl && !alt && e->key() >= Qt::Key_A && e->key() <= Qt::Key_Z) s = QString(QChar(e->key() - Qt::Key_A + 1));
        else if (ctrl && e->key() == Qt::Key_Space) s = QString(QChar(0));
        else s = e->text();
    }
    if (alt && !ctrl && s.size() == 1) s.prepend('\x1b');
    if (s.isEmpty()) return QAbstractScrollArea::keyPressEvent(e);
    selA_ = selB_ = QPoint(-1, -1);
    sendText(s);
}

void Terminal::inputMethodEvent(QInputMethodEvent* e) {
    if (!e->commitString().isEmpty()) sendText(e->commitString());
    e->accept();
}

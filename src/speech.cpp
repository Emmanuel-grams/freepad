#include "speech.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <initguid.h>
#include <sapi.h>

#include "access.h"

namespace {
// the few SAPI identifiers that are needed, so that nothing has to be linked for them
const CLSID CLSID_Voice = {0x96749377, 0x3391, 0x11D2, {0x9E, 0xE3, 0x00, 0xC0, 0x4F, 0x79, 0x73, 0x96}};
const IID IID_Voice = {0x6C44DF74, 0x72B9, 0x4992, {0xA1, 0xEC, 0xEF, 0x99, 0x6E, 0x04, 0x22, 0xD4}};
const CLSID CLSID_Category = {0xA910187F, 0x0C7A, 0x45AC, {0x92, 0xCC, 0x59, 0xED, 0xAF, 0xB7, 0x7B, 0x53}};
const IID IID_Category = {0x2D3D3845, 0x39AF, 0x4850, {0xBB, 0xF9, 0x40, 0xB4, 0x97, 0x80, 0x01, 0x1D}};
const CLSID CLSID_Token = {0xEF411752, 0x3736, 0x4CB4, {0x9C, 0x8C, 0x8E, 0xF4, 0xCC, 0xB5, 0x8E, 0xFE}};
const IID IID_Token = {0x14056589, 0xE16C, 0x11D2, {0xBB, 0x90, 0x00, 0xC0, 0x4F, 0x8E, 0xE6, 0xC0}};

template <class F>
void eachVoice(F f) {
    for (const wchar_t* where : {L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech\\Voices", L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices"}) {
        ISpObjectTokenCategory* c = nullptr;
        if (FAILED(CoCreateInstance(CLSID_Category, nullptr, CLSCTX_ALL, IID_Category, reinterpret_cast<void**>(&c)))) return;
        if (SUCCEEDED(c->SetId(where, FALSE))) {
            IEnumSpObjectTokens* all = nullptr;
            if (SUCCEEDED(c->EnumTokens(nullptr, nullptr, &all)) && all) {
                ISpObjectToken* t = nullptr;
                while (all->Next(1, &t, nullptr) == S_OK) {
                    LPWSTR id = nullptr, name = nullptr;
                    t->GetId(&id);
                    t->GetStringValue(nullptr, &name);
                    f(QString::fromWCharArray(id ? id : L""), QString::fromWCharArray(name ? name : L""));
                    CoTaskMemFree(id);
                    CoTaskMemFree(name);
                    t->Release();
                }
                all->Release();
            }
        }
        c->Release();
    }
}
}  // namespace

Speech::Speech(QObject* parent) : QObject(parent) {
    timer_.setInterval(70);
    connect(&timer_, &QTimer::timeout, this, &Speech::poll);
}

Speech::~Speech() {
    if (v_) v_->Release();
}

bool Speech::available() {
    if (!tried_) {
        tried_ = true;
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(CoCreateInstance(CLSID_Voice, nullptr, CLSCTX_ALL, IID_Voice, reinterpret_cast<void**>(&v_)))) v_ = nullptr;
    }
    return v_;
}

QVector<Speech::Voice> Speech::voices() {
    QVector<Voice> out;
    if (!available()) return out;
    eachVoice([&](const QString& id, const QString& name) {
        for (auto& x : std::as_const(out))
            if (x.name == name) return;
        out << Voice{id, name};
    });
    return out;
}

void Speech::setUp() {
    const auto& o = access::opt();
    v_->SetRate(o.rate);
    v_->SetVolume(USHORT(o.volume));
    if (o.voice.isEmpty()) return;
    ISpObjectToken* t = nullptr;
    if (FAILED(CoCreateInstance(CLSID_Token, nullptr, CLSCTX_ALL, IID_Token, reinterpret_cast<void**>(&t)))) return;
    if (SUCCEEDED(t->SetId(nullptr, reinterpret_cast<LPCWSTR>(o.voice.utf16()), FALSE))) v_->SetVoice(t);
    t->Release();
}

void Speech::speak(const QString& text) {
    if (!available() || text.trimmed().isEmpty()) return;
    if (paused_) v_->Resume();
    paused_ = false;
    setUp();
    lastFrom_ = -1;
    // not as markup: what is written is what is read
    const HRESULT hr = v_->Speak(reinterpret_cast<LPCWSTR>(text.utf16()), SPF_ASYNC | SPF_PURGEBEFORESPEAK | SPF_IS_NOT_XML, nullptr);
    on_ = SUCCEEDED(hr);
    if (on_) timer_.start();
    emit stateChanged();
}

void Speech::pause() {
    if (!on_ || paused_) return;
    v_->Pause();
    paused_ = true;
    emit stateChanged();
}

void Speech::resume() {
    if (!paused_) return;
    v_->Resume();
    paused_ = false;
    emit stateChanged();
}

void Speech::stop() {
    if (!v_ || !on_) return;
    if (paused_) v_->Resume();
    paused_ = false;
    v_->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
    on_ = false;
    timer_.stop();
    emit word(-1, 0);
    emit stateChanged();
}

void Speech::poll() {
    SPVOICESTATUS s{};
    if (!v_ || FAILED(v_->GetStatus(&s, nullptr))) return;
    if (s.dwRunningState == SPRS_DONE) {
        on_ = paused_ = false;
        timer_.stop();
        emit word(-1, 0);
        emit stateChanged();
        return;
    }
    if (s.ulInputWordLen && int(s.ulInputWordPos) != lastFrom_) {
        lastFrom_ = int(s.ulInputWordPos);
        emit word(lastFrom_, int(s.ulInputWordLen));
    }
}

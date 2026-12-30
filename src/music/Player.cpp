#include "Player.h"

#include <mfapi.h>
#include <mfmediaengine.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace pebble {

// Media Foundation calls this on its own threads; it only passes the news on to the window.
class PlayerEvents : public IMFMediaEngineNotify {
 public:
  std::atomic<HWND> notify{nullptr};
  std::atomic<UINT> msg{0};
  std::atomic<int> song{0};

  STDMETHODIMP QueryInterface(REFIID iid, void** out) override {
    if (iid != __uuidof(IUnknown) && iid != __uuidof(IMFMediaEngineNotify)) return *out = nullptr, E_NOINTERFACE;
    *out = static_cast<IMFMediaEngineNotify*>(this);
    AddRef();
    return S_OK;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
  STDMETHODIMP_(ULONG) Release() override {
    const ULONG n = --refs_;
    if (!n) delete this;
    return n;
  }
  STDMETHODIMP EventNotify(DWORD event, DWORD_PTR, DWORD) override {
    const int e = event == MF_MEDIA_ENGINE_EVENT_PLAYING ? Player::Started
                  : event == MF_MEDIA_ENGINE_EVENT_ENDED ? Player::Ended
                  : event == MF_MEDIA_ENGINE_EVENT_ERROR ? Player::Failed
                                                         : 0;
    if (e && notify.load()) PostMessageW(notify, msg, e, song.load());
    return S_OK;
  }

 private:
  virtual ~PlayerEvents() = default;
  std::atomic<ULONG> refs_{1};
};

void Player::Close() {
  if (events_) events_->notify = nullptr;
  if (engine_) {
    engine_->Shutdown();
    engine_->Release();
    engine_ = nullptr;
  }
  if (events_) events_->Release();
  events_ = nullptr;
  tried_ = false;
  if (std::exchange(started_, false))
    if (HMODULE mf = GetModuleHandleW(L"mfplat.dll"))
      if (auto stop = reinterpret_cast<HRESULT(WINAPI*)()>(GetProcAddress(mf, "MFShutdown"))) stop();
}

void Player::SetTarget(HWND notify, UINT msg) {
  notify_ = notify;
  msg_ = msg;
  if (events_) {
    events_->msg = msg;
    events_->notify = notify;
  }
}

// Loaded on the first song, not at start: Pebble stays light until music is wanted, and still runs on
// Windows editions without media features.
bool Player::Init() {
  if (engine_) return true;
  if (tried_) return false;
  tried_ = true;
  HMODULE mf = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mf) return false;
  const auto start = reinterpret_cast<HRESULT(WINAPI*)(ULONG, DWORD)>(GetProcAddress(mf, "MFStartup"));
  const auto attributes = reinterpret_cast<HRESULT(WINAPI*)(IMFAttributes**, UINT32)>(GetProcAddress(mf, "MFCreateAttributes"));
  if (!start || !attributes || FAILED(start(MF_VERSION, MFSTARTUP_FULL))) return false;
  started_ = true;
  ComPtr<IMFMediaEngineClassFactory> factory;
  ComPtr<IMFAttributes> attr;
  if (FAILED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
      FAILED(attributes(&attr, 1)))
    return false;
  events_ = new PlayerEvents;
  SetTarget(notify_, msg_);
  if (FAILED(attr->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, events_)) ||
      FAILED(factory->CreateInstance(MF_MEDIA_ENGINE_AUDIOONLY, attr.Get(), &engine_))) {
    engine_ = nullptr;
    return false;
  }
  engine_->SetVolume(volume_);
  return true;
}

int Player::Play(const std::wstring& url) {
  if (!Init()) return 0;
  const int n = ++events_->song;
  BSTR b = SysAllocString(url.c_str());
  const bool ok = b && SUCCEEDED(engine_->SetSource(b)) && SUCCEEDED(engine_->Play());
  SysFreeString(b);
  if (!ok) PostMessageW(notify_, msg_, Failed, n);
  return n;
}

void Player::Pause() {
  if (engine_) engine_->Pause();
}
void Player::Resume() {
  if (engine_) engine_->Play();
}
void Player::Stop() {
  if (!engine_) return;
  ++events_->song;  // anything still on its way is about a song nobody waits for
  engine_->Pause();
}
void Player::SetVolume(double v) {
  volume_ = std::clamp(v, 0.0, 1.0);
  if (engine_) engine_->SetVolume(volume_);
}
double Player::Position() const { return engine_ ? engine_->GetCurrentTime() : 0; }

}  // namespace pebble

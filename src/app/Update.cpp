#include "Update.h"

#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <winhttp.h>

#include <algorithm>
#include <cwctype>

#include "../net/Https.h"
#include "../voice/Json.h"
#include "Version.h"

#pragma comment(lib, "bcrypt.lib")

namespace pebble {

namespace {

std::vector<int> Parts(std::wstring v) {
  if (!v.empty() && (v[0] == L'v' || v[0] == L'V')) v.erase(0, 1);
  std::vector<int> out;
  int cur = 0;
  bool any = false;
  for (wchar_t c : v) {
    if (c >= L'0' && c <= L'9') {
      cur = cur * 10 + (c - L'0');
      any = true;
      if (cur > 1000000) return {};
    } else if (c == L'.') {
      out.push_back(cur);
      cur = 0;
      any = false;
    } else {
      break;  // "-beta" and the like: compared by the numbers before it
    }
  }
  if (any) out.push_back(cur);
  return out;
}

std::wstring UpdateDir() {
  PWSTR base = nullptr;
  std::wstring dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &base))) dir = base;
  CoTaskMemFree(base);
  if (dir.empty()) return {};
  dir += L"\\Pebble";
  CreateDirectoryW(dir.c_str(), nullptr);
  dir += L"\\update";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir;
}

bool IsHex(const std::wstring& s) {
  for (wchar_t c : s)
    if (!std::iswxdigit(c)) return false;
  return true;
}

}  // namespace

int CompareVersions(const std::wstring& a, const std::wstring& b) {
  std::vector<int> x = Parts(a), y = Parts(b);
  const size_t n = std::max(x.size(), y.size());
  x.resize(n, 0);
  y.resize(n, 0);
  for (size_t i = 0; i < n; ++i)
    if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
  return 0;
}

bool ParseRelease(const std::wstring& json, ReleaseInfo& out) {
  out = {};
  Json j;
  if (!ParseJson(json, j) || j.type != Json::Type::Object) return false;
  const Json* tag = j.Get(L"tag_name");
  const Json* draft = j.Get(L"draft");
  const Json* pre = j.Get(L"prerelease");
  const Json* assets = j.Get(L"assets");
  if (!tag || !tag->IsString() || Parts(tag->s).empty()) return false;
  if ((draft && draft->b) || (pre && pre->b)) return false;
  if (!assets || assets->type != Json::Type::Array) return false;
  for (const Json& a : assets->items) {
    const Json* name = a.Get(L"name");
    if (!name || !name->IsString() || _wcsicmp(name->s.c_str(), kUpdateAsset) != 0) continue;
    const Json* url = a.Get(L"browser_download_url");
    const Json* size = a.Get(L"size");
    const Json* digest = a.Get(L"digest");
    // https://github.com/<owner>/<repository>/releases/download/...: the names may change, the shape doesn't.
    if (!url || !url->IsString()) return false;
    const std::wstring host = L"https://github.com/";
    if (url->s.rfind(host, 0) != 0) return false;
    const size_t owner = url->s.find(L'/', host.size());
    const size_t repo = owner == std::wstring::npos ? owner : url->s.find(L'/', owner + 1);
    if (repo == std::wstring::npos || owner == host.size() || repo == owner + 1 ||
        url->s.compare(repo, 19, L"/releases/download/") != 0)
      return false;
    if (!size || size->type != Json::Type::Number || size->n < 1024 || size->n > 64.0 * 1024 * 1024) return false;
    if (!digest || !digest->IsString() || digest->s.rfind(L"sha256:", 0) != 0) return false;
    const std::wstring hex = digest->s.substr(7);
    if (hex.size() != 64 || !IsHex(hex)) return false;
    out.version = tag->s[0] == L'v' || tag->s[0] == L'V' ? tag->s.substr(1) : tag->s;
    out.assetUrl = url->s;
    out.size = static_cast<uint64_t>(size->n);
    for (wchar_t c : hex) out.sha256.push_back(static_cast<char>(std::towlower(c)));
    return true;
  }
  return false;
}

std::string Sha256Hex(const std::vector<uint8_t>& data) {
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  uint8_t digest[32] = {};
  std::string out;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
    if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
      if (BCryptHashData(hash, const_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), 0) == 0 &&
          BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0) {
        static const char* hexd = "0123456789abcdef";
        for (uint8_t b : digest) {
          out.push_back(hexd[b >> 4]);
          out.push_back(hexd[b & 15]);
        }
      }
      BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
  }
  return out;
}

bool LooksLikeExe(const std::vector<uint8_t>& d) {
  if (d.size() < 0x40 || d[0] != 'M' || d[1] != 'Z') return false;
  const uint32_t pe = d[0x3C] | (d[0x3D] << 8) | (d[0x3E] << 16) | (static_cast<uint32_t>(d[0x3F]) << 24);
  return pe + 4 <= d.size() && d[pe] == 'P' && d[pe + 1] == 'E' && d[pe + 2] == 0 && d[pe + 3] == 0;
}

UpdateOutcome CheckAndStage(const std::wstring& currentVersion) {
  UpdateOutcome o;
  std::vector<uint8_t> body;
  int status = 0;
  const std::wstring api = std::wstring(L"https://api.github.com/repositories/") + kUpdateRepoId + L"/releases/latest";
  if (!HttpsGet(api, body, 2 * 1024 * 1024, &status)) {
    o.result = status == 404 ? UpdateResult::UpToDate : UpdateResult::Offline;  // 404: no releases yet
    return o;
  }
  ReleaseInfo r;
  if (!ParseRelease(FromUtf8(std::string(body.begin(), body.end())), r)) {
    o.result = UpdateResult::BadRelease;
    return o;
  }
  if (CompareVersions(r.version, currentVersion) <= 0) {
    o.result = UpdateResult::UpToDate;
    return o;
  }
  o.version = r.version;
  const std::wstring dir = UpdateDir();
  if (dir.empty()) {
    o.result = UpdateResult::CantWrite;
    return o;
  }
  const std::wstring staged = dir + L"\\Pebble-" + r.version + L".exe";
  // Already downloaded and verified on an earlier check?
  {
    std::vector<uint8_t> have;
    HANDLE h = CreateFileW(staged.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      LARGE_INTEGER sz{};
      if (GetFileSizeEx(h, &sz) && static_cast<uint64_t>(sz.QuadPart) == r.size) {
        have.resize(static_cast<size_t>(r.size));
        DWORD read = 0;
        ReadFile(h, have.data(), static_cast<DWORD>(have.size()), &read, nullptr);
        have.resize(read);
      }
      CloseHandle(h);
      if (have.size() == r.size && Sha256Hex(have) == r.sha256) {
        o.result = UpdateResult::Staged;
        o.staged = staged;
        return o;
      }
    }
  }
  if (!HttpsGet(r.assetUrl, body, static_cast<size_t>(r.size) + 1, &status)) {
    o.result = UpdateResult::Offline;
    return o;
  }
  // Only exactly what GitHub says this release holds goes any further.
  if (body.size() != r.size || Sha256Hex(body) != r.sha256 || !LooksLikeExe(body)) {
    o.result = UpdateResult::BadDownload;
    return o;
  }
  const std::wstring part = staged + L".part";
  HANDLE h = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  bool written = false;
  if (h != INVALID_HANDLE_VALUE) {
    DWORD wrote = 0;
    written = WriteFile(h, body.data(), static_cast<DWORD>(body.size()), &wrote, nullptr) && wrote == body.size() &&
              FlushFileBuffers(h);
    CloseHandle(h);
  }
  if (!written || !MoveFileExW(part.c_str(), staged.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(part.c_str());
    o.result = UpdateResult::CantWrite;
    return o;
  }
  o.result = UpdateResult::Staged;
  o.staged = staged;
  return o;
}

bool InstallStaged(const std::wstring& staged, const std::wstring& exe, std::wstring* error) {
  const std::wstring old = exe + L".old";
  DeleteFileW(old.c_str());  // from an earlier update; fails harmlessly if that copy is still running
  if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    if (error) *error = L"couldn't move the running copy aside (" + std::to_wstring(GetLastError()) + L")";
    return false;
  }
  if (!CopyFileW(staged.c_str(), exe.c_str(), FALSE)) {
    const DWORD e = GetLastError();
    MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);  // put the running copy back
    if (error) *error = L"couldn't place the new copy (" + std::to_wstring(e) + L")";
    return false;
  }
  DeleteFileW(staged.c_str());
  return true;
}

void RemoveOldCopy(const std::wstring& exe) { DeleteFileW((exe + L".old").c_str()); }

}  // namespace pebble

#include "Https.h"

#include <windows.h>
#include <winhttp.h>

#include "../app/Version.h"

namespace pebble {

bool HttpsGet(const std::wstring& url, std::vector<uint8_t>& body, size_t maxBytes, int* status) {
  body.clear();
  if (status) *status = 0;
  URL_COMPONENTS u{sizeof(u)};
  wchar_t host[256] = {}, path[2048] = {};
  u.lpszHostName = host;
  u.dwHostNameLength = 256;
  u.lpszUrlPath = path;
  u.dwUrlPathLength = 2048;
  wchar_t extra[2048] = {};
  u.lpszExtraInfo = extra;
  u.dwExtraInfoLength = 2048;
  if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS) return false;
  HINTERNET session = WinHttpOpen(L"Pebble/" PEBBLE_VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session)
    session = WinHttpOpen(L"Pebble", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                          WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) return false;
  WinHttpSetTimeouts(session, 10000, 10000, 30000, 60000);
  // Redirects may only stay on https.
  DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
  WinHttpSetOption(session, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
  HINTERNET connect = WinHttpConnect(session, host, u.nPort, 0);
  const std::wstring target = std::wstring(path) + extra;
  HINTERNET req = connect ? WinHttpOpenRequest(connect, L"GET", target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                               WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                          : nullptr;
  bool ok = false;
  if (req) {
    const wchar_t* headers = L"Accept: application/vnd.github+json, application/octet-stream\r\n";
    if (WinHttpSendRequest(req, headers, static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
      DWORD code = 0, len = sizeof(code);
      WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                          &code, &len, WINHTTP_NO_HEADER_INDEX);
      if (status) *status = static_cast<int>(code);
      ok = code == 200;
      while (ok) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail)) {
          ok = false;
          break;
        }
        if (!avail) break;
        if (body.size() + avail > maxBytes) {
          ok = false;
          break;
        }
        const size_t at = body.size();
        body.resize(at + avail);
        DWORD read = 0;
        if (!WinHttpReadData(req, body.data() + at, avail, &read)) {
          ok = false;
          break;
        }
        body.resize(at + read);
      }
    }
    WinHttpCloseHandle(req);
  }
  if (connect) WinHttpCloseHandle(connect);
  WinHttpCloseHandle(session);
  return ok;
}

}  // namespace pebble

// Windows Exchange transport: explicit NTLM, or Negotiate with the Windows account. GPLv2+
#include "Exchange.h"

#include <QCoreApplication>
#include <qt_windows.h>
#include <winhttp.h>
#include <memory>
#include <openssl/crypto.h>

namespace {
struct CloseInternetHandle {
    void operator()(void *handle) const { WinHttpCloseHandle(handle); }
};
using InternetHandle = std::unique_ptr<void, CloseInternetHandle>;

Exchange::Reply networkError(DWORD error)
{
    return {{}, QCoreApplication::translate("Exchange","Exchange · WinHTTP connection error (%1)").arg(error)};
}
}

Exchange::Reply Exchange::post(const QUrl &endpoint, const QString &user,
                               QByteArray password, const QByteArray &body)
{
    const bool ownAccount = password.isEmpty();
    auto secret = QString::fromUtf8(password).toStdWString();
    OPENSSL_cleanse(password.data(), password.size());
    const auto wipeSecret = [&secret](wchar_t *) {
        OPENSSL_cleanse(secret.data(), secret.size() * sizeof(wchar_t));
    };
    const std::unique_ptr<wchar_t, decltype(wipeSecret)> secretGuard(secret.data(), wipeSecret);

    if (endpoint.scheme() != "https" || endpoint.host().isEmpty() || !endpoint.userInfo().isEmpty())
        return {{}, QCoreApplication::translate("Exchange","Exchange · an HTTPS address without credentials is needed")};

    InternetHandle session(WinHttpOpen(L"BizLink", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                      WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session || !WinHttpSetTimeouts(session.get(), 10000, 10000, 15000, 15000))
        return networkError(GetLastError());

    const auto host = endpoint.host().toStdWString();
    InternetHandle connection(WinHttpConnect(session.get(), host.c_str(), endpoint.port(443), 0));
    if (!connection)
        return networkError(GetLastError());

    auto path = endpoint.path(QUrl::FullyEncoded);
    if (path.isEmpty()) path = "/";
    if (endpoint.hasQuery()) path += "?" + endpoint.query(QUrl::FullyEncoded);
    const auto resource = path.toStdWString();
    InternetHandle request(WinHttpOpenRequest(connection.get(), L"POST", resource.c_str(), nullptr,
                                             WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             WINHTTP_FLAG_SECURE));
    if (!request)
        return networkError(GetLastError());

    DWORD disabled = WINHTTP_DISABLE_REDIRECTS;
    // LOW lets the Windows account be used; the address is checked against the account's domain.
    DWORD autoLogon = ownAccount ? WINHTTP_AUTOLOGON_SECURITY_LEVEL_LOW : WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
    if (!WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) ||
        !WinHttpSetOption(request.get(), WINHTTP_OPTION_AUTOLOGON_POLICY, &autoLogon, sizeof(autoLogon)))
        return networkError(GetLastError());

    const auto login = user.toStdWString();
    bool credentialsSet = false;
    for (int attempt = 0; attempt < 5; ++attempt) {
        const auto size = static_cast<DWORD>(body.size());
        if (!WinHttpSendRequest(request.get(), L"Content-Type: text/xml; charset=utf-8\r\n",
                                DWORD(-1), const_cast<char *>(body.constData()), size, size, 0) ||
            !WinHttpReceiveResponse(request.get(), nullptr)) {
            const DWORD error = GetLastError();
            if (error == ERROR_WINHTTP_RESEND_REQUEST) continue;
            return networkError(error);
        }

        DWORD status = 0, statusSize = sizeof(status);
        if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX))
            return networkError(GetLastError());
        if (status == 401 && !credentialsSet) {
            DWORD supported = 0, preferred = 0, target = 0;
            if (!WinHttpQueryAuthSchemes(request.get(), &supported, &preferred, &target))
                return networkError(GetLastError());
            if (ownAccount) {
                if (!(supported & WINHTTP_AUTH_SCHEME_NEGOTIATE))
                    return {{}, QCoreApplication::translate("Exchange","Exchange · the server does not offer Kerberos")};
                if (!WinHttpSetCredentials(request.get(), WINHTTP_AUTH_TARGET_SERVER, WINHTTP_AUTH_SCHEME_NEGOTIATE,
                                           nullptr, nullptr, nullptr))
                    return networkError(GetLastError());
                credentialsSet = true;
                continue;
            }
            if (!(supported & WINHTTP_AUTH_SCHEME_NTLM))
                return {{}, QCoreApplication::translate("Exchange","Exchange · the server does not offer NTLM")};
            if (!WinHttpSetCredentials(request.get(), WINHTTP_AUTH_TARGET_SERVER, WINHTTP_AUTH_SCHEME_NTLM,
                                       login.c_str(), secret.c_str(), nullptr))
                return networkError(GetLastError());
            credentialsSet = true;
            continue;
        }
        if (status == 401)
            return {{}, QCoreApplication::translate("Exchange","Exchange · the server refused the credentials (HTTP 401)")};
        if (status != 200)
            return {{}, QStringLiteral("Exchange · HTTP %1").arg(status)};

        QByteArray response;
        char chunk[8192];
        for (;;) {
            DWORD read = 0;
            if (!WinHttpReadData(request.get(), chunk, sizeof(chunk), &read))
                return networkError(GetLastError());
            if (!read) return {response, {}};
            if (response.size() + read > 8 * 1024 * 1024)
                return {{}, QCoreApplication::translate("Exchange","Exchange · the answer is over 8 MB")};
            response.append(chunk, read);
        }
    }
    return {{}, QCoreApplication::translate("Exchange","Exchange · could not complete the NTLM negotiation")};
}

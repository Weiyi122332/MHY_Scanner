#include "CryptoKit.h"
#include <QCryptographicHash>
#include <QMessageAuthenticationCode>
#include <Windows.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <vector>
std::string Md5(const std::string& message)
{
    return QCryptographicHash::hash(QByteArray::fromStdString(message), QCryptographicHash::Md5).toHex().toStdString();
}
std::string HmacSha256(const std::string& message, const std::string& key)
{
    return QMessageAuthenticationCode::hash(QByteArray::fromStdString(message), QByteArray::fromStdString(key),
                                            QCryptographicHash::Sha256)
        .toHex()
        .toStdString();
}
std::string rsaEncrypt(const std::string& message, const std::string& pem)
{
    DWORD count = 0;
    if (!CryptStringToBinaryA(pem.c_str(), DWORD(pem.size()), CRYPT_STRING_BASE64HEADER, nullptr, &count, nullptr,
                              nullptr))
        return {};
    std::vector<BYTE> der(count);
    if (!CryptStringToBinaryA(pem.c_str(), DWORD(pem.size()), CRYPT_STRING_BASE64HEADER, der.data(), &count, nullptr,
                              nullptr))
        return {};
    CERT_PUBLIC_KEY_INFO* info = nullptr;
    DWORD infoSize = 0;
    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO, der.data(), count, CRYPT_DECODE_ALLOC_FLAG,
                             nullptr, &info, &infoSize))
        return {};
    BCRYPT_KEY_HANDLE key = nullptr;
    const bool imported = CryptImportPublicKeyInfoEx2(X509_ASN_ENCODING, info, 0, nullptr, &key);
    LocalFree(info);
    if (!imported)
        return {};
    ULONG size = 0;
    auto* input = reinterpret_cast<PUCHAR>(const_cast<char*>(message.data()));
    const auto status =
        BCryptEncrypt(key, input, ULONG(message.size()), nullptr, nullptr, 0, nullptr, 0, &size, BCRYPT_PAD_PKCS1);
    QByteArray encrypted(qsizetype(size), '\0');
    const auto result = status >= 0 ?
                            BCryptEncrypt(key, input, ULONG(message.size()), nullptr, nullptr, 0,
                                          reinterpret_cast<PUCHAR>(encrypted.data()), size, &size, BCRYPT_PAD_PKCS1) :
                            status;
    BCryptDestroyKey(key);
    if (result < 0)
        return {};
    encrypted.resize(size);
    return encrypted.toBase64().toStdString();
}

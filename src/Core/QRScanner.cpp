#include "QRScanner.h"
#include "Paths.h"
#include "qrcodegen.hpp"
#include <QFile>
#include <QDir>
#include <opencv2/imgproc.hpp>
#include <opencv2/imgcodecs.hpp>
#include <Windows.h>
#include <stdexcept>
QRScanner::QRScanner(QString directory)
{
    if (directory.isEmpty())
        directory = Paths::models();
    try
    {
        auto path = [&](const char* name) {
            return QDir::toNativeSeparators(directory + "/" + name).toLocal8Bit().toStdString();
        };
        if (QFile::exists(directory + "/detect.caffemodel") && QFile::exists(directory + "/sr.caffemodel"))
        {
            wechat_ = cv::makePtr<cv::wechat_qrcode::WeChatQRCode>(path("detect.prototxt"), path("detect.caffemodel"),
                                                                   path("sr.prototxt"), path("sr.caffemodel"));
            wechat_->setScaleFactor(0.4f);
        }
    }
    catch (const cv::Exception&)
    {
        wechat_.reset();
        writeLog("QR model unavailable: using built-in detector");
    }
}
std::vector<std::string> QRScanner::decode(const cv::Mat& image)
{
    if (image.empty())
        return {};
    try
    {
        if (wechat_)
            return wechat_->detectAndDecode(image);
        std::vector<std::string> results;
        cv::Mat points;
        if (fallback_.detectAndDecodeMulti(image, results, points))
            return results;
        const auto one = fallback_.detectAndDecode(image);
        if (!one.empty())
            return { one };
    }
    catch (const cv::Exception&)
    {
        writeLog("QR decode: invalid frame");
    }
    return {};
}
QImage encodeQrImage(const std::string& text, int size)
{
    const auto qr = qrcodegen::QrCode::encodeText(text.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
    const int border = 4, n = qr.getSize();
    QImage image(n + 2 * border, n + 2 * border, QImage::Format_Grayscale8);
    image.fill(255);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            image.scanLine(y + border)[x + border] = qr.getModule(x, y) ? 0 : 255;
    return image.scaled(size, size, Qt::KeepAspectRatio, Qt::FastTransformation);
}
cv::Mat readImage(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const auto data = file.readAll();
    return cv::imdecode(std::vector<uchar>(data.begin(), data.end()), cv::IMREAD_COLOR);
}
cv::Mat capturePrimaryScreen()
{
    HDC screen = GetDC(nullptr);
    if (!screen)
        return {};
    const int width = GetDeviceCaps(screen, HORZRES), height = GetDeviceCaps(screen, VERTRES);
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    if (!memory || !bitmap)
    {
        if (bitmap)
            DeleteObject(bitmap);
        if (memory)
            DeleteDC(memory);
        ReleaseDC(nullptr, screen);
        return {};
    }
    const auto previous = SelectObject(memory, bitmap);
    const bool copied = BitBlt(memory, 0, 0, width, height, screen, 0, 0, SRCCOPY | CAPTUREBLT);
    SelectObject(memory, previous);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    cv::Mat bgra(height, width, CV_8UC4);
    const bool read = copied && GetDIBits(memory, bitmap, 0, height, bgra.data, &info, DIB_RGB_COLORS);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    if (!read)
        return {};
    cv::Mat bgr;
    cv::cvtColor(bgra, bgr, cv::COLOR_BGRA2BGR);
    return bgr;
}

#pragma once
#include <opencv2/core.hpp>
#include <opencv2/objdetect.hpp>
#include <opencv2/wechat_qrcode.hpp>
#include <QImage>
#include <QString>
#include <string>
#include <vector>
class QRScanner
{
public:
    explicit QRScanner(QString directory = {});
    std::vector<std::string> decode(const cv::Mat& image);
    std::string backend() const { return wechat_ ? "wechat_qrcode" : "qrcode_detector"; }

private:
    cv::Ptr<cv::wechat_qrcode::WeChatQRCode> wechat_;
    cv::QRCodeDetector fallback_;
};
QImage encodeQrImage(const std::string& payload, int size = 305);
cv::Mat readImage(const QString& path);
cv::Mat capturePrimaryScreen();

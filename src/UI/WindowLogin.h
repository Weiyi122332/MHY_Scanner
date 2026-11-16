#pragma once
#include "MhyApi.hpp"
#include <QDialog>
#include <QTimer>
#include <QTabWidget>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QPointer>
#include <atomic>
#include <memory>
class GeeTestDialog;
class WindowLogin final : public QDialog
{
    Q_OBJECT
public:
    explicit WindowLogin(QWidget* parent = nullptr, bool offline = false);
    ~WindowLogin() override;
signals:
    void accountReady(const Json& account);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void fetchQr();
    void pollQr();
    void finishOfficial(const PassportTokens& tokens);
    void finishAccount(const Json& account);
    void sendSms(const std::string& mobile, const std::string& aigis = {});
    void verifySms();
    void cookieLogin();
    void biliLogin(const std::string& user,
                   const std::string& password,
                   const GeetestData& captcha = {},
                   const Json& validation = {});
    void showCaptcha(const GeetestData& captcha,
                     const std::function<void(const QString&)>& done,
                     const std::function<void()>& cancelled);
    QTabWidget* tabs_;
    QLabel* qr_;
    QPushButton *refresh_, *send_, *verify_, *cookieButton_, *biliButton_;
    QLineEdit *phone_, *code_, *biliUser_, *password_;
    QPlainTextEdit* cookie_;
    QTimer qrTimer_, smsTimer_;
    int qrGeneration_ = 0, cooldown_ = 0;
    bool submitted_ = false, offline_ = false, polling_ = false;
    std::string ticket_, smsPhone_, smsAction_;
    QPointer<GeeTestDialog> captcha_;
    std::shared_ptr<std::atomic_bool> cancelled_ = std::make_shared<std::atomic_bool>(false);
};

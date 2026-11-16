#include "WindowLogin.h"
#include "BrowserView.h"
#include "QRScanner.h"
#include "Tasks.hpp"
#include <QCloseEvent>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QRegularExpressionValidator>
WindowLogin::WindowLogin(QWidget* parent, bool offline) : QDialog(parent), offline_(offline)
{
    setWindowTitle("添加账号");
    setAttribute(Qt::WA_DeleteOnClose);
    resize(440, 470);
    auto* outer = new QVBoxLayout(this);
    tabs_ = new QTabWidget(this);
    tabs_->setObjectName("loginTabs");
    outer->addWidget(tabs_, 1);
    auto* qrPage = new QWidget(tabs_);
    auto* qrLayout = new QVBoxLayout(qrPage);
    qr_ = new QLabel("二维码加载中", qrPage);
    qr_->setObjectName("qrPreview");
    qr_->setAlignment(Qt::AlignCenter);
    qr_->setMinimumSize(305, 305);
    qrLayout->addWidget(qr_, 1);
    refresh_ = new QPushButton("刷新二维码", qrPage);
    qrLayout->addWidget(refresh_);
    tabs_->addTab(qrPage, "扫码登录");
    auto* smsPage = new QWidget(tabs_);
    auto* sms = new QFormLayout(smsPage);
    phone_ = new QLineEdit(smsPage);
    phone_->setObjectName("phone");
    phone_->setPlaceholderText("中国大陆手机号");
    phone_->setMaxLength(11);
    phone_->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]{0,11}"), phone_));
    sms->addRow("手机号：", phone_);
    code_ = new QLineEdit(smsPage);
    code_->setObjectName("smsCode");
    code_->setMaxLength(8);
    auto* codeRow = new QHBoxLayout;
    codeRow->addWidget(code_);
    send_ = new QPushButton("发送", smsPage);
    send_->setObjectName("sendSms");
    codeRow->addWidget(send_);
    sms->addRow("验证码：", codeRow);
    verify_ = new QPushButton("登录", smsPage);
    verify_->setObjectName("verifySms");
    sms->addRow(verify_);
    tabs_->addTab(smsPage, "短信登录");
    auto* cookiePage = new QWidget(tabs_);
    auto* cookieLayout = new QVBoxLayout(cookiePage);
    auto* hint = new QLabel("粘贴包含 stoken（或 stoken_v2）、stuid 和 mid 的 Cookie。", cookiePage);
    hint->setWordWrap(true);
    cookieLayout->addWidget(hint);
    cookie_ = new QPlainTextEdit(cookiePage);
    cookie_->setObjectName("cookieInput");
    cookieLayout->addWidget(cookie_, 1);
    cookieButton_ = new QPushButton("添加账号", cookiePage);
    cookieLayout->addWidget(cookieButton_);
    tabs_->addTab(cookiePage, "Cookie 登录");
    auto* biliPage = new QWidget(tabs_);
    auto* biliForm = new QFormLayout(biliPage);
    biliUser_ = new QLineEdit(biliPage);
    password_ = new QLineEdit(biliPage);
    password_->setEchoMode(QLineEdit::Password);
    biliForm->addRow("B 站账号：", biliUser_);
    biliForm->addRow("密码：", password_);
    auto* showPassword = new QCheckBox("显示密码", biliPage);
    biliForm->addRow(showPassword);
    biliButton_ = new QPushButton("登录崩坏3 B服", biliPage);
    biliForm->addRow(biliButton_);
    tabs_->addTab(biliPage, "崩坏3 B服");
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    outer->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    qrTimer_.setSingleShot(true);
    qrTimer_.setInterval(1500);
    smsTimer_.setInterval(1000);
    connect(&qrTimer_, &QTimer::timeout, this, &WindowLogin::pollQr);
    connect(refresh_, &QPushButton::clicked, this, &WindowLogin::fetchQr);
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int index) {
        ++qrGeneration_;
        qrTimer_.stop();
        polling_ = false;
        ticket_.clear();
        if (index == 0)
            fetchQr();
    });
    connect(send_, &QPushButton::clicked, this, [this] {
        const auto phone = phone_->text().trimmed();
        if (!QRegularExpression("^1[0-9]{10}$").match(phone).hasMatch())
        {
            QMessageBox::information(this, "提示", "请输入正确的手机号");
            return;
        }
        smsAction_.clear();
        smsPhone_ = phone.toStdString();
        sendSms(smsPhone_);
    });
    connect(&smsTimer_, &QTimer::timeout, this, [this] {
        if (--cooldown_ <= 0)
        {
            smsTimer_.stop();
            send_->setText("发送");
            send_->setEnabled(true);
        }
        else
            send_->setText(QString("%1 秒").arg(cooldown_));
    });
    connect(verify_, &QPushButton::clicked, this, &WindowLogin::verifySms);
    connect(cookieButton_, &QPushButton::clicked, this, &WindowLogin::cookieLogin);
    connect(showPassword, &QCheckBox::toggled, this,
            [this](bool show) { password_->setEchoMode(show ? QLineEdit::Normal : QLineEdit::Password); });
    connect(biliButton_, &QPushButton::clicked, this, [this] {
        if (biliUser_->text().trimmed().isEmpty() || password_->text().isEmpty())
        {
            QMessageBox::information(this, "提示", "请输入账号和密码");
            return;
        }
        biliLogin(biliUser_->text().trimmed().toStdString(), password_->text().toStdString());
    });
    QTimer::singleShot(0, this, &WindowLogin::fetchQr);
}
WindowLogin::~WindowLogin()
{
    *cancelled_ = true;
}
void WindowLogin::closeEvent(QCloseEvent* event)
{
    *cancelled_ = true;
    ++qrGeneration_;
    qrTimer_.stop();
    smsTimer_.stop();
    if (captcha_)
        captcha_->close();
    QDialog::closeEvent(event);
}
void WindowLogin::fetchQr()
{
    ++qrGeneration_;
    qrTimer_.stop();
    polling_ = false;
    ticket_.clear();
    qr_->clear();
    qr_->setText("二维码加载中");
    refresh_->setEnabled(false);
    if (offline_)
    {
        qr_->setText("离线界面检查");
        refresh_->setEnabled(true);
        return;
    }
    const int generation = qrGeneration_;
    const auto cancelled = cancelled_;
    runTask(
        this, [cancelled] { return MhyApi(defaultHttp(), cancelled.get()).createQr(); },
        [this, generation](const QrLogin& result) {
            if (generation != qrGeneration_ || submitted_ || *cancelled_)
                return;
            refresh_->setEnabled(true);
            if (result.code != 0)
            {
                qr_->setText("二维码加载失败，请刷新重试");
                return;
            }
            ticket_ = result.ticket;
            qr_->setPixmap(QPixmap::fromImage(encodeQrImage(result.url)));
            qrTimer_.start();
        });
}
void WindowLogin::pollQr()
{
    if (ticket_.empty() || submitted_ || polling_ || *cancelled_)
        return;
    polling_ = true;
    const int generation = qrGeneration_;
    const auto ticket = ticket_;
    const auto cancelled = cancelled_;
    runTask(
        this, [cancelled, ticket] { return MhyApi(defaultHttp(), cancelled.get()).queryQr(ticket); },
        [this, generation](const QrState& result) {
            if (generation != qrGeneration_ || submitted_ || *cancelled_)
                return;
            polling_ = false;
            switch (result.state)
            {
            case LoginQRCodeState::Confirmed:
                qrTimer_.stop();
                ++qrGeneration_;
                ticket_.clear();
                qr_->setText("登录成功，正在获取账号信息…");
                finishOfficial(result.tokens);
                return;
            case LoginQRCodeState::Expired:
                qr_->setText("二维码已过期，请刷新");
                return;
            case LoginQRCodeState::Scanned:
                qr_->setText("已扫码，请在手机上确认登录");
                break;
            default:
                break;
            }
            qrTimer_.start();
        });
}
void WindowLogin::finishOfficial(const PassportTokens& tokens)
{
    if (!tokens.valid())
    {
        QMessageBox::warning(this, "提示", "登录响应缺少账号凭据");
        return;
    }
    const auto cancelled = cancelled_;
    runTask(
        this, [cancelled, tokens] { return MhyApi(defaultHttp(), cancelled.get()).userName(tokens.aid); },
        [this, tokens](const std::string& name) {
            if (*cancelled_)
                return;
            finishAccount({ { "uid", tokens.aid },
                            { "name", name.empty() ? tokens.aid : name },
                            { "type", "官服" },
                            { "access_key", tokens.token },
                            { "mid", tokens.mid },
                            { "note", "" } });
        });
}
void WindowLogin::finishAccount(const Json& account)
{
    if (submitted_ || *cancelled_)
        return;
    submitted_ = true;
    qrTimer_.stop();
    ++qrGeneration_;
    emit accountReady(account);
    accept();
}
void WindowLogin::showCaptcha(const GeetestData& info,
                              const std::function<void(const QString&)>& done,
                              const std::function<void()>& cancelled)
{
    if (info.gt.empty() || info.challenge.empty())
    {
        QMessageBox::warning(this, "提示", "验证码初始化失败");
        cancelled();
        return;
    }
    if (captcha_)
        captcha_->close();
    captcha_ = new GeeTestDialog(info.gt, info.challenge, this);
    auto solved = std::make_shared<bool>(false);
    connect(captcha_, &GeeTestDialog::validated, this, [done, solved](const QString& result) {
        *solved = true;
        done(result);
    });
    connect(captcha_, &QDialog::finished, this, [solved, cancelled](int) {
        if (!*solved)
            cancelled();
    });
    captcha_->open();
}
void WindowLogin::sendSms(const std::string& mobile, const std::string& aigis)
{
    send_->setEnabled(false);
    const auto cancelled = cancelled_;
    runTask(
        this,
        [cancelled, mobile, aigis] { return MhyApi(defaultHttp(), cancelled.get()).createCaptcha(mobile, aigis); },
        [this, mobile](const std::pair<int, GeetestData>& response) {
            if (*cancelled_)
                return;
            const auto& [code, info] = response;
            if (code == 0 && !info.action_type.empty())
            {
                smsAction_ = info.action_type;
                smsPhone_ = mobile;
                cooldown_ = 60;
                send_->setText("60 秒");
                smsTimer_.start();
                return;
            }
            if (code == -3101 && !info.gt.empty())
            {
                showCaptcha(
                    info,
                    [this, mobile, info](const QString& payload) {
                        sendSms(mobile, info.session_id + ";" + payload.toUtf8().toBase64().toStdString());
                    },
                    [this] { send_->setEnabled(true); });
                return;
            }
            send_->setEnabled(true);
            QMessageBox::information(this, "提示",
                                     code == -3006 ? "请求过于频繁，请稍后再试" :
                                     code == -3008 ? "手机号错误" :
                                                     QString("发送失败（%1）").arg(code));
        });
}
void WindowLogin::verifySms()
{
    const auto phone = phone_->text().trimmed().toStdString(), code = code_->text().trimmed().toStdString();
    if (smsAction_.empty() || phone != smsPhone_)
    {
        QMessageBox::information(this, "提示", "请先向当前手机号发送验证码");
        return;
    }
    if (code.empty())
    {
        QMessageBox::information(this, "提示", "请输入收到的验证码");
        return;
    }
    verify_->setEnabled(false);
    const auto cancelled = cancelled_;
    const auto action = smsAction_;
    runTask(
        this,
        [cancelled, action, phone, code] {
            return MhyApi(defaultHttp(), cancelled.get()).mobileLogin(action, phone, code);
        },
        [this](const MobileResult& result) {
            verify_->setEnabled(true);
            if (*cancelled_)
                return;
            if (result.code != 0)
            {
                QMessageBox::information(
                    this, "提示", result.code == -3205 ? "短信验证码错误" : QString("登录失败（%1）").arg(result.code));
                return;
            }
            finishOfficial(result.tokens);
        });
}
void WindowLogin::cookieLogin()
{
    auto cookies = parseCookies(cookie_->toPlainText().trimmed().toStdString());
    std::string uid;
    for (const auto name : { "stuid", "stuid_v2", "ltuid", "ltuid_v2", "account_id" })
        if (!cookies[name].empty())
        {
            uid = cookies[name];
            break;
        }
    const auto token = !cookies["stoken"].empty() ? cookies["stoken"] : cookies["stoken_v2"];
    const auto mid = cookies["mid"];
    if (!validUid(uid) || token.empty() || mid.empty() || !safeCookie(token + mid))
    {
        QMessageBox::information(this, "提示", "Cookie 格式错误：需要 stoken、stuid 和 mid");
        return;
    }
    cookieButton_->setEnabled(false);
    finishOfficial({ token, mid, uid });
}
void WindowLogin::biliLogin(const std::string& user,
                            const std::string& password,
                            const GeetestData& captcha,
                            const Json& validation)
{
    biliButton_->setEnabled(false);
    const auto cancelled = cancelled_;
    runTask(
        this,
        [cancelled, user, password, captcha, validation] {
            return MhyApi(defaultHttp(), cancelled.get()).biliPassword(user, password, captcha, validation);
        },
        [this, user, password](const BiliLogin& result) {
            biliButton_->setEnabled(true);
            if (*cancelled_)
                return;
            if (result.code == 0)
            {
                password_->clear();
                finishAccount({ { "uid", result.uid },
                                { "name", result.name },
                                { "type", "崩坏3B服" },
                                { "access_key", result.accessKey },
                                { "mid", "" },
                                { "note", "" } });
                return;
            }
            if (result.code == 200000)
            {
                const auto cancelled = cancelled_;
                runTask(
                    this, [cancelled] { return MhyApi(defaultHttp(), cancelled.get()).biliCaptcha(); },
                    [this, user, password](const GeetestData& info) {
                        showCaptcha(
                            info,
                            [this, user, password, info](const QString& payload) {
                                biliLogin(user, password, info, parseJson(payload.toStdString()));
                            },
                            [this] { biliButton_->setEnabled(true); });
                    });
                return;
            }
            QMessageBox::information(this, "提示",
                                     result.code == 500002 ? "密码错误" : QString::fromStdString(result.message));
        });
}

#include "WindowMain.h"
#include "BrowserView.h"
#include "MhyApi.hpp"
#include "Paths.h"
#include "ScannerBase.hpp"
#include "Tasks.hpp"
#include "WindowLogin.h"
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QHeaderView>
#include <QMenuBar>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QHBoxLayout>
namespace
{
QString q(const std::string& s)
{
    return QString::fromStdString(s);
}
struct Prepared
{
    AccountCheck account;
    LiveStreamInfo stream;
};
}
WindowMain::WindowMain(ConfigDate& config, bool offline) : config_(config), offline_(offline)
{
    setWindowTitle("MHY 扫码登录器");
    resize(680, 600);
    setMinimumSize(620, 480);
    auto* central = new QWidget(this);
    setCentralWidget(central);
    auto* layout = new QVBoxLayout(central);
    table_ = new QTableWidget(0, 6, central);
    table_->setObjectName("accounts");
    table_->setHorizontalHeaderLabels({ "序号", "UID", "用户名", "类型", "状态", "备注" });
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    table_->setAlternatingRowColors(true);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->setColumnWidth(0, 42);
    table_->setColumnWidth(1, 115);
    table_->setColumnWidth(2, 135);
    table_->setColumnWidth(3, 82);
    table_->setColumnWidth(4, 76);
    layout->addWidget(table_, 1);
    auto* accountRow = new QHBoxLayout;
    accountRow->addWidget(new QLabel("当前选中用户名：", central));
    selectedName_ = new QLineEdit("未选中", central);
    selectedName_->setReadOnly(true);
    accountRow->addWidget(selectedName_, 1);
    layout->addLayout(accountRow);
    auto* liveRow = new QHBoxLayout;
    liveRow->addWidget(new QLabel("直播平台：", central));
    platform_ = new QComboBox(central);
    platform_->addItems({ "抖音", "BiliBili" });
    platform_->setCurrentIndex(1);
    liveRow->addWidget(platform_);
    liveRow->addWidget(new QLabel("直播间 ID：", central));
    room_ = new QComboBox(central);
    room_->setObjectName("liveRoom");
    room_->setEditable(true);
    room_->setInsertPolicy(QComboBox::NoInsert);
    room_->lineEdit()->setPlaceholderText("直播间 ID 或完整链接");
    room_->lineEdit()->setClearButtonEnabled(true);
    liveRow->addWidget(room_, 1);
    layout->addLayout(liveRow);
    biliStatus_ = new QLabel(central);
    layout->addWidget(biliStatus_);
    auto* buttons = new QHBoxLayout;
    screenButton_ = new QPushButton("监视屏幕", central);
    screenButton_->setObjectName("screenMonitor");
    screenButton_->setMinimumHeight(34);
    streamButton_ = new QPushButton("监视直播间", central);
    streamButton_->setObjectName("streamMonitor");
    streamButton_->setMinimumHeight(34);
    buttons->addWidget(screenButton_);
    buttons->addWidget(streamButton_);
    layout->addLayout(buttons);
    auto* flags = new QHBoxLayout;
    autoConfirm_ = new QCheckBox("自动二次确认", central);
    autoScreen_ = new QCheckBox("启动时自动监视屏幕", central);
    autoExit_ = new QCheckBox("扫码成功后自动退出", central);
    flags->addWidget(autoConfirm_);
    flags->addWidget(autoScreen_);
    flags->addWidget(autoExit_);
    layout->addLayout(flags);
    probe_ = new QCheckBox("测速选择低延迟 CDN 节点", central);
    probe_->setToolTip("开始监视时对候选节点测速，通常增加几秒启动时间");
    layout->addWidget(probe_);
    auto* foot = new QHBoxLayout;
    foot->addWidget(new QLabel("C++ 版本 2.0.0", central));
    foot->addStretch();
    auto* configLink = new QLabel("<a href='config'>打开配置目录</a>　·　<a href='log'>运行日志</a>", central);
    foot->addWidget(configLink);
    layout->addLayout(foot);
    connect(configLink, &QLabel::linkActivated, this, [](const QString& target) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(Paths::configDir() + (target == "log" ? "/scanner.log" : "")));
    });
    accountsMenu_ = menuBar()->addMenu("账号管理");
    accountsMenu_->addAction("添加账号", this, &WindowMain::addAccount);
    accountsMenu_->addAction("删除账号", this, &WindowMain::deleteAccount);
    accountsMenu_->addAction("设为默认账号", this, &WindowMain::defaultAccount);
    accountsMenu_->addAction("重新检查账号", this, &WindowMain::checkAccounts);
    accountsMenu_->addSeparator();
    accountsMenu_->addAction("B 站直播登录", this, [this] {
        auto* dialog = new BiliLiveDialog(this);
        connect(dialog, &QDialog::finished, this, [this] { updateBiliStatus(); });
        dialog->open();
    });
    auto* help = menuBar()->addMenu("帮助");
    help->addAction("关于", this, [this] {
        QMessageBox::about(this, "关于",
                           "MHY 扫码登录器 2.0.0\nC++ / Qt 原生版本\n根据 DSVVA/MHY_Scanner 与本地 Python "
                           "版本移植。\nGPL-3.0；免费开源，学习研究使用。");
    });
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        const auto a = accountAt(selected());
        selectedName_->setText(a.is_null() ? "未选中" : q(stringField(a, "name")));
    });
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (item->column() != 5)
            return;
        const int row = item->row();
        const auto text = item->text().toStdString();
        config_.update([&](Json& d) {
            if (row >= 0 && row < intValue(d["num"], 0))
                d["account"][row]["note"] = text;
        });
    });
    connect(table_, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const auto* item = table_->itemAt(pos);
        if (!item)
            return;
        table_->selectRow(item->row());
        QMenu menu(this);
        menu.addAction("复制 Cookie", this, [this, row = item->row()] { copyCookie(row); });
        menu.exec(table_->viewport()->mapToGlobal(pos));
    });
    connect(screenButton_, &QPushButton::clicked, this, [this] {
        if (monitor_ || preparing_)
            stopMonitor();
        else
            startMonitor(false);
    });
    connect(streamButton_, &QPushButton::clicked, this, [this] {
        if (monitor_ || preparing_)
            stopMonitor();
        else
            startMonitor(true);
    });
    connect(room_->lineEdit(), &QLineEdit::editingFinished, this, &WindowMain::saveRoom);
    connect(autoConfirm_, &QCheckBox::toggled, this,
            [this](bool value) { config_.update([&](Json& d) { d["auto_login"] = value; }); });
    connect(autoExit_, &QCheckBox::toggled, this,
            [this](bool value) { config_.update([&](Json& d) { d["auto_exit"] = value; }); });
    connect(probe_, &QCheckBox::toggled, this,
            [this](bool value) { config_.update([&](Json& d) { d["live_cdn_probe"] = value; }); });
    connect(autoScreen_, &QCheckBox::toggled, this, [this](bool value) {
        if (value && intValue(config_.snapshot()["last_account"], 0) == 0)
        {
            QSignalBlocker block(autoScreen_);
            autoScreen_->setChecked(false);
            QMessageBox::information(this, "提示", "请先选择账号并设为默认账号");
            return;
        }
        config_.update([&](Json& d) { d["auto_start"] = value; });
    });
    reload();
    updateBiliStatus();
    statusBar()->showMessage("就绪");
    auto* cookieTimer = new QTimer(this);
    cookieTimer->setInterval(30000);
    connect(cookieTimer, &QTimer::timeout, this, &WindowMain::updateBiliStatus);
    cookieTimer->start();
    QTimer::singleShot(0, this, [this] {
        if (!offline_)
            checkAccounts();
        const auto data = config_.snapshot();
        if (!offline_ && data["auto_start"] == true && intValue(data["last_account"], 0) > 0)
            startMonitor(false);
    });
}
WindowMain::~WindowMain()
{
    *lifetimeCancel_ = true;
    if (prepareCancel_)
        *prepareCancel_ = true;
    if (monitor_)
    {
        monitor_->stop();
        monitor_->wait();
    }
}
int WindowMain::selected() const
{
    return table_->currentRow();
}
Json WindowMain::accountAt(int row) const
{
    const auto d = config_.snapshot();
    return row >= 0 && row < intValue(d["num"], 0) ? d["account"][row] : Json();
}
void WindowMain::activate()
{
    showNormal();
    raise();
    activateWindow();
}
void WindowMain::reload()
{
    ++checkGeneration_;
    const auto data = config_.snapshot();
    const QSignalBlocker block(table_);
    table_->setRowCount(0);
    const int count = intValue(data["num"], 0);
    for (int row = 0; row < count; ++row)
    {
        const auto& a = data["account"][row];
        table_->insertRow(row);
        const QStringList values = { QString::number(row + 1),
                                     q(stringField(a, "uid")),
                                     q(stringField(a, "name")),
                                     q(stringField(a, "type")),
                                     "未检测",
                                     q(stringField(a, "note")) };
        for (int col = 0; col < 6; ++col)
        {
            auto* item = new QTableWidgetItem(values[col]);
            if (col != 5)
                item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            table_->setItem(row, col, item);
        }
    }
    const int last = intValue(data["last_account"], 0) - 1;
    if (last >= 0 && last < count)
    {
        table_->selectRow(last);
        selectedName_->setText(table_->item(last, 2)->text());
    }
    else
    {
        table_->setCurrentCell(-1, -1);
        selectedName_->setText("未选中");
    }
    for (auto [box, key] : std::initializer_list<std::pair<QCheckBox*, const char*>>{ { autoConfirm_, "auto_login" },
                                                                                      { autoScreen_, "auto_start" },
                                                                                      { autoExit_, "auto_exit" },
                                                                                      { probe_, "live_cdn_probe" } })
    {
        QSignalBlocker guard(box);
        box->setChecked(data[key] == true);
    }
    {
        QSignalBlocker guard(room_);
        room_->clear();
        for (const auto& id : data["live_room_ids"])
            room_->addItem(q(textValue(id)));
        room_->setCurrentText(q(stringField(data, "live_room_id")));
    }
}
void WindowMain::checkAccounts()
{
    if (offline_ || closing_)
        return;
    const int generation = ++checkGeneration_;
    const auto data = config_.snapshot();
    const auto cancel = lifetimeCancel_;
    for (int row = 0; row < intValue(data["num"], 0); ++row)
    {
        const auto account = data["account"][row];
        table_->item(row, 4)->setText("检测中");
        runTask(
            this, [cancel, account] { return MhyApi(defaultHttp(), cancel.get()).checkAccount(account); },
            [this, row, generation](const AccountCheck& result) {
                if (closing_ || generation != checkGeneration_ || row >= table_->rowCount())
                    return;
                QSignalBlocker block(table_);
                auto* cell = table_->item(row, 4);
                cell->setText(q(result.status));
                cell->setForeground(result.valid ? QColor("#187b42") : QColor("#b54732"));
            });
    }
}
void WindowMain::addAccount()
{
    if (monitor_ || preparing_)
        return;
    auto* dialog = new WindowLogin(this, offline_);
    connect(dialog, &WindowLogin::accountReady, this, [this](const Json& account) {
        const int row = config_.addAccount(account);
        if (row < 0)
        {
            QMessageBox::information(this, "提示", "该账号已添加");
            return;
        }
        reload();
        table_->selectRow(row);
        selectedName_->setText(q(stringField(account, "name")));
        checkAccounts();
    });
    dialog->open();
}
void WindowMain::deleteAccount()
{
    const int row = selected();
    const auto account = accountAt(row);
    if (account.is_null())
    {
        QMessageBox::information(this, "提示", "没有选择任何账号");
        return;
    }
    if (QMessageBox::question(this, "删除确认", "删除账号「" + q(stringField(account, "name")) + "」？") !=
        QMessageBox::Yes)
        return;
    config_.deleteAccount(row);
    reload();
    checkAccounts();
}
void WindowMain::defaultAccount()
{
    const int row = selected();
    if (accountAt(row).is_null())
    {
        QMessageBox::information(this, "提示", "没有选择任何账号");
        return;
    }
    config_.update([&](Json& d) { d["last_account"] = row + 1; });
    statusBar()->showMessage("已设为默认账号", 5000);
}
void WindowMain::copyCookie(int row)
{
    const auto account = accountAt(row);
    if (account.is_null())
        return;
    if (stringField(account, "type") != "官服")
    {
        QMessageBox::information(this, "提示", "暂不支持 B服 Cookie");
        return;
    }
    QApplication::clipboard()->setText(q("stoken=" + stringField(account, "access_key") + "; stuid=" +
                                         stringField(account, "uid") + "; mid=" + stringField(account, "mid")));
    statusBar()->showMessage("Cookie 已复制", 3000);
}
void WindowMain::saveRoom()
{
    const auto text = room_->currentText().trimmed();
    if (text.isEmpty())
        return;
    config_.rememberRoom(text.toStdString());
    const auto snapshot = config_.snapshot();
    const QSignalBlocker block(room_);
    room_->clear();
    for (const auto& id : snapshot["live_room_ids"])
        room_->addItem(q(textValue(id)));
    room_->setCurrentText(text);
}
void WindowMain::updateBiliStatus()
{
    biliStatus_->setText(biliCookie().empty() ? "B 站直播：未登录（账号管理 → B 站直播登录）" :
                                                "B 站直播：已保存登录态");
}
void WindowMain::setBusy(bool busy, bool live)
{
    table_->setEnabled(!busy);
    accountsMenu_->setEnabled(!busy);
    platform_->setEnabled(!busy);
    room_->setEnabled(!busy);
    autoConfirm_->setEnabled(!busy);
    probe_->setEnabled(!busy);
    screenButton_->setEnabled(!busy || !live);
    streamButton_->setEnabled(!busy || live);
    screenButton_->setText(busy && !live ? "停止监视屏幕" : "监视屏幕");
    streamButton_->setText(busy && live ? "停止监视直播间" : "监视直播间");
}
void WindowMain::startMonitor(bool live)
{
    if (monitor_ || preparing_ || closing_)
        return;
    const auto account = accountAt(selected());
    if (account.is_null())
    {
        QMessageBox::information(this, "提示", "请先选择账号");
        return;
    }
    if (live && room_->currentText().trimmed().isEmpty())
    {
        QMessageBox::information(this, "提示", "请输入直播间 ID");
        return;
    }
    if (live)
        saveRoom();
    const auto data = config_.snapshot();
    MonitorOptions options{ account,
                            live,
                            data["auto_login"] == true,
                            data["live_cdn_probe"] == true,
                            LivePlatform(platform_->currentIndex()),
                            room_->currentText().trimmed().toStdString(),
                            {} };
    preparing_ = true;
    const int generation = ++generation_;
    prepareCancel_ = std::make_shared<std::atomic_bool>(false);
    const auto cancel = prepareCancel_;
    setBusy(true, live);
    statusBar()->showMessage(live ? "正在检查账号并解析直播间…" : "正在检查账号…");
    runTask(
        this,
        [options, cancel] {
            Prepared result;
            result.account = MhyApi(defaultHttp(), cancel.get()).checkAccount(options.account);
            if (result.account.valid && options.live && !*cancel)
                result.stream =
                    LiveResolver(defaultHttp(), cancel.get()).resolve(options.platform, options.room, options.probe);
            return result;
        },
        [this, options, generation](const Prepared& prepared) mutable {
            if (generation != generation_ || closing_)
                return;
            preparing_ = false;
            if (!prepared.account.valid)
            {
                setBusy(false);
                statusBar()->showMessage("账号校验失败");
                QMessageBox::information(this, "提示",
                                         "账号状态：" + q(prepared.account.status) + "，请检查或重新添加账号。");
                return;
            }
            if (options.live && prepared.stream.status != LiveStreamStatus::Normal)
            {
                setBusy(false);
                statusBar()->showMessage("直播间解析失败");
                const auto status = prepared.stream.status;
                QMessageBox::information(this, "提示",
                                         status == LiveStreamStatus::Absent ? "直播间不存在" :
                                         status == LiveStreamStatus::NotLive ?
                                                                              "直播间未开播" :
                                                                              "直播间解析失败，请稍后重试或检查登录态");
                return;
            }
            if (!prepared.account.name.empty())
                options.account["name"] = prepared.account.name;
            options.stream = prepared.stream;
            auto* worker = new Monitor(options, this);
            monitor_ = worker;
            connect(worker, &Monitor::progress, statusBar(),
                    [this](const QString& message) { statusBar()->showMessage(message); });
            connect(worker, &Monitor::confirmationNeeded, this, [this, worker, options](int game) {
                if (closing_ || worker != monitor_)
                    return;
                activate();
                auto* box = new QMessageBox(QMessageBox::Question, "登录确认",
                                            "使用「" + q(stringField(options.account, "name")) + "」登录" +
                                                q(gameName(GameType(game))) + "？",
                                            QMessageBox::Yes | QMessageBox::No, this);
                box->setAttribute(Qt::WA_DeleteOnClose);
                confirmation_ = box;
                connect(box, &QMessageBox::finished, worker,
                        [worker](int answer) { worker->approve(answer == QMessageBox::Yes); });
                box->open();
            });
            connect(worker, &Monitor::result, this, [this](int code) {
                if (closing_)
                    return;
                if (code == int(ScanRet::SUCCESS) && config_.snapshot()["auto_exit"] == true)
                {
                    close();
                    return;
                }
                const QString text = code == int(ScanRet::SUCCESS)   ? "扫码成功！" :
                                     code == int(ScanRet::FAILURE_1) ? "扫码失败，请刷新游戏二维码后重试。" :
                                     code == int(ScanRet::FAILURE_2) ? "扫码二次确认失败，请检查账号状态。" :
                                     code == int(ScanRet::LIVESTOP)  ? "直播已结束或重连次数用尽。" :
                                                                       "直播流初始化或解码失败。";
                activate();
                statusBar()->showMessage(text);
                auto* box = new QMessageBox(QMessageBox::Information, "提示", text, QMessageBox::Ok, this);
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->open();
            });
            connect(worker, &QThread::finished, this, [this, worker] {
                if (monitor_ == worker)
                {
                    monitor_ = nullptr;
                    setBusy(false);
                    if (closing_)
                        QTimer::singleShot(0, this, &QWidget::close);
                }
                worker->deleteLater();
            });
            worker->start();
        });
}
void WindowMain::stopMonitor()
{
    ++generation_;
    if (prepareCancel_)
        *prepareCancel_ = true;
    preparing_ = false;
    if (confirmation_)
        confirmation_->reject();
    if (monitor_)
    {
        monitor_->stop();
        screenButton_->setEnabled(false);
        streamButton_->setEnabled(false);
        statusBar()->showMessage("正在停止…");
    }
    else
    {
        setBusy(false);
        statusBar()->showMessage("已停止");
    }
}
void WindowMain::closeEvent(QCloseEvent* event)
{
    closing_ = true;
    *lifetimeCancel_ = true;
    stopMonitor();
    if (monitor_ && monitor_->isRunning())
    {
        event->ignore();
        hide();
        return;
    }
    event->accept();
}

#pragma once
#include "ConfigDate.h"
#include "Monitor.h"
#include <QMainWindow>
#include <QPointer>
#include <QTableWidget>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QCheckBox>
#include <QLabel>
#include <QMenu>
#include <memory>
class QMessageBox;
class WindowMain final : public QMainWindow
{
    Q_OBJECT
public:
    explicit WindowMain(ConfigDate& config, bool offline = false);
    ~WindowMain() override;
    void activate();

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void reload();
    void checkAccounts();
    void addAccount();
    void deleteAccount();
    void defaultAccount();
    void copyCookie(int row);
    void startMonitor(bool live);
    void stopMonitor();
    void setBusy(bool busy, bool live = false);
    void saveRoom();
    void updateBiliStatus();
    int selected() const;
    Json accountAt(int row) const;
    ConfigDate& config_;
    QTableWidget* table_;
    QComboBox *platform_, *room_;
    QLineEdit* selectedName_;
    QPushButton *screenButton_, *streamButton_;
    QCheckBox *autoConfirm_, *autoScreen_, *autoExit_, *probe_;
    QLabel* biliStatus_;
    QMenu* accountsMenu_;
    QPointer<Monitor> monitor_;
    QPointer<QMessageBox> confirmation_;
    bool preparing_ = false, closing_ = false, offline_ = false;
    int generation_ = 0, checkGeneration_ = 0;
    std::shared_ptr<std::atomic_bool> lifetimeCancel_ = std::make_shared<std::atomic_bool>(false);
    std::shared_ptr<std::atomic_bool> prepareCancel_;
};

#pragma once
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <QMessageBox>
#include <optional>
#include "Paths.h"
template<class T>
struct TaskResult
{
    std::optional<T> value;
    QString error;
};
template<class Work, class Done>
void runTask(QWidget* owner, Work work, Done done)
{
    using T = std::invoke_result_t<Work>;
    auto* watcher = new QFutureWatcher<TaskResult<T>>(owner);
    QObject::connect(watcher, &QFutureWatcher<TaskResult<T>>::finished, owner, [owner, watcher, done]() mutable {
        const auto result = watcher->result();
        watcher->deleteLater();
        if (result.value)
            done(*result.value);
        else
        {
            writeLog("background task failed");
            QMessageBox::warning(owner, "错误", result.error);
        }
    });
    watcher->setFuture(QtConcurrent::run([work]() -> TaskResult<T> {
        try
        {
            return { work(), {} };
        }
        catch (const std::exception&)
        {
            return { {}, "操作失败，请查看日志后重试。" };
        }
    }));
}

#include "Paths.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <mutex>
QString Paths::home()
{
    const auto value = qEnvironmentVariable("MHY_SCANNER_HOME");
    if (!value.isEmpty())
        return QDir(value).absolutePath();
    QDir executable(QCoreApplication::applicationDirPath());
    if (executable.dirName() == "app")
    {
        QDir parent(executable);
        parent.cdUp();
        if (QFile::exists(parent.filePath("Config/userinfo.json")))
            return parent.absolutePath();
    }
    return executable.absolutePath();
}
QString Paths::configDir()
{
    return home() + "/Config";
}
QString Paths::models()
{
    const auto local = home() + "/ScanModel";
    return QDir(local).exists() ? local : QCoreApplication::applicationDirPath() + "/ScanModel";
}
void writeLog(const std::string& message)
{
    static std::mutex mutex;
    const std::lock_guard lock(mutex);
    QDir().mkpath(Paths::configDir());
    const auto path = Paths::configDir() + "/scanner.log";
    QFile file(path);
    if (file.size() > 4 * 1024 * 1024)
    {
        QFile::remove(path + ".1");
        file.rename(path + ".1");
        file.setFileName(path);
    }
    if (file.open(QIODevice::WriteOnly | QIODevice::Append))
        file.write(QDateTime::currentDateTime().toString(Qt::ISODate).toUtf8() + " " +
                   QByteArray::fromStdString(message) + "\n");
}

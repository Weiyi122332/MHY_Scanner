#pragma once
#include <QString>
#include <string>
namespace Paths
{
QString home();
QString configDir();
QString models();
}
void writeLog(const std::string& message);

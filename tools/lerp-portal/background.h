#pragma once

#include <QString>
#include <QStringList>

namespace PortalBackground {

QString escapeDesktopExecArg(const QString &arg);
bool enableAutostart(const QString &appId,
                     bool enable,
                     const QStringList &commandline);

} // namespace PortalBackground

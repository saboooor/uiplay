#pragma once

#include <QDir>
#include <QProcess>

// Host tools need their own libraries and plugins, even when launched by an AppImage.
inline void prepareHostEnvironment(QProcess &process)
{
    const QString appDir = QDir::cleanPath(qEnvironmentVariable("APPDIR"));
    if (appDir.isEmpty())
        return;
    const auto bundled = [&appDir](const QString &path) {
        const QString clean = QDir::cleanPath(path);
        return clean == appDir || clean.startsWith(appDir + QLatin1Char('/'));
    };
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    const QStringList pathVariables{QStringLiteral("PATH"), QStringLiteral("LD_LIBRARY_PATH"),
        QStringLiteral("QT_PLUGIN_PATH"), QStringLiteral("QML2_IMPORT_PATH"), QStringLiteral("QML_IMPORT_PATH"),
        QStringLiteral("GST_PLUGIN_PATH"), QStringLiteral("GST_PLUGIN_PATH_1_0"),
        QStringLiteral("GST_PLUGIN_SYSTEM_PATH"), QStringLiteral("GST_PLUGIN_SYSTEM_PATH_1_0")};
    for (const QString &name : pathVariables) {
        QStringList paths = environment.value(name).split(QLatin1Char(':'));
        if (!paths.removeIf(bundled))
            continue;
        if (paths.isEmpty())
            environment.remove(name);
        else
            environment.insert(name, paths.join(QLatin1Char(':')));
    }
    for (const QString &name : {QStringLiteral("GST_PLUGIN_SCANNER"), QStringLiteral("GST_PLUGIN_SCANNER_1_0")})
        if (bundled(environment.value(name)))
            environment.remove(name);
    process.setProcessEnvironment(environment);
}

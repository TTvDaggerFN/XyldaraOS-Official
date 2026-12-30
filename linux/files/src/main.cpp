// SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
// YeeYee Files 0.7.0: file manager for the YeeYeeOS Linux live desktop.
// Lists folders, navigates the file system, previews text and images, and
// copies, moves, renames, and deletes files and folders. The live ISO runs
// from RAM, so changes last only for the session.
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QUrl>

class YeeFilesBackend final : public QObject {
    Q_OBJECT
public:
    Q_INVOKABLE QString homePath() const { return QDir::homePath(); }

    Q_INVOKABLE QString list(const QString &path)
    {
        const QFileInfo info(path);
        if (!info.exists())
            return errorJson(QStringLiteral("Folder not found"));
        if (!info.isDir())
            return errorJson(QStringLiteral("Not a folder"));
        if (!info.isReadable())
            return errorJson(QStringLiteral("Permission denied"));

        const QDir dir(info.absoluteFilePath());
        const QFileInfoList entries = dir.entryInfoList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System,
            QDir::DirsFirst | QDir::Name | QDir::IgnoreCase);
        QJsonArray array;
        for (const QFileInfo &entry : entries) {
            QJsonObject obj;
            obj.insert(QStringLiteral("name"), entry.fileName());
            obj.insert(QStringLiteral("path"), entry.absoluteFilePath());
            obj.insert(QStringLiteral("isDir"), entry.isDir());
            obj.insert(QStringLiteral("isSymlink"), entry.isSymLink());
            obj.insert(QStringLiteral("size"), entry.isDir() ? 0.0 : double(entry.size()));
            obj.insert(QStringLiteral("modified"), entry.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
            obj.insert(QStringLiteral("kind"), kindOf(entry));
            array.append(obj);
        }
        QJsonObject root;
        root.insert(QStringLiteral("path"), dir.absolutePath());
        root.insert(QStringLiteral("parent"), parentOf(dir.absolutePath()));
        root.insert(QStringLiteral("entries"), array);
        return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
    }

    Q_INVOKABLE QString preview(const QString &path)
    {
        const QFileInfo info(path);
        if (!info.exists() || info.isDir())
            return errorJson(QStringLiteral("Nothing to preview."));
        if (info.size() > 512 * 1024) {
            QJsonObject obj;
            obj.insert(QStringLiteral("type"), QStringLiteral("note"));
            obj.insert(QStringLiteral("message"), QStringLiteral("This file is larger than 512 KiB. Preview is off."));
            return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return errorJson(QStringLiteral("Cannot open file (permission denied)."));
        const QByteArray data = file.read(512 * 1024 + 1);

        QJsonObject obj;
        obj.insert(QStringLiteral("name"), info.fileName());
        if (kindOf(info) == QLatin1String("image")) {
            obj.insert(QStringLiteral("type"), QStringLiteral("image"));
            obj.insert(QStringLiteral("url"), QUrl::fromLocalFile(info.absoluteFilePath()).toString());
        } else {
            int control = 0;
            const int checkLen = int(qMin<qsizetype>(data.size(), 4096));
            for (int i = 0; i < checkLen; ++i) {
                const unsigned char c = static_cast<unsigned char>(data.at(i));
                if (c == 0) {
                    control = checkLen;
                    break;
                }
                if (c < 9 || (c > 13 && c < 32))
                    ++control;
            }
            if (checkLen > 0 && control * 10 > checkLen) {
                obj.insert(QStringLiteral("type"), QStringLiteral("binary"));
                obj.insert(QStringLiteral("message"), QStringLiteral("Binary file — no text preview."));
            } else {
                obj.insert(QStringLiteral("type"), QStringLiteral("text"));
                obj.insert(QStringLiteral("content"), QString::fromUtf8(data));
                obj.insert(QStringLiteral("truncated"), info.size() > 512 * 1024);
            }
        }
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

    // Copy a file or folder (with its contents) into destDir.
    Q_INVOKABLE QString copyInto(const QString &path, const QString &destDir)
    {
        const QFileInfo src(path);
        if (!pathExists(src))
            return errorJson(QStringLiteral("Source not found. Refresh the folder."));
        const QFileInfo dest(destDir);
        if (!dest.exists())
            return errorJson(QStringLiteral("Destination folder not found."));
        if (!dest.isDir())
            return errorJson(QStringLiteral("Destination is not a folder."));
        const QString source = src.absoluteFilePath();
        const QString destPath = QDir(dest.absoluteFilePath()).absolutePath();
        if (source == QLatin1String("/"))
            return errorJson(QStringLiteral("Cannot copy the root folder."));
        const bool isDir = src.isDir() && !src.isSymLink();
        if (isDir && isInside(source, destPath))
            return errorJson(QStringLiteral("Cannot copy a folder into itself."));
        if (!QFileInfo(destPath).isWritable())
            return errorJson(QStringLiteral("Permission denied: the folder is read-only."));
        const QString name = src.fileName();
        const QString target = QDir(destPath).filePath(name);
        if (pathExists(QFileInfo(target)))
            return errorJson(QStringLiteral("A file named %1 already exists in that folder.").arg(name));
        const bool copied = isDir ? copyTree(source, target) : QFile::copy(source, target);
        if (!copied) {
            removeTree(target);
            return errorJson(QStringLiteral("Copy failed (permission denied or disk full)."));
        }
        return okJson(QStringLiteral("copy"), source, target);
    }

    // Move a file or folder into destDir (rename, or copy then delete when
    // the destination is on another file system).
    Q_INVOKABLE QString moveInto(const QString &path, const QString &destDir)
    {
        const QFileInfo src(path);
        if (!pathExists(src))
            return errorJson(QStringLiteral("Source not found. Refresh the folder."));
        const QFileInfo dest(destDir);
        if (!dest.exists())
            return errorJson(QStringLiteral("Destination folder not found."));
        if (!dest.isDir())
            return errorJson(QStringLiteral("Destination is not a folder."));
        const QString source = src.absoluteFilePath();
        const QString destPath = QDir(dest.absoluteFilePath()).absolutePath();
        if (source == QLatin1String("/"))
            return errorJson(QStringLiteral("Cannot move the root folder."));
        const bool isDir = src.isDir() && !src.isSymLink();
        if (isDir && isInside(source, destPath))
            return errorJson(QStringLiteral("Cannot move a folder into itself."));
        const QString name = src.fileName();
        const QString target = QDir(destPath).filePath(name);
        if (target == source)
            return errorJson(QStringLiteral("The item is already in that folder."));
        if (pathExists(QFileInfo(target)))
            return errorJson(QStringLiteral("A file named %1 already exists in that folder.").arg(name));
        if (!QFileInfo(destPath).isWritable() || !QFileInfo(src.absolutePath()).isWritable())
            return errorJson(QStringLiteral("Permission denied: the folder is read-only."));
        bool moved = QFile::rename(source, target);
        if (!moved) {
            const bool copied = isDir ? copyTree(source, target) : QFile::copy(source, target);
            if (copied && removeTree(source)) {
                moved = true;
            } else {
                removeTree(target);
            }
        }
        if (!moved)
            return errorJson(QStringLiteral("Move failed (permission denied or disk full)."));
        return okJson(QStringLiteral("move"), source, target);
    }

    // Rename a file or folder inside its current folder.
    Q_INVOKABLE QString renameEntry(const QString &path, const QString &newName)
    {
        const QFileInfo src(path);
        if (!pathExists(src))
            return errorJson(QStringLiteral("Source not found. Refresh the folder."));
        const QString source = src.absoluteFilePath();
        if (source == QLatin1String("/"))
            return errorJson(QStringLiteral("Cannot rename the root folder."));
        const QString name = newName.trimmed();
        if (name.isEmpty())
            return errorJson(QStringLiteral("Type a name."));
        if (name == QLatin1String(".") || name == QLatin1String("..") || name.contains(QLatin1Char('/')))
            return errorJson(QStringLiteral("A name cannot be . or .. and cannot contain /."));
        if (name.toUtf8().size() > 255)
            return errorJson(QStringLiteral("The name is too long."));
        if (name == src.fileName())
            return okJson(QStringLiteral("rename"), source, source);
        const QString target = QDir(src.absolutePath()).filePath(name);
        if (pathExists(QFileInfo(target)))
            return errorJson(QStringLiteral("A file named %1 already exists in this folder.").arg(name));
        if (!QFileInfo(src.absolutePath()).isWritable())
            return errorJson(QStringLiteral("Permission denied: the folder is read-only."));
        if (!QFile::rename(source, target))
            return errorJson(QStringLiteral("Rename failed (permission denied)."));
        return okJson(QStringLiteral("rename"), source, target);
    }

    // Delete a file or a folder with all of its contents.
    Q_INVOKABLE QString removeEntry(const QString &path)
    {
        const QFileInfo src(path);
        if (!pathExists(src))
            return errorJson(QStringLiteral("Source not found. Refresh the folder."));
        const QString source = src.absoluteFilePath();
        if (source == QLatin1String("/"))
            return errorJson(QStringLiteral("Cannot delete the root folder."));
        if (!QFileInfo(src.absolutePath()).isWritable())
            return errorJson(QStringLiteral("Permission denied: the folder is read-only."));
        if (!removeTree(source))
            return errorJson(QStringLiteral("Delete failed (permission denied)."));
        return okJson(QStringLiteral("delete"), source, QString());
    }

    Q_INVOKABLE QString places()
    {
        QJsonArray array;
        auto add = [&array](const QString &name, const QString &path) {
            if (!QFileInfo::exists(path))
                return;
            QJsonObject obj;
            obj.insert(QStringLiteral("name"), name);
            obj.insert(QStringLiteral("path"), path);
            array.append(obj);
        };
        add(QStringLiteral("Home"), QDir::homePath());
        add(QStringLiteral("Root"), QStringLiteral("/"));
        add(QStringLiteral("System config"), QStringLiteral("/etc"));
        add(QStringLiteral("Shared data"), QStringLiteral("/usr/share"));
        add(QStringLiteral("YeeYee"), QStringLiteral("/usr/share/yeeyee"));
        add(QStringLiteral("Temporary"), QStringLiteral("/tmp"));
        add(QStringLiteral("Removable media"), QStringLiteral("/run/media"));
        return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
    }

private:
    static QString errorJson(const QString &message)
    {
        QJsonObject obj;
        obj.insert(QStringLiteral("error"), message);
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

    static QString okJson(const QString &action, const QString &source, const QString &target)
    {
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("action"), action);
        obj.insert(QStringLiteral("source"), source);
        obj.insert(QStringLiteral("target"), target);
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

    // True for existing paths, including symlinks that point nowhere.
    static bool pathExists(const QFileInfo &info)
    {
        return info.exists() || info.isSymLink();
    }

    // True when path is dir itself or below it.
    static bool isInside(const QString &dir, const QString &path)
    {
        if (path == dir)
            return true;
        return path.startsWith(dir + QLatin1Char('/'));
    }

    // Recursively copy a folder; symlinks are copied as links.
    static bool copyTree(const QString &sourceDir, const QString &targetDir)
    {
        if (!QDir().mkpath(targetDir))
            return false;
        const QDir dir(sourceDir);
        const QFileInfoList entries = dir.entryInfoList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System,
            QDir::DirsFirst | QDir::Name);
        for (const QFileInfo &entry : entries) {
            const QString dst = QDir(targetDir).filePath(entry.fileName());
            if (entry.isSymLink()) {
                if (!QFile::link(entry.symLinkTarget(), dst))
                    return false;
            } else if (entry.isDir()) {
                if (!copyTree(entry.absoluteFilePath(), dst))
                    return false;
            } else if (!QFile::copy(entry.absoluteFilePath(), dst)) {
                return false;
            }
        }
        return true;
    }

    // Delete a file, a symlink, or a folder with all of its contents.
    static bool removeTree(const QString &path)
    {
        const QFileInfo info(path);
        if (!pathExists(info))
            return true;
        if (info.isDir() && !info.isSymLink())
            return QDir(path).removeRecursively();
        return QFile::remove(path);
    }

    static QString kindOf(const QFileInfo &info)
    {
        if (info.isDir())
            return QStringLiteral("folder");
        const QString suffix = info.suffix().toLower();
        static const QStringList images = {
            QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("gif"),
            QStringLiteral("bmp"), QStringLiteral("webp"), QStringLiteral("svg")};
        if (images.contains(suffix))
            return QStringLiteral("image");
        static const QStringList texts = {
            QStringLiteral("txt"), QStringLiteral("md"), QStringLiteral("conf"), QStringLiteral("cfg"),
            QStringLiteral("ini"), QStringLiteral("json"), QStringLiteral("xml"), QStringLiteral("yaml"),
            QStringLiteral("yml"), QStringLiteral("log"), QStringLiteral("sh"), QStringLiteral("service"),
            QStringLiteral("desktop"), QStringLiteral("list"), QStringLiteral("network"),
            QStringLiteral("sources"), QStringLiteral("toml"), QStringLiteral("qml"), QStringLiteral("cpp"),
            QStringLiteral("h"), QStringLiteral("c"), QStringLiteral("css"), QStringLiteral("html"),
            QStringLiteral("js"), QStringLiteral("py")};
        if (texts.contains(suffix))
            return QStringLiteral("text");
        if (suffix.isEmpty() && info.size() <= 128 * 1024)
            return QStringLiteral("text");
        return QStringLiteral("file");
    }

    static QString parentOf(const QString &path)
    {
        if (path == QLatin1String("/"))
            return QString();
        const int slash = path.lastIndexOf(QLatin1Char('/'));
        if (slash <= 0)
            return QStringLiteral("/");
        return path.left(slash);
    }
};

int main(int argc, char **argv)
{
    // Find --list PATH in the raw arguments before any GUI application is
    // created, so the command works on a console without a display.
    int listPathIndex = -1;
    for (int i = 1; i + 1 < argc; ++i) {
        if (qstrcmp(argv[i], "--list") == 0) {
            listPathIndex = i + 1;
            break;
        }
    }
    if (listPathIndex >= 0) {
        QCoreApplication app(argc, argv);
        YeeFilesBackend backend;
        const QByteArray json = backend.list(QString::fromLocal8Bit(argv[listPathIndex])).toUtf8();
        fwrite(json.constData(), 1, size_t(json.size()), stdout);
        fputc('\n', stdout);
        return 0;
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("yee-files"));
    app.setApplicationDisplayName(QStringLiteral("YeeYee Files"));
    app.setApplicationVersion(QStringLiteral("0.7.0"));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    YeeFilesBackend backend;

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    const QString qmlDir = qEnvironmentVariable(
        "YEE_FILES_QML", QStringLiteral("/usr/share/yeeyee/files"));
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("files"), &backend);

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "yee-files: failed to load" << url.toString();
                QCoreApplication::exit(2);
            }
        },
        Qt::QueuedConnection);

    engine.load(url);
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "yee-files: no root window for" << url.toString();
        return 2;
    }
    return app.exec();
}

#include "main.moc"

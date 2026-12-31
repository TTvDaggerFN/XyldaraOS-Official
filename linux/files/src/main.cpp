// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Files 0.7.0: file manager for the XYLDARA OS live desktop.
// Lists folders, navigates the file system, previews text and images, copies,
// moves, renames, trashes, deletes, creates folders, searches below the open
// folder, and undoes operations on files and folders (single or multi-select).
// Trashed items go to the freedesktop Trash
// under ~/.local/share/Trash with a .trashinfo file. Delete moves the item to
// a session undo area (~/.local/share/xyldara-files/undo) so Undo can restore
// it; the area is removed when the app exits. The live ISO runs from RAM, so
// changes last only for the session.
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

class XyldaraFilesBackend final : public QObject {
    Q_OBJECT
public:
    // The GUI instance owns the session undo area and removes it on exit; the
    // --list CLI instance must not touch it.
    void enableSessionUndoArea() { m_ownsUndoArea = true; }
    ~XyldaraFilesBackend() override
    {
        if (m_ownsUndoArea)
            removeTree(undoRoot());
    }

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

    // Copy one item into destDir. Kept for single-item callers.
    Q_INVOKABLE QString copyInto(const QString &path, const QString &destDir)
    {
        return copyPaths(pathsJson(QStringList{path}), destDir, false);
    }
    Q_INVOKABLE QString copyIntoOverwrite(const QString &path, const QString &destDir)
    {
        return copyPaths(pathsJson(QStringList{path}), destDir, true);
    }
    // Move one item into destDir. Kept for single-item callers.
    Q_INVOKABLE QString moveInto(const QString &path, const QString &destDir)
    {
        return movePaths(pathsJson(QStringList{path}), destDir, false);
    }
    Q_INVOKABLE QString moveIntoOverwrite(const QString &path, const QString &destDir)
    {
        return movePaths(pathsJson(QStringList{path}), destDir, true);
    }
    Q_INVOKABLE QString removeEntry(const QString &path)
    {
        return removePaths(pathsJson(QStringList{path}));
    }
    Q_INVOKABLE QString trashEntry(const QString &path)
    {
        return trashPaths(pathsJson(QStringList{path}));
    }

    // Copy every item in pathsJson (a JSON array of absolute paths) into
    // destDir. With overwrite=false, an existing target stops the whole batch
    // and returns {"error":..., "exists":true, "name":...}; with overwrite=true
    // the existing target is moved to the Trash first and can be restored by
    // undo. One undo record covers the whole batch.
    Q_INVOKABLE QString copyPaths(const QString &paths, const QString &destDir, bool overwrite)
    {
        const QStringList items = parsePaths(paths);
        if (items.isEmpty())
            return errorJson(QStringLiteral("Select an item first."));
        const QFileInfo dest(destDir);
        if (!dest.exists())
            return errorJson(QStringLiteral("Destination folder not found."));
        if (!dest.isDir())
            return errorJson(QStringLiteral("Destination is not a folder."));
        const QString destPath = QDir(dest.absoluteFilePath()).absolutePath();
        for (const QString &p : items) {
            const QFileInfo src(p);
            if (!pathExists(src))
                return errorJson(QStringLiteral("Source not found. Refresh the folder."));
            const QString source = src.absoluteFilePath();
            if (source == QLatin1String("/"))
                return errorJson(QStringLiteral("Cannot copy the root folder."));
            const bool isDir = src.isDir() && !src.isSymLink();
            if (isDir && isInside(source, destPath))
                return errorJson(QStringLiteral("Cannot copy a folder into itself."));
            if (!QFileInfo(destPath).isWritable())
                return errorJson(QStringLiteral("Permission denied: the folder is read-only."));
            const QString target = QDir(destPath).filePath(src.fileName());
            if (target == source)
                return errorJson(QStringLiteral("The item is already in that folder."));
            if (pathExists(QFileInfo(target)) && !overwrite)
                return existsJson(src.fileName(), destPath);
        }
        const bool replace = overwrite && batchHasConflict(items, destPath);
        QList<UndoStep> steps;
        QStringList sources;
        QStringList targets;
        for (const QString &p : items) {
            const QFileInfo src(p);
            const QString source = src.absoluteFilePath();
            const bool isDir = src.isDir() && !src.isSymLink();
            const QString target = QDir(destPath).filePath(src.fileName());
            QString trashedOld;
            if (pathExists(QFileInfo(target))) {
                QString terr;
                trashedOld = trashPath(target, &terr);
                if (trashedOld.isEmpty()) {
                    pushUndoIfAny(QStringLiteral("copy"), steps, sources);
                    return errorJson(terr.isEmpty() ? QStringLiteral("Copy failed (permission denied or disk full).") : terr);
                }
            }
            const bool copied = isDir ? copyTree(source, target) : QFile::copy(source, target);
            if (!copied) {
                removeTree(target);
                if (!trashedOld.isEmpty()) {
                    QString uerr;
                    untrash(trashedOld, target, &uerr);
                }
                pushUndoIfAny(QStringLiteral("copy"), steps, sources);
                return errorJson(QStringLiteral("Copy failed (permission denied or disk full)."));
            }
            steps.append(UndoStep{QStringLiteral("copy"), source, target});
            if (!trashedOld.isEmpty())
                steps.append(UndoStep{QStringLiteral("restore"), target, trashedOld});
            sources.append(source);
            targets.append(target);
        }
        const QString verb = replace ? QStringLiteral("replace") : QStringLiteral("copy");
        const QString label = labelFor(verb, sources);
        pushUndo(label, steps);
        return batchOk(verb, sources, targets, label, replace);
    }

    // Move every item in pathsJson into destDir. Same conflict and overwrite
    // rules as copyPaths; the undo record moves the items back.
    Q_INVOKABLE QString movePaths(const QString &paths, const QString &destDir, bool overwrite)
    {
        const QStringList items = parsePaths(paths);
        if (items.isEmpty())
            return errorJson(QStringLiteral("Select an item first."));
        const QFileInfo dest(destDir);
        if (!dest.exists())
            return errorJson(QStringLiteral("Destination folder not found."));
        if (!dest.isDir())
            return errorJson(QStringLiteral("Destination is not a folder."));
        const QString destPath = QDir(dest.absoluteFilePath()).absolutePath();
        for (const QString &p : items) {
            const QFileInfo src(p);
            if (!pathExists(src))
                return errorJson(QStringLiteral("Source not found. Refresh the folder."));
            const QString source = src.absoluteFilePath();
            if (source == QLatin1String("/"))
                return errorJson(QStringLiteral("Cannot move the root folder."));
            const bool isDir = src.isDir() && !src.isSymLink();
            if (isDir && isInside(source, destPath))
                return errorJson(QStringLiteral("Cannot move a folder into itself."));
            const QString target = QDir(destPath).filePath(src.fileName());
            if (target == source)
                return errorJson(QStringLiteral("The item is already in that folder."));
            if (!QFileInfo(destPath).isWritable() || !QFileInfo(src.absolutePath()).isWritable())
                return errorJson(QStringLiteral("Permission denied: the folder is read-only."));
            if (pathExists(QFileInfo(target)) && !overwrite)
                return existsJson(src.fileName(), destPath);
        }
        const bool replace = overwrite && batchHasConflict(items, destPath);
        QList<UndoStep> steps;
        QStringList sources;
        QStringList targets;
        for (const QString &p : items) {
            const QFileInfo src(p);
            const QString source = src.absoluteFilePath();
            const bool isDir = src.isDir() && !src.isSymLink();
            const QString target = QDir(destPath).filePath(src.fileName());
            QString trashedOld;
            if (pathExists(QFileInfo(target))) {
                QString terr;
                trashedOld = trashPath(target, &terr);
                if (trashedOld.isEmpty()) {
                    pushUndoIfAny(QStringLiteral("move"), steps, sources);
                    return errorJson(terr.isEmpty() ? QStringLiteral("Move failed (permission denied or disk full).") : terr);
                }
            }
            bool moved = QFile::rename(source, target);
            if (!moved) {
                const bool copied = isDir ? copyTree(source, target) : QFile::copy(source, target);
                if (copied && removeTree(source))
                    moved = true;
                else
                    removeTree(target);
            }
            if (!moved) {
                if (!trashedOld.isEmpty()) {
                    QString uerr;
                    untrash(trashedOld, target, &uerr);
                }
                pushUndoIfAny(QStringLiteral("move"), steps, sources);
                return errorJson(QStringLiteral("Move failed (permission denied or disk full)."));
            }
            steps.append(UndoStep{QStringLiteral("move"), source, target});
            if (!trashedOld.isEmpty())
                steps.append(UndoStep{QStringLiteral("restore"), target, trashedOld});
            sources.append(source);
            targets.append(target);
        }
        const QString verb = replace ? QStringLiteral("replace") : QStringLiteral("move");
        const QString label = labelFor(verb, sources);
        pushUndo(label, steps);
        return batchOk(verb, sources, targets, label, replace);
    }

    // Move every item in pathsJson to the Trash (freedesktop layout:
    // ~/.local/share/Trash/files/<name> plus info/<name>.trashinfo).
    Q_INVOKABLE QString trashPaths(const QString &paths)
    {
        const QStringList items = parsePaths(paths);
        if (items.isEmpty())
            return errorJson(QStringLiteral("Select an item first."));
        for (const QString &p : items) {
            const QFileInfo src(p);
            if (!pathExists(src))
                return errorJson(QStringLiteral("Source not found. Refresh the folder."));
            const QString source = src.absoluteFilePath();
            if (source == QLatin1String("/"))
                return errorJson(QStringLiteral("Cannot trash the root folder."));
            if (isInside(trashRoot(), source))
                return errorJson(QStringLiteral("This item is already in the Trash."));
            if (!QFileInfo(src.absolutePath()).isWritable())
                return errorJson(QStringLiteral("Permission denied: the folder is read-only."));
        }
        QList<UndoStep> steps;
        QStringList sources;
        QStringList targets;
        for (const QString &p : items) {
            const QFileInfo src(p);
            const QString source = src.absoluteFilePath();
            QString terr;
            const QString trashFile = trashPath(source, &terr);
            if (trashFile.isEmpty()) {
                pushUndoIfAny(QStringLiteral("trash"), steps, sources);
                return errorJson(terr.isEmpty() ? QStringLiteral("Cannot move the item to the Trash.") : terr);
            }
            steps.append(UndoStep{QStringLiteral("trash"), source, trashFile});
            sources.append(source);
            targets.append(trashFile);
        }
        const QString label = labelFor(QStringLiteral("trash"), sources);
        pushUndo(label, steps);
        return batchOk(QStringLiteral("trash"), sources, targets, label, false);
    }

    // Delete every item in pathsJson. Each item moves to the session undo area
    // first, so Undo can restore it until the app exits (or the record leaves
    // the undo stack). Items do not go to the freedesktop Trash.
    Q_INVOKABLE QString removePaths(const QString &paths)
    {
        const QStringList items = parsePaths(paths);
        if (items.isEmpty())
            return errorJson(QStringLiteral("Select an item first."));
        for (const QString &p : items) {
            const QFileInfo src(p);
            if (!pathExists(src))
                return errorJson(QStringLiteral("Source not found. Refresh the folder."));
            const QString source = src.absoluteFilePath();
            if (source == QLatin1String("/"))
                return errorJson(QStringLiteral("Cannot delete the root folder."));
            if (!QFileInfo(src.absolutePath()).isWritable())
                return errorJson(QStringLiteral("Permission denied: the folder is read-only."));
        }
        QList<UndoStep> steps;
        QStringList sources;
        QStringList targets;
        for (const QString &p : items) {
            const QString source = QFileInfo(p).absoluteFilePath();
            QString derr;
            const QString held = deletePath(source, &derr);
            if (held.isEmpty()) {
                pushUndoIfAny(QStringLiteral("delete"), steps, sources);
                return errorJson(derr.isEmpty() ? QStringLiteral("Delete failed (permission denied).") : derr);
            }
            steps.append(UndoStep{QStringLiteral("delete"), source, held});
            sources.append(source);
            targets.append(held);
        }
        const QString label = labelFor(QStringLiteral("delete"), sources);
        pushUndo(label, steps);
        return batchOk(QStringLiteral("delete"), sources, targets, label, false);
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
        pushUndo(QStringLiteral("rename of ") + src.fileName(),
                 {UndoStep{QStringLiteral("rename"), source, target}});
        return okJson(QStringLiteral("rename"), source, target);
    }

    // Create a new folder inside dir. Undo removes the folder again while it
    // is empty.
    Q_INVOKABLE QString makeFolder(const QString &dir, const QString &newName)
    {
        const QFileInfo root(dir);
        if (!root.exists() || !root.isDir())
            return errorJson(QStringLiteral("Folder not found"));
        const QString folder = QDir(root.absoluteFilePath()).absolutePath();
        const QString name = newName.trimmed();
        if (name.isEmpty())
            return errorJson(QStringLiteral("Type a name."));
        if (name == QLatin1String(".") || name == QLatin1String("..") || name.contains(QLatin1Char('/')))
            return errorJson(QStringLiteral("A name cannot be . or .. and cannot contain /."));
        if (name.toUtf8().size() > 255)
            return errorJson(QStringLiteral("The name is too long."));
        if (!QFileInfo(folder).isWritable())
            return errorJson(QStringLiteral("Permission denied: the folder is read-only."));
        const QString target = QDir(folder).filePath(name);
        if (pathExists(QFileInfo(target)))
            return errorJson(QStringLiteral("A file named %1 already exists in this folder.").arg(name));
        if (!QDir(folder).mkdir(name))
            return errorJson(QStringLiteral("Cannot create the folder (permission denied)."));
        pushUndo(QStringLiteral("new folder of ") + name,
                 {UndoStep{QStringLiteral("mkdir"), folder, target}});
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("action"), QStringLiteral("newfolder"));
        obj.insert(QStringLiteral("source"), folder);
        obj.insert(QStringLiteral("target"), target);
        obj.insert(QStringLiteral("name"), name);
        obj.insert(QStringLiteral("error"), QString());
        return compact(obj);
    }

    // Search below dir for entries whose name contains query (case-insensitive).
    // Symlinked folders, /proc, /sys, /dev, the Trash, and the session undo
    // area are skipped; the walk stops after 200 results or 4000 folders.
    Q_INVOKABLE QString search(const QString &dir, const QString &queryIn)
    {
        const QFileInfo root(dir);
        if (!root.exists() || !root.isDir())
            return errorJson(QStringLiteral("Folder not found"));
        const QString query = queryIn.trimmed();
        if (query.isEmpty())
            return errorJson(QStringLiteral("Type a search text."));
        QJsonArray array;
        int visited = 0;
        bool truncated = false;
        const QString startDir = QDir(root.absoluteFilePath()).absolutePath();
        searchWalk(startDir, query, 0, &array, &visited, &truncated);
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("query"), query);
        obj.insert(QStringLiteral("root"), startDir);
        obj.insert(QStringLiteral("count"), array.size());
        obj.insert(QStringLiteral("truncated"), truncated);
        obj.insert(QStringLiteral("entries"), array);
        return compact(obj);
    }

    Q_INVOKABLE bool canUndo() const { return !m_undo.isEmpty(); }

    // Reverse the last undoable operation (copy, move, rename, trash, delete,
    // or a replace: the new item is removed or moved back, the replaced item
    // comes back from the Trash, and a deleted item comes back from the
    // session undo area).
    Q_INVOKABLE QString undoLast()
    {
        if (m_undo.isEmpty())
            return errorJson(QStringLiteral("Nothing to undo."));
        const UndoRecord rec = m_undo.takeLast();
        QString restored;
        for (const UndoStep &s : rec.steps) {
            QString err;
            if (s.kind == QLatin1String("copy")) {
                if (pathExists(QFileInfo(s.b)) && !removeTree(s.b))
                    err = QStringLiteral("Cannot undo: the copied item could not be removed.");
            } else if (s.kind == QLatin1String("move") || s.kind == QLatin1String("rename")
                       || s.kind == QLatin1String("delete")) {
                if (pathExists(QFileInfo(s.a))) {
                    err = QStringLiteral("Cannot undo: %1 already exists.").arg(QFileInfo(s.a).fileName());
                } else {
                    err = movePath(s.b, s.a);
                    if (err.isEmpty())
                        restored = s.a;
                }
            } else if (s.kind == QLatin1String("mkdir")) {
                // Remove a new folder again, but only while it is empty.
                if (pathExists(QFileInfo(s.b)) && !QDir().rmdir(s.b))
                    err = QStringLiteral("Cannot undo: the new folder is not empty.");
                else
                    restored = s.a;
            } else if (s.kind == QLatin1String("trash") || s.kind == QLatin1String("restore")) {
                // Restore from the Trash and remove the .trashinfo file.
                QString uerr;
                err = untrash(s.b, s.a, &uerr);
                if (err.isEmpty())
                    restored = s.a;
            }
            if (!err.isEmpty())
                return errorJson(err);
        }
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("action"), QStringLiteral("undo"));
        obj.insert(QStringLiteral("label"), rec.label);
        obj.insert(QStringLiteral("source"), restored);
        obj.insert(QStringLiteral("target"), restored);
        obj.insert(QStringLiteral("error"), QString());
        return compact(obj);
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
        add(QStringLiteral("Xyldara"), QStringLiteral("/usr/share/xyldara"));
        add(QStringLiteral("Temporary"), QStringLiteral("/tmp"));
        add(QStringLiteral("Removable media"), QStringLiteral("/run/media"));
        return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
    }

private:
    struct UndoStep {
        QString kind;   // copy, move, rename, trash, delete, mkdir, restore
        QString a;      // source / original path (the place undo restores)
        QString b;      // target / Trash file path / undo-area path (where the item is now)
    };
    struct UndoRecord {
        QString label;
        QList<UndoStep> steps;
    };
    QList<UndoRecord> m_undo;
    bool m_ownsUndoArea = false;

    static QString compact(const QJsonObject &obj)
    {
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

    static QString errorJson(const QString &message)
    {
        QJsonObject obj;
        obj.insert(QStringLiteral("error"), message);
        return compact(obj);
    }

    static QString okJson(const QString &action, const QString &source, const QString &target)
    {
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("action"), action);
        obj.insert(QStringLiteral("source"), source);
        obj.insert(QStringLiteral("target"), target);
        return compact(obj);
    }

    static QString existsJson(const QString &name, const QString &destDir)
    {
        QJsonObject obj;
        obj.insert(QStringLiteral("error"),
                   QStringLiteral("A file named %1 already exists in that folder.").arg(name));
        obj.insert(QStringLiteral("exists"), true);
        obj.insert(QStringLiteral("name"), name);
        obj.insert(QStringLiteral("dest"), destDir);
        return compact(obj);
    }

    static QString batchOk(const QString &action, const QStringList &sources,
                           const QStringList &targets, const QString &label, bool replaced)
    {
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("action"), action);
        obj.insert(QStringLiteral("count"), sources.size());
        obj.insert(QStringLiteral("source"), sources.value(0));
        obj.insert(QStringLiteral("target"), targets.value(0));
        obj.insert(QStringLiteral("name"), QFileInfo(sources.value(0)).fileName());
        obj.insert(QStringLiteral("label"), label);
        obj.insert(QStringLiteral("replaced"), replaced);
        QJsonArray s;
        for (const QString &p : sources)
            s.append(p);
        QJsonArray t;
        for (const QString &p : targets)
            t.append(p);
        obj.insert(QStringLiteral("sources"), s);
        obj.insert(QStringLiteral("targets"), t);
        return compact(obj);
    }

    static QString pathsJson(const QStringList &paths)
    {
        QJsonArray arr;
        for (const QString &p : paths)
            arr.append(p);
        return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    }

    static QStringList parsePaths(const QString &json)
    {
        QStringList out;
        const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
        if (doc.isArray()) {
            for (const QJsonValue &v : doc.array()) {
                const QString s = v.toString();
                if (!s.isEmpty())
                    out.append(s);
            }
        } else if (doc.isObject()) {
            const QString s = doc.object().value(QStringLiteral("path")).toString();
            if (!s.isEmpty())
                out.append(s);
        }
        return out;
    }

    static QString labelFor(const QString &verb, const QStringList &sources)
    {
        if (sources.size() == 1)
            return verb + QStringLiteral(" of ") + QFileInfo(sources.value(0)).fileName();
        return verb + QStringLiteral(" of ") + QString::number(sources.size()) + QStringLiteral(" items");
    }

    // True when at least one item of the batch already exists in destPath.
    static bool batchHasConflict(const QStringList &items, const QString &destPath)
    {
        for (const QString &p : items) {
            const QFileInfo src(p);
            if (pathExists(QFileInfo(QDir(destPath).filePath(src.fileName()))))
                return true;
        }
        return false;
    }

    void pushUndo(const QString &label, const QList<UndoStep> &steps)
    {
        if (steps.isEmpty())
            return;
        UndoRecord rec;
        rec.label = label;
        rec.steps = steps;
        m_undo.append(rec);
        while (m_undo.size() > 50) {
            const UndoRecord old = m_undo.takeFirst();
            for (const UndoStep &s : old.steps) {
                if (s.kind == QLatin1String("delete"))
                    removeTree(s.b);
            }
        }
    }

    void pushUndoIfAny(const QString &verb, const QList<UndoStep> &steps, const QStringList &sources)
    {
        if (!steps.isEmpty())
            pushUndo(labelFor(verb, sources), steps);
    }

    static QString trashRoot()
    {
        return QDir(QDir::homePath()).filePath(QStringLiteral(".local/share/Trash"));
    }

    // Session-only holding area for items removed with Delete.
    static QString undoRoot()
    {
        return QDir(QDir::homePath()).filePath(QStringLiteral(".local/share/xyldara-files/undo"));
    }

    // Move path into the session undo area so Undo can restore it. Returns
    // the holding path, or an empty string with *error set.
    static QString deletePath(const QString &path, QString *error)
    {
        const QFileInfo info(path);
        const QString root = undoRoot();
        if (!QDir().mkpath(root)) {
            if (error)
                *error = QStringLiteral("Cannot create the session undo folder.");
            return QString();
        }
        const QString base = info.fileName();
        QString name = base;
        for (int n = 2; pathExists(QFileInfo(QDir(root).filePath(name))); ++n)
            name = base + QLatin1Char('.') + QString::number(n);
        const QString held = QDir(root).filePath(name);
        const QString err = movePath(info.absoluteFilePath(), held);
        if (!err.isEmpty()) {
            if (error)
                *error = err;
            return QString();
        }
        return held;
    }

    static QString trashInfoPath(const QString &trashFile)
    {
        const QFileInfo fi(trashFile);
        return QDir(trashRoot()).filePath(QStringLiteral("info/") + fi.fileName() + QStringLiteral(".trashinfo"));
    }

    // Move a file or folder to target, which must not exist yet. Returns an
    // empty string on success, or an error message.
    static QString movePath(const QString &from, const QString &to)
    {
        if (!pathExists(QFileInfo(from)))
            return QStringLiteral("The item no longer exists.");
        if (pathExists(QFileInfo(to)))
            return QStringLiteral("An item with that name already exists.");
        if (!QDir().mkpath(QFileInfo(to).absolutePath()))
            return QStringLiteral("Permission denied: the folder is read-only.");
        bool moved = QFile::rename(from, to);
        if (!moved) {
            const QFileInfo fi(from);
            const bool isDir = fi.isDir() && !fi.isSymLink();
            const bool copied = isDir ? copyTree(from, to) : QFile::copy(from, to);
            if (copied && removeTree(from))
                moved = true;
            else
                removeTree(to);
        }
        if (!moved)
            return QStringLiteral("Operation failed (permission denied or disk full).");
        return QString();
    }

    // Move path into ~/.local/share/Trash and write its .trashinfo file.
    // Returns the Trash file path, or an empty string with *error set.
    static QString trashPath(const QString &path, QString *error)
    {
        const QFileInfo info(path);
        const QString filesDir = QDir(trashRoot()).filePath(QStringLiteral("files"));
        const QString infoDir = QDir(trashRoot()).filePath(QStringLiteral("info"));
        if (!QDir().mkpath(filesDir) || !QDir().mkpath(infoDir)) {
            if (error)
                *error = QStringLiteral("Cannot create the Trash folder.");
            return QString();
        }
        const QString base = info.fileName();
        QString name = base;
        for (int n = 2; pathExists(QFileInfo(QDir(filesDir).filePath(name)))
                        || QFileInfo::exists(QDir(infoDir).filePath(name + QStringLiteral(".trashinfo")));
             ++n) {
            name = base + QLatin1Char('.') + QString::number(n);
        }
        const QString trashFile = QDir(filesDir).filePath(name);
        const QString moveErr = movePath(info.absoluteFilePath(), trashFile);
        if (!moveErr.isEmpty()) {
            if (error)
                *error = moveErr;
            return QString();
        }
        const QString infoFile = QDir(infoDir).filePath(name + QStringLiteral(".trashinfo"));
        QFile meta(infoFile);
        if (!meta.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            movePath(trashFile, info.absoluteFilePath());
            if (error)
                *error = QStringLiteral("Cannot write the Trash info file.");
            return QString();
        }
        const QString text = QStringLiteral("[Trash Info]\nPath=") + info.absoluteFilePath()
                             + QStringLiteral("\nDeletionDate=")
                             + QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd'T'HH:mm:ss"))
                             + QLatin1Char('\n');
        meta.write(text.toUtf8());
        meta.close();
        return trashFile;
    }

    // Move a Trashed item back to dest and remove its .trashinfo file.
    // Returns an empty string on success, or an error message.
    static QString untrash(const QString &trashFile, const QString &dest, QString *error)
    {
        if (!pathExists(QFileInfo(trashFile))) {
            const QString msg = QStringLiteral("The Trashed item is gone.");
            if (error)
                *error = msg;
            return msg;
        }
        if (pathExists(QFileInfo(dest))) {
            const QString msg = QStringLiteral("Cannot restore %1: the original location is in use.")
                                    .arg(QFileInfo(dest).fileName());
            if (error)
                *error = msg;
            return msg;
        }
        const QString err = movePath(trashFile, dest);
        if (!err.isEmpty()) {
            if (error)
                *error = err;
            return err;
        }
        QFile::remove(trashInfoPath(trashFile));
        return QString();
    }

    // Recursive folder walk for search(); appends matching entries with the
    // folder that holds them so the UI can show and open the location.
    static void searchWalk(const QString &folder, const QString &query, int depth,
                           QJsonArray *out, int *visited, bool *truncated)
    {
        if (*visited >= 4000 || depth > 12 || out->size() >= 200) {
            *truncated = true;
            return;
        }
        ++(*visited);
        const QDir dir(folder);
        const QFileInfoList entries = dir.entryInfoList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System,
            QDir::DirsFirst | QDir::Name | QDir::IgnoreCase);
        for (const QFileInfo &entry : entries) {
            if (out->size() >= 200) {
                *truncated = true;
                return;
            }
            const QString abs = entry.absoluteFilePath();
            if (entry.fileName().contains(query, Qt::CaseInsensitive)) {
                QJsonObject obj;
                obj.insert(QStringLiteral("name"), entry.fileName());
                obj.insert(QStringLiteral("path"), abs);
                obj.insert(QStringLiteral("folder"), folder);
                obj.insert(QStringLiteral("isDir"), entry.isDir());
                obj.insert(QStringLiteral("isSymlink"), entry.isSymLink());
                obj.insert(QStringLiteral("size"), entry.isDir() ? 0.0 : double(entry.size()));
                obj.insert(QStringLiteral("modified"), entry.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
                obj.insert(QStringLiteral("kind"), kindOf(entry));
                out->append(obj);
            }
            if (!entry.isDir() || entry.isSymLink() || !entry.isReadable())
                continue;
            if (abs == QLatin1String("/proc") || abs == QLatin1String("/sys") || abs == QLatin1String("/dev"))
                continue;
            if (isInside(trashRoot(), abs) || isInside(undoRoot(), abs))
                continue;
            searchWalk(abs, query, depth + 1, out, visited, truncated);
        }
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
        XyldaraFilesBackend backend;
        const QByteArray json = backend.list(QString::fromLocal8Bit(argv[listPathIndex])).toUtf8();
        fwrite(json.constData(), 1, size_t(json.size()), stdout);
        fputc('\n', stdout);
        return 0;
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-files"));
    app.setApplicationDisplayName(QStringLiteral("Xyldara Files"));
    app.setApplicationVersion(QStringLiteral("0.7.0"));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    XyldaraFilesBackend backend;
    backend.enableSessionUndoArea();

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    QString qmlDir = qEnvironmentVariable("XYLDARA_FILES_QML");
    if (qmlDir.isEmpty())
        qmlDir = qEnvironmentVariable("YEE_FILES_QML"); // legacy name
    if (qmlDir.isEmpty())
        qmlDir = QStringLiteral("/usr/share/xyldara/files");
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("files"), &backend);

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "xyldara-files: failed to load" << url.toString();
                QCoreApplication::exit(2);
            }
        },
        Qt::QueuedConnection);

    engine.load(url);
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "xyldara-files: no root window for" << url.toString();
        return 2;
    }
    return app.exec();
}

#include "main.moc"

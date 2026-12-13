#pragma once

#include <QDir>
#include <QRegularExpression>
#include <QStorageInfo>

#include <sys/stat.h>

#include "src/common.h"

namespace checks {
inline bool matches(const QString &value, const QString &pattern) {
    return QRegularExpression(QRegularExpression::anchoredPattern(pattern)).match(value).hasMatch();
}

inline bool device(const QString &path) {
    struct stat status {};
    const QString real = QFileInfo(path).canonicalFilePath();
    return path.startsWith("/dev/") && QDir::cleanPath(path) == path && real.startsWith("/dev/")
           && stat(QFile::encodeName(real).constData(), &status) == 0 && S_ISBLK(status.st_mode);
}

inline bool mapping(const QString &name) {
    return matches(name, "luks-[a-fA-F0-9]{8}(?:-[a-fA-F0-9]{4}){3}-[a-fA-F0-9]{12}");
}

// Temporary mount paths have exactly one device-name component below a fixed base.
// Reject symlinks even when only a parent of the requested directory exists.
inline bool mountPath(const QString &path) {
    const QFileInfo info(path);
    if ((info.path() != MOUNT_BASE && info.path() != "/boot/efi")
        || !matches(info.fileName(), "[A-Za-z0-9_+-]+")) {
        return false;
    }
    for (QFileInfo parent(path); parent.filePath() != "/"; parent.setFile(parent.path())) {
        if (parent.isSymLink() || (parent.exists() && !parent.isDir())) {
            return false;
        }
    }
    return true;
}

inline bool loaderPath(const QString &path, bool parentOnly) {
    if (!path.startsWith('/') || path != QDir::cleanPath(path)) {
        return false;
    }
    QFileInfo existing(path);
    while (!existing.exists()) {
        if (existing.isSymLink() || existing.filePath() == "/") {
            return false;
        }
        existing.setFile(existing.path());
    }
    if (existing.canonicalFilePath() != existing.filePath()) {
        return false;
    }
    const QStorageInfo volume(existing.filePath());
    const QString root = volume.rootPath();
    if (!volume.isValid() || volume.fileSystemType() != "vfat" || root == "/"
        || QFileInfo(root).canonicalFilePath() != root || !path.startsWith(root + "/EFI/")) {
        return false;
    }
    const QString suffix = parentOnly ? "" : "/[A-Za-z0-9._-]+-[0-9]{8}-[0-9]{6}";
    return matches(path.mid(root.size()), "/EFI/[A-Za-z0-9._-]+/(stub|frugal)" + suffix);
}

inline bool bootRequest(const QStringList &a) {
    auto id = [](const QString &s) { return matches(s, "[a-fA-F0-9]{4}"); };
    auto partition = [](const QString &s) { return matches(s, "[1-9][0-9]*"); };
    if (a == QStringList{"-N"} || a == QStringList{"--version"}) {
        return true;
    }
    if (a.size() == 2) {
        return (a[0] == "-n" && id(a[1]))
               || (a[0] == "-t" && matches(a[1], "[0-9]{1,5}") && a[1].toInt() <= 65535)
               || (a[0] == "-o" && matches(a[1], "[a-fA-F0-9]{4}(,[a-fA-F0-9]{4})*"));
    }
    if (a.size() == 3) {
        return (a[0] == "--active" || a[0] == "--inactive" || a[0] == "-B") && a[1] == "-b" && id(a[2]);
    }
    if (a.size() == 9) {
        return a[0] == "-c" && a[1] == "-L" && a[3] == "-d" && device(a[4]) && a[5] == "-p"
               && partition(a[6]) && a[7] == "-l" && a[8].startsWith("/EFI/", Qt::CaseInsensitive)
               && QDir::cleanPath(a[8]) == a[8];
    }
    return a.size() == 11 && a[0] == "--disk" && device(a[1]) && a[2] == "--part" && partition(a[3])
           && a[4] == "--create" && a[5] == "--label" && a[7] == "--loader" && a[8].startsWith("\\EFI\\")
           && a[8].endsWith("\\vmlinuz") && a[9] == "--unicode" && !a[10].startsWith('-');
}

inline bool allowed(const QString &command, const QStringList &a) {
    if (command == "efibootmgr") {
        return bootRequest(a);
    }
    if (command == "blkid") {
        return (a.size() == 5 && a[0] == "--output" && a[1] == "value" && a[2] == "--match-tag"
                && matches(a[3], "TYPE|UUID|PARTUUID|PARTLABEL") && device(a[4]))
               || (a.size() == 5 && a[0] == "--list-one" && a[1] == "--output" && a[2] == "device"
                   && a[3] == "--match-token" && matches(a[4], "(PART)?(UUID|LABEL)=.+"));
    }
    if (command == "findmnt") {
        return ((a.size() == 2 && a[0] == "-n")
                || (a.size() == 6 && a.mid(0, 5) == QStringList{"--noheadings", "--first-only", "--output",
                                                                "TARGET", "--source"}))
               && device(a.last());
    }
    if (command == "cryptsetup") {
        return (a.size() == 2 && a[0] == "luksUUID" && device(a[1]))
               || (a.size() == 5 && a[0] == "luksOpen" && a[1] == "--allow-discards" && device(a[2])
                   && mapping(a[3]) && a[4] == "-");
    }
    if (command == "mount") {
        if (a.size() != 2 || !device(a[0]) || !mountPath(a[1])) {
            return false;
        }
        const QString name = QFileInfo(a[1]).fileName();
        return (a[0] == "/dev/" + name && QFileInfo(a[0]).canonicalFilePath() == a[0])
               || (mapping(name) && a[0] == "/dev/mapper/" + name && a[1].startsWith(MOUNT_BASE + "/"));
    }
    if (command == "mkdir") {
        return (a.size() == 2 && a[0] == "-p" && (mountPath(a[1]) || loaderPath(a[1], true)))
               || (a.size() == 1 && loaderPath(a[0], false));
    }
    if (command == "grep") {
        if (a == QStringList{"--version"}) {
            return true;
        }
        if (a.size() != 4 || a[0] != "-m1" || (a[1] != "-oP" && a[1] != "-oiP") || !a[2].startsWith('^')) {
            return false;
        }
        const QString file = QDir::cleanPath(a[3]);
        return QFileInfo(file).isFile() && QFileInfo(file).canonicalFilePath() == file
               && (file.endsWith("/etc/crypttab") || file.endsWith("/etc/default/grub") || file.endsWith("/grub/grub.cfg"));
    }
    return false;
}

inline bool library(const QStringList &a) {
    if (a.value(0) != "cleanup_temp") {
        return a.size() == 1 && (a[0] == "copy_log" || a[0] == "write_checkfile");
    }
    QString mode;
    for (const auto &arg : a.mid(1)) {
        if (arg == "--dirs" || arg == "--mounts" || arg == "--luks") {
            mode = arg;
        } else if (mode.isEmpty() || !(mode == "--luks" ? mapping(arg) : mountPath(arg))) {
            return false;
        }
    }
    return !mode.isEmpty();
}
}

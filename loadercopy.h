#pragma once

#include <QDir>
#include <QFile>
#include <QScopeGuard>

#include <fcntl.h>
#include <linux/openat2.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

// Pin the source before opening it for I/O. Even a special file must never be
// opened as root just to find out what kind of file it is.
[[nodiscard]] inline bool copyLoaderFile(const QString &source, const QString &destination) {
    const QFileInfo file(source);
    if (!file.isAbsolute() || file.fileName().isEmpty() || source.split('/').contains("..")) {
        return false;
    }
    const open_how directoryFlags {.flags = O_PATH | O_DIRECTORY | O_CLOEXEC, .mode = 0,
                                   .resolve = RESOLVE_NO_SYMLINKS};
    const int dir = syscall(SYS_openat2, AT_FDCWD, QFile::encodeName(file.path()).constData(),
                            &directoryFlags, sizeof(directoryFlags));
    if (dir < 0) {
        return false;
    }
    const auto closeDir = qScopeGuard([dir] { close(dir); });

    // Relative symlinks within the selected boot directory are legitimate.
    const open_how flags {.flags = O_PATH | O_CLOEXEC, .mode = 0,
                          .resolve = RESOLVE_BENEATH | RESOLVE_NO_MAGICLINKS | RESOLVE_NO_XDEV};
    const int fd = syscall(SYS_openat2, dir, QFile::encodeName(file.fileName()).constData(), &flags, sizeof(flags));
    if (fd < 0) {
        return false;
    }
    const auto closeFile = qScopeGuard([fd] { close(fd); });
    struct stat status {};
    if (fstat(fd, &status) != 0 || !S_ISREG(status.st_mode)) {
        return false;
    }

    QFile input(QString("/proc/self/fd/%1").arg(fd));
    QFile output(destination);
    if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        return false;
    }
    QByteArray buffer(128 * 1024, Qt::Uninitialized);
    while (true) {
        const auto count = input.read(buffer.data(), buffer.size());
        if (count < 0 || (count > 0 && output.write(buffer.constData(), count) != count)) {
            return false;
        }
        if (count == 0) {
            return output.flush() && fsync(output.handle()) == 0;
        }
    }
}

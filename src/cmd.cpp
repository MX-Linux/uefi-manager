/**********************************************************************
 *  cmd.cpp
 **********************************************************************
 * Copyright (C) 2024-2026 MX Authors
 *
 * Authors: Adrian <adrian@mxlinux.org>
 *          MX Linux <http://mxlinux.org>
 *
 * This is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this package. If not, see <http://www.gnu.org/licenses/>.
 **********************************************************************/

#include "apppaths.h"
#include "cmd.h"

#include <QApplication>
#include <QDebug>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QMessageBox>
#include <QWidget>

#include <unistd.h>

Cmd::Cmd(QObject *parent)
    : QProcess(parent)
{
    const QStringList elevationCommands = {"/usr/bin/pkexec", "/usr/bin/gksu"};
    for (const QString &command : elevationCommands) {
        if (QFile::exists(command)) {
            elevationCommand = command;
            break;
        }
    }

    if (elevationCommand.isEmpty()) {
        qWarning() << "No suitable elevation command found (pkexec or gksu)";
    }

#ifdef APPIMAGE_BUILD
    helper = appPath("libexec/uefi-manager/helper");
    helperLibrary = appPath("libexec/uefi-manager/uefimanager-lib");
#else
    helper = QStringLiteral(HELPER_PATH);
    helperLibrary = QString("/usr/lib/%1/uefimanager-lib").arg(QApplication::applicationName());
#endif

    connect(this, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, &Cmd::done,
            Qt::UniqueConnection);
    connect(this, &Cmd::readyReadStandardOutput, this, &Cmd::handleStandardOutput);
    connect(this, &Cmd::readyReadStandardError, this, &Cmd::handleStandardError);
}

Cmd::~Cmd()
{
    if (session.state() != QProcess::NotRunning) {
        session.closeWriteChannel();
        session.waitForFinished(3000);
    }
}

void Cmd::handleStandardOutput()
{
    const QString output = readAllStandardOutput();
    outBuffer += output;
    emit outputAvailable(output);
}

void Cmd::handleStandardError()
{
    const QString error = readAllStandardError();
    emit errorAvailable(error);
}

bool Cmd::proc(const QString &cmd, const QStringList &args, QString *output, const QByteArray *input, QuietMode quiet,
               Elevation elevation)
{
    if (elevation == Elevation::Yes) {
        QStringList helperArgs {"exec", cmd};
        helperArgs += args;
        return helperProc(helperArgs, output, input, quiet);
    }

    outBuffer.clear();

    if (state() != QProcess::NotRunning) {
        qDebug() << "Process already running:" << program();
        return false;
    }

    if (quiet == QuietMode::No) {
        // Arguments can include boot options even if registration never succeeds.
        qDebug() << cmd;
    }

    QEventLoop loop;
    bool processError = false;
    auto doneConn = connect(this, &Cmd::done, &loop, &QEventLoop::quit);
    auto errorConn = connect(this, &QProcess::errorOccurred, &loop, [&loop, &processError] {
        processError = true;
        loop.quit();
    });

    start(cmd, args);

    // A start failure reported before loop.exec() (synchronously, or inside waitForStarted()) has
    // already called loop.quit(), which doesn't stop a loop that hasn't started, so return here
    if (input && !input->isEmpty() && !processError) {
        if (waitForStarted()) {
            write(*input);
        } else if (!processError) { // Timed out without an error signal
            processError = true;
            kill();
            waitForFinished();
        }
    }
    if (processError) {
        disconnect(doneConn);
        disconnect(errorConn);
        qWarning() << "Process error:" << errorString();
        return false;
    }
    closeWriteChannel();
    // Hold back clicks and keys until the command finishes: callers keep pointers to widgets that
    // user actions (e.g. switching tabs) would rebuild. Qt delivers the held input afterwards.
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    disconnect(doneConn);
    disconnect(errorConn);

    if (processError) {
        qWarning() << "Process error:" << errorString();
        return false;
    }

    if (output) {
        *output = outBuffer.trimmed();
    }

    return (exitStatus() == QProcess::NormalExit && exitCode() == 0);
}

bool Cmd::procAsRoot(const QString &cmd, const QStringList &args, QString *output, const QByteArray *input,
                     QuietMode quiet)
{
    return proc(cmd, args, output, input, quiet, Elevation::Yes);
}

bool Cmd::helperProc(const QStringList &helperArgs, QString *output, const QByteArray *input, QuietMode quiet)
{
    if (elevationFailed) {
        return false;
    }

    if (getuid() != 0 && elevationCommand.isEmpty()) {
        qWarning() << "No elevation helper available";
        handleElevationError();
        return false;
    }

    const QString program = (getuid() == 0) ? helper : elevationCommand;
    QStringList programArgs {"session"};
    if (getuid() != 0) {
#ifdef APPIMAGE_BUILD
        // Reopen the image after authorization so the helper runs from its own mount.
        const QString image = qEnvironmentVariable("APPIMAGE");
        if (!image.isEmpty()) {
            programArgs.prepend(QStringLiteral("--run-helper"));
            programArgs.prepend(image);
        } else {
            programArgs.prepend(helper); // Running from an extracted AppDir
        }
#else
        programArgs.prepend(helper);
#endif
    }

    if (requesting) {
        return false;
    }
    const QScopedValueRollback<bool> busy(requesting, true);
    QApplication::setOverrideCursor(Qt::BusyCursor);
    const auto restoreCursor = qScopeGuard([] { QApplication::restoreOverrideCursor(); });
    if (quiet == QuietMode::No) {
        qDebug() << "Helper operation:" << helperArgs.value(1);
    }
    QEventLoop loop;
    connect(&session, &QProcess::readyReadStandardOutput, &loop, [&]() {
        if (session.canReadLine()) {
            loop.quit();
        }
    });
    connect(&session, &QProcess::finished, &loop, &QEventLoop::quit);
    connect(&session, &QProcess::errorOccurred, &loop, [&](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            loop.quit();
        }
    });
    if (session.state() == QProcess::NotRunning) {
        session.start(program, programArgs);
    }
    const QJsonArray request {QJsonArray::fromStringList(helperArgs),
                              input ? QString::fromLatin1(input->toBase64()) : QStringLiteral("")};
    if (session.state() != QProcess::NotRunning) {
        session.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    }
    if (!session.canReadLine()) {
        if (session.exitCode() == EXIT_CODE_PERMISSION_DENIED || session.exitCode() == EXIT_CODE_COMMAND_NOT_FOUND) {
            handleElevationError();
        } else {
            qWarning() << "Privileged helper stopped unexpectedly";
        }
        return false;
    }
    const auto reply = QJsonDocument::fromJson(session.readLine()).array();
    if (reply.size() != 3) {
        return false;
    }
    if (!reply[2].toString().isEmpty()) {
        emit errorAvailable(reply[2].toString());
    }
    if (output) {
        *output = reply[1].toString().trimmed();
    }
    return reply[0].toInt(-1) == 0;
}

bool Cmd::procElevated(const QString &cmd, const QStringList &args, QString *output, QuietMode quiet,
                       const QByteArray *input)
{
    if (cmd != helperLibrary) {
        qWarning() << "Refusing to elevate unexpected command directly:" << cmd;
        return false;
    }

    QStringList helperArgs {"lib"};
    helperArgs += args;
    return helperProc(helperArgs, output, input, quiet);
}

void Cmd::handleElevationError()
{
    elevationFailed = true;
    QWidget *parentWidget = qobject_cast<QWidget *>(qApp->activeWindow());
    QMessageBox::critical(parentWidget, tr("Administrator Access Required"),
                          tr("This operation requires administrator privileges."));
}

/**********************************************************************
 *  helper.cpp
 **********************************************************************
 * Copyright (C) 2026-2026 MX Authors
 *
 * Authors: Adrian
 *          MX Linux <http://mxlinux.org>
 *          OpenAI Codex
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 **********************************************************************/

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QJsonArray>
#include <QJsonDocument>
#include <iostream>

#include "helperchecks.h"
#include "loadercopy.h"

#include <cstdio>

namespace
{
struct ProcessResult
{
    int exitCode = 1;
    QProcess::ExitStatus exitStatus = QProcess::NormalExit;
    QByteArray standardOutput;
    QByteArray standardError;
};

void writeAndFlush(FILE *stream, const QByteArray &data)
{
    if (!data.isEmpty()) {
        std::fwrite(data.constData(), 1, static_cast<size_t>(data.size()), stream);
        std::fflush(stream);
    }
}


[[nodiscard]] const QHash<QString, QStringList> &allowedCommands()
{
    static const QHash<QString, QStringList> commands {
        {"blkid", {"/usr/sbin/blkid", "/sbin/blkid", "/usr/bin/blkid", "/bin/blkid"}},
        {"cryptsetup", {"/usr/sbin/cryptsetup", "/sbin/cryptsetup", "/usr/bin/cryptsetup", "/bin/cryptsetup"}},
#ifdef APPIMAGE_BUILD
        {"efibootmgr", {QCoreApplication::applicationDirPath() + QStringLiteral("/efibootmgr")}},
#else
        {"efibootmgr", {"/usr/sbin/efibootmgr", "/sbin/efibootmgr", "/usr/bin/efibootmgr", "/bin/efibootmgr"}},
#endif
        {"findmnt", {"/usr/bin/findmnt", "/bin/findmnt"}},
        {"grep", {"/usr/bin/grep", "/bin/grep"}},
        {"mkdir", {"/usr/bin/mkdir", "/bin/mkdir"}},
        {"mount", {"/usr/bin/mount", "/bin/mount"}},
    };
    return commands;
}

[[nodiscard]] QString resolveBinary(const QStringList &candidates)
{
    for (const QString &candidate : candidates) {
        const QFileInfo info(candidate);
        if (info.exists() && info.isExecutable()) {
            return candidate;
        }
    }
    return {};
}

[[nodiscard]] ProcessResult runProcess(const QString &program, const QStringList &args, const QByteArray &input = {})
{
    ProcessResult result;

    QProcess process;
    process.start(program, args, QIODevice::ReadWrite);
    if (!process.waitForStarted()) {
        result.standardError = QString("Failed to start %1").arg(program).toUtf8();
        result.exitCode = 127;
        return result;
    }

    if (!input.isEmpty()) {
        process.write(input);
    }
    process.closeWriteChannel();
    process.waitForFinished(-1);

    result.exitStatus = process.exitStatus();
    result.exitCode = process.exitCode();
    result.standardOutput = process.readAllStandardOutput();
    result.standardError = process.readAllStandardError();
    return result;
}

ProcessResult reject(const QString &reason) {
    ProcessResult error;
    error.standardError = reason.toUtf8() + '\n';
    return error;
}

int status(const ProcessResult &result) {
    return result.exitStatus == QProcess::NormalExit ? result.exitCode : 1;
}

// A loader can only be populated or rolled back by the session that created it.
class Session {
    QString loader;

    bool isEsp(const QString &path) const {
        const auto device = QString::fromLocal8Bit(QStorageInfo(path).device());
        if (!checks::device(device)) {
            return false;
        }
        const auto result = runProcess(resolveBinary(allowedCommands().value("blkid")),
                                       {"-p", "-s", "PART_ENTRY_TYPE", "-o", "value", device});
        const QString type = QString::fromLatin1(result.standardOutput.trimmed()).toLower();
        return status(result) == 0 && (type == ESP_GUID_GPT || type == ESP_TYPE_MBR);
    }

    const QStringList filenames {"vmlinuz", "initrd.img", "amducode.img", "intucode.img"};

    ProcessResult library(const QStringList &args, const QByteArray &input) {
        if (!checks::library(args)) {
            return reject("lib subcommand is not allowed");
        }
#ifdef APPIMAGE_BUILD
        const QString path = QCoreApplication::applicationDirPath() + "/uefimanager-lib";
#else
        const QString path = "/usr/lib/uefi-manager/uefimanager-lib";
#endif
        return runProcess(path, args, input);
    }

public:
    ProcessResult request(const QStringList &request, const QByteArray &input = {}) {
        if (request.isEmpty()) {
            return reject("Missing helper action");
        }
        for (const auto &field : request) {
            if (field.contains(QChar::Null)) {
                return reject("Invalid argument");
            }
        }
        if (request[0] == "lib") {
            return request.size() == 1 ? reject("lib requires a subcommand") : library(request.mid(1), input);
        }
        if (request[0] != "exec") {
            return reject("Unsupported helper action");
        }
        if (request.size() < 2) {
            return reject("exec requires a command name");
        }
        const QString command = request[1];
        const QStringList args = request.mid(2);
        if (command == "rollback") {
            if (loader.isEmpty() || args != QStringList{loader} || !checks::loaderPath(loader, false)) {
                return reject("Invalid rollback");
            }
            for (const auto &name : filenames) {
                QFile::remove(loader + "/" + name);
            }
            ProcessResult result;
            result.exitCode = QDir().rmdir(loader) ? 0 : 1;
            loader.clear();
            return result;
        }
        if (command == "copy-loader") {
            if (loader.isEmpty() || args.size() != 2 || !checks::loaderPath(loader, false)
                || !filenames.contains(args[1].section('/', -1)) || args[1] != loader + "/" + args[1].section('/', -1)
                || !checks::matches(QFileInfo(args[0]).fileName(),
                                    R"(vmlinuz(-.+)?|initrd\.(gz|img-.+)|initramfs-.*|(amd|intel)-ucode\.img)")) {
                return reject("Invalid loader copy");
            }
            ProcessResult result;
            result.exitCode = copyLoaderFile(args[0], args[1]) ? 0 : 1;
            return result;
        }
        if (!checks::allowed(command, args)) {
            return reject("Command is not allowed");
        }
        if (command == "mkdir" && !checks::mountPath(args.last())) {
            QFileInfo existing(args.last());
            while (!existing.exists() && existing.filePath() != "/") {
                existing.setFile(existing.path());
            }
            if (!isEsp(existing.filePath())) {
                return reject("Expected an EFI system partition");
            }
        }
        const QString program = resolveBinary(allowedCommands().value(command));
        if (program.isEmpty()) {
            return reject("Command is not available");
        }
        // Temporary filesystems supply data only. Enforce these options here for every client.
        const QStringList commandArgs = command == "mount" ? QStringList{"-o", "nosuid,nodev,noexec"} + args : args;
        auto result = runProcess(program, commandArgs, input);
        if (status(result) == 0) {
            if (command == "mkdir" && args.size() == 1) {
                loader = args.first();
            } else if (command == "efibootmgr" && args.contains("--create")) {
                loader.clear();
            }
        }
        return result;
    }
};
} // namespace

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments().mid(1);
    Session session;
    if (args != QStringList{"session"}) {
        QFile input;
        if (!input.open(stdin, QIODevice::ReadOnly)) {
            return 1;
        }
        const auto result = session.request(args, input.readAll());
        writeAndFlush(stdout, result.standardOutput);
        writeAndFlush(stderr, result.standardError);
        return status(result);
    }

    // Only the launching GUI owns these pipes. One compact JSON line per request and reply.
    std::string line;
    while (std::getline(std::cin, line)) {
        const auto message = QJsonDocument::fromJson(QByteArray::fromStdString(line)).array();
        if (message.size() != 2 || !message[0].isArray() || !message[1].isString()) {
            return 1;
        }
        QStringList fields;
        for (const auto &value : message[0].toArray()) {
            fields << value.toString();
        }
        const auto result = session.request(fields, QByteArray::fromBase64(message[1].toString().toLatin1()));
        const QJsonArray reply {status(result), QString::fromUtf8(result.standardOutput),
                                QString::fromUtf8(result.standardError)};
        writeAndFlush(stdout, QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
    }
    return 0;
}

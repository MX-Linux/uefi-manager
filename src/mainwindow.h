/**********************************************************************
 *  mainwindow.h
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
#pragma once

#include <QCommandLineParser>
#include <QListWidget>
#include <QMap>
#include <QMessageBox>
#include <QSettings>

#include "cmd.h"

namespace Ui
{
class MainWindow;
}

struct Tab {
    enum Values { Entries, StubInstall, Frugal };
};

struct Page {
    enum Values { Location, Options };
};

class MainWindow : public QDialog
{
    Q_OBJECT

public:
    explicit MainWindow(const QCommandLineParser &argParser, QWidget *parent = nullptr);
    ~MainWindow() override;
    // True when started with --frugal and the user declined the install, so the window shouldn't open
    [[nodiscard]] bool frugalInstallDeclined() const { return frugalDeclined; }
    void centerWindow();
    void setup();

private slots:
    void cmdDone();
    void cmdStart();
    void pushAboutClicked();
    void pushHelpClicked();
    void pushBackClicked();
    void pushNextClicked();
    void setConnections();
    void tabWidgetCurrentChanged();

private:
    Ui::MainWindow *ui;
    Cmd cmd;
    QString distro = getDistroName();
    int cachedTimeout = 0;
    QString espMountPoint;
    QString loaderSubDir; // Entry's directory under the ESP's EFI folder, set by selectESP()
    bool loaderDirCreated = false; // This install created loaderSubDir, so a failure may remove it
    // Where selectKernel() found the kernels, and the options it filled in, for refreshing them per kernel
    QString kernelBootDir;
    QString kernelRootDir;
    QString autoKernelOptions;
    bool fillingKernelList = false;
    bool frugalDeclined = false;
    QString frugalDir;
    QString rootDrive;
    QString rootPartition;
    QString rootDevicePath;
    QSettings settings;
    QStringList driveList;
    QStringList espList;
    QStringList partitionList;
    QStringList linuxPartitionList;
    QStringList frugalPartitionList;
    QStringList newDirectories;
    QStringList newLuksDevices;
    QStringList newMounts;
    struct PartitionInfo {
        QString label;
        QString parttype;
    };
    QMap<QString, PartitionInfo> partitionInfoMap;

    static const QMap<QString, QString> PERSISTENCE_TYPES;

    struct Options {
        QString entryName;
        QString uuid;
        QString bdir;
        QString stringOptions;
        QString persistenceType;
    } options;

    [[nodiscard]] QString getBootLocation();
    [[nodiscard]] QString getBootLocation(const QString &mountPoint);
    [[nodiscard]] QString getDistroName(bool pretty = false, const QString &mountPoint = "/",
                                        const QString &releaseFile = "initrd_release") const;
    [[nodiscard]] QString getMountPoint(const QString &part);
    [[nodiscard]] QString loaderSubPath();
    [[nodiscard]] QString mountPartition(QString part);
    [[nodiscard]] QString openLuks(const QString &part);
    [[nodiscard]] QString selectESP();
    [[nodiscard]] QString selectFrugalDirectory(const QString &part);
    [[nodiscard]] bool checkSizeEsp();
    [[nodiscard]] bool copyKernel(QStringList *installedUcode);
    [[nodiscard]] bool installEfiStub(const QString &esp);
    [[nodiscard]] bool isLuks(const QString &part);
    [[nodiscard]] bool readGrubEntry();
    void removeUefiEntry(QListWidget *listEntries, QWidget *uefiDialog);
    void setUefiBootNext(QListWidget *listEntries, QLabel *textBootNext);
    void setUefiTimeout(QWidget *uefiDialog, QLabel *textTimeout);
    static void sortUefiBootOrder(const QStringList &order, QListWidget *list);
    void toggleUefiActive(QListWidget *listEntries);
    void addDevToList();
    void addUefiEntry(QWidget *dialogUefi);
    [[nodiscard]] bool stubReady() const;
    void checkDoneStub();
    void kernelSelectionChanged(const QString &kernel);
    void clearEntryWidget();
    void removeNewLoaderDir();
    void filterDrivePartitions();
    void getKernelOptions(const QString &mountPoint, const QString &rootDir, const QString &kernel);
    QString determineKernelDir(const QString &bootDir, const QString &rootDir);
    QPair<QStringList, QString> getRootIdentifiers(const QString &rootDir);
    QString parseGrubOptions(const QString &grubFile, const QStringList &rootPatterns, const QString &kernelDir, const QString &vmlinuz);
    QString getFallbackOptions(const QString &rootDir, const QString &rootUUID);
    QString combineBootOptions(const QString &parsedOptions, const QString &rootDir);
    void guessPartition();
    void detectRootDevice();
    QStringList getEspDevicePaths();
    void listDevices();
    void loadStubOption();
    [[nodiscard]] bool promptFrugalStubInstall();
    void readBootEntries(QListWidget *listEntries, QLabel *textTimeout, QLabel *textBootNext, QLabel *textBootCurrent,
                         QStringList *bootorder);
    void refreshEntries();
    [[nodiscard]] bool frugalLocationReady() const;
    void refreshFrugal();
    void refreshStubInstall();
    bool saveBootOrder(const QListWidget *list);
    void refreshKernelSelection();
    void selectKernel(const QString &mountPoint);
    void validateAndLoadOptions(const QString &frugalDir);
    bool isSystemd() const;
    bool isShimSystemd(const QString &rootPath = "/") const;
};

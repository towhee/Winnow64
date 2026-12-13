#include "Main/mainwindow.h"
#include "Utilities/msgbox.h"

void MW::externalAppManager()
{
/*
   This function opens a dialog that allows the user to add and delete external
   executables that can be passed image files. externalApps is a QList that holds string
   pairs: the program name and the path to the external program executable. This list is
   passed as a reference to the appdlg, which modifies it and then after the dialog is
   closed the appActions are rebuilt.
*/
    if (G::isLogger) G::log("MW::externalAppManager");
    Appdlg *appdlg = new Appdlg(externalApps, this);

    if(appdlg->exec()) {
        /*
        Menus cannot be added/deleted at runtime in MacOS so 10 menu items are created
        in the MW constructor and then edited here based on changes made in appDlg.
        */
        settings->beginGroup("ExternalApps");
        settings->remove("");
        for (int i = 0; i < 10; ++i) {
            if (i < externalApps.length()) {
                QString shortcut = "Alt+" + xAppShortcut[i];
                appActions.at(i)->setShortcut(QKeySequence(shortcut));
                appActions.at(i)->setText(externalApps.at(i).name);
                appActions.at(i)->setVisible(true);
                qDebug() << "MW::externalAppManager" << i
                         << externalApps.at(i).name
                         << externalApps.at(i).path;
                // save to settings
                QString sortPrefix = xAppShortcut[i];
                if (sortPrefix == "0") sortPrefix = "X";
                settings->setValue(sortPrefix + externalApps.at(i).name, externalApps.at(i).path);
            }
            else {
                appActions.at(i)->setVisible(false);
                appActions.at(i)->setText("");
            }
        }
        settings->endGroup();
        
        settings->beginGroup("ExternalAppArgs");
        settings->remove("");
        for (int i = 0; i < 10; ++i) {
            if (i < externalApps.length()) {
                // save to settings
                QString sortPrefix = xAppShortcut[i];
                if (sortPrefix == "0") sortPrefix = "X";
//                qDebug() << "MW::externalAppManager" << i
//                         << externalApps.at(i).name
//                         << externalApps.at(i).args;
                settings->setValue(sortPrefix + externalApps.at(i).name, externalApps.at(i).args);
            }
        }
        settings->endGroup();
    }
}

void MW::cleanupSender()
{
/*
   When the process responsible for running the external program is finished a signal is
   received here to delete the process. deleteLater, not delete: the process is still
   inside its own finished() emission. A crash or a non-zero exit code goes to the issue
   log; the external app may have refused the files without a word.
*/
    if (G::isLogger) G::log("MW::cleanupSender");
    auto *process = qobject_cast<QProcess*>(QObject::sender());
    if (!process) return;
    if (process->exitStatus() == QProcess::CrashExit)
        G::issue("Warning", "External app crashed: " + process->errorString(),
                 "MW::cleanupSender", -1, process->program());
    else if (process->exitCode() != 0)
        G::issue("Info", QString("External app exited with code %1")
                 .arg(process->exitCode()), "MW::cleanupSender", -1, process->program());
    process->deleteLater();
}

void MW::externalAppError(QProcess::ProcessError err)
{
/*
    QProcess::errorOccurred. A process that FAILED TO START never emits finished, so it
    is deleted here; for any other error finished follows and cleanupSender deletes it.
*/
    if (G::isLogger) G::log("MW::externalAppError");
    auto *process = qobject_cast<QProcess*>(QObject::sender());
    const QString why = process ? process->errorString() : QString();
    const QString program = process ? process->program() : QString();
    if (err != QProcess::FailedToStart) {
        G::issue("Warning", "External app error: " + why, "MW::externalAppError", -1,
                 program);
        return;
    }
    G::issue("Warning", "External app failed to start: " + why, "MW::externalAppError",
             -1, program);
    if (process) process->deleteLater();
    MsgBox::critical(this, tr("Error"), tr("Failed to start external application.") +
                     "\n\n" + why);
}

void MW::runExternalApp()
{
    if (G::isLogger) G::log("MW::runExternalApp");

    QString appPath = "";
    QString appName = (static_cast<QAction*>(sender()))->text();
    qDebug() << "MW::runExternalApp" << appName;

    // append any app command arguments (before add file paths)
    QStringList arguments;
    QStringList files;
    for (int i = 0; i < externalApps.length(); ++i) {
        if (externalApps.at(i).name == appName) {
            appPath = externalApps.at(i).path;
            // QProcess::splitCommand honours quoting; .split(" ") would mangle paths with spaces.
            if (externalApps.at(i).args.length() > 0)
                arguments << QProcess::splitCommand(externalApps.at(i).args);
            break;
        }
    }
    if (appPath == "") return;      // add err handling
    // Validate that the configured external-app path still exists before launching.
    // Defence against a tampered/stale settings.ini pointing at an unintended binary.
    if (!QFileInfo::exists(appPath)) {
        G::popup->showPopup("External app not found: " + appPath, 3000);
        return;
    }
    QFileInfo appInfo;              // qt6.2
    appInfo.setFile(appPath);       // qt6.2
    QString appExecutable = appInfo.fileName();

    // get list of selected or picked image files to send to external app
//    if (!dm->getSelection(arguments)) return;
    dm->getSelectionOrPicks(files);
    int nFiles = files.size();

    if (nFiles < 1) {
        G::popup->showPopup("No images have been selected", 2000);
        return;
    }

    if (nFiles > 5) {
        QMessageBox msgBox;
        int msgBoxWidth = 300;
        msgBox.setText(QString::number(nFiles) + " files will be processed.");
        msgBox.setInformativeText("Do you want continue?");
        msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
        msgBox.setDefaultButton(QMessageBox::Yes);
        msgBox.setIcon(QMessageBox::Warning);
        msgBox.setStyleSheet(G::css);
        QSpacerItem* horizontalSpacer = new QSpacerItem(msgBoxWidth, 0, QSizePolicy::Minimum, QSizePolicy::Expanding);
        QGridLayout* layout = static_cast<QGridLayout*>(msgBox.layout());
        layout->addItem(horizontalSpacer, layout->rowCount(), 0, 1, layout->columnCount());
#ifdef Q_OS_WIN
        Win::setTitleBarColor(msgBox.winId(), G::backgroundColor);
#endif
        int ret = msgBox.exec();
        resetFocus();
        if (ret == QMessageBox::Cancel) return;
    }

    arguments << files;

    QString folderPath;
    QFileInfo fInfo;                        // qt6.2
    fInfo.setFile(arguments.at(0));         // qt6.2
    folderPath = fInfo.dir().absolutePath() + "/";

    #ifdef Q_OS_WIN
    arguments.replaceInStrings("/", "\\");
    #endif

    QProcess *process = new QProcess();
    /* Function-pointer connects so a wrong signature fails the build. The string form
       named error(QProcess::ProcessError), which Qt 6 removed: that connect failed at
       run time, so a launch failure was silent and the QProcess leaked. */
    connect(process, &QProcess::finished, this, &MW::cleanupSender);
    connect(process, &QProcess::errorOccurred, this, &MW::externalAppError);

    // Photoshop on macOS: invoke `open` via execve (no shell) so filenames or appName cannot inject commands.
    #ifdef Q_OS_MAC
    if (appName.contains("Photoshop")) {
        QStringList openArgs;
        openArgs << "-a" << appName;
        openArgs << files;
        process->setProgram("/usr/bin/open");
        process->setArguments(openArgs);
        process->start();
        return;
    }
    #endif

    /*
    qDebug() << "MW::runExternalApp"
             << "\nfolderPath =" << folderPath
             << "\nappPath =" << appPath
             << "\narguments =" << arguments
                ;  //*/

    process->setArguments(arguments);
    process->setProgram(appPath);
    process->setWorkingDirectory(folderPath);
    process->start();
}

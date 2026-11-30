// N0Rec Qt6 first-launch menu. The emulator itself is always the SDL3 game target.
#include <QApplication>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QWidget>
#include <QProcess>
#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

class Launcher final : public QWidget {
    QLineEdit *romPath;
    QPushButton *launchButton;
    QProcess *game = nullptr;

    QString gameExecutable() const {
        const QString dir = QCoreApplication::applicationDirPath();
#ifdef Q_OS_WIN
        return dir + "/game.exe";
#else
        return dir + "/game";
#endif
    }
    void updateState() {
        launchButton->setEnabled(QFileInfo(romPath->text()).isFile() &&
                                 QFileInfo(gameExecutable()).isExecutable());
    }
    void browse() {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Choose Game Boy ROM"),
            QStandardPaths::writableLocation(QStandardPaths::HomeLocation),
            tr("Game Boy ROMs (*.gb *.gbc *.sgb);;All files (*)"));
        if (!path.isEmpty()) romPath->setText(path);
    }
    void launch() {
        const QString source = romPath->text();
        QFile in(source);
        if (!in.open(QIODevice::ReadOnly)) {
            QMessageBox::critical(this, tr("N0Rec"), tr("Cannot open selected ROM."));
            return;
        }
        const QByteArray data = in.readAll();
        in.close();
        // Runtime validates its own embedded-ROM CRC when applicable.
        const QString localRom = QCoreApplication::applicationDirPath() + "/game.gb";
        QFile::remove(localRom);
        QFile out(localRom);
        if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size()) {
            QMessageBox::critical(this, tr("N0Rec"), tr("Cannot copy ROM beside the game executable."));
            return;
        }
        out.close();

        game = new QProcess(this);
        game->setProgram(gameExecutable());
        game->setArguments({localRom});
        game->setWorkingDirectory(QCoreApplication::applicationDirPath());
        connect(game, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
            QMessageBox::critical(this, tr("N0Rec"), tr("Could not start SDL3 game runtime: %1").arg(game->errorString()));
            launchButton->setEnabled(true);
        });
        connect(game, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                this, [this](int, QProcess::ExitStatus) { launchButton->setEnabled(true); });
        launchButton->setEnabled(false);
        game->start();
        if (!game->waitForStarted(3000)) {
            QMessageBox::critical(this, tr("N0Rec"), tr("SDL3 runtime failed to start: %1").arg(game->errorString()));
            launchButton->setEnabled(true);
        }
    }

public:
    Launcher() {
        setWindowTitle(tr("N0Rec — First Launch"));
        setMinimumWidth(520);
        auto *layout = new QVBoxLayout(this);
        auto *title = new QLabel(tr("<h1>N0Rec</h1><p>Choose a ROM to launch with the SDL3 runtime.</p>"));
        title->setTextFormat(Qt::RichText);
        layout->addWidget(title);
        layout->addWidget(new QLabel(tr("Game ROM")));
        auto *row = new QHBoxLayout;
        romPath = new QLineEdit;
        romPath->setPlaceholderText(tr("Select .gb / .gbc / .sgb file…"));
        auto *browseButton = new QPushButton(tr("Browse…"));
        row->addWidget(romPath, 1);
        row->addWidget(browseButton);
        layout->addLayout(row);
        launchButton = new QPushButton(tr("Launch game (SDL3)"));
        launchButton->setDefault(true);
        launchButton->setEnabled(false);
        layout->addWidget(launchButton);
        layout->addWidget(new QLabel(tr("Qt6 is only the launcher. The game window, input and audio run through SDL3.")));
        connect(browseButton, &QPushButton::clicked, this, [this] { browse(); });
        connect(romPath, &QLineEdit::textChanged, this, [this] { updateState(); });
        connect(launchButton, &QPushButton::clicked, this, [this] { launch(); });
        // Reuse a previously selected ROM on subsequent launcher starts.
        const QString saved = QCoreApplication::applicationDirPath() + "/game.gb";
        if (QFileInfo(saved).isFile()) romPath->setText(saved);
        updateState();
    }
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    Launcher launcher;
    launcher.show();
    return app.exec();
}

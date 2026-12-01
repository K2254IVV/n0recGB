// N0Rec Qt6 first-launch ROM picker. The actual emulator is game-runtime (SDL3).
#include <QApplication>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QSaveFile>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QWidget>
#include <QByteArray>
#include <QDataStream>
#include <zlib.h>

#include <cstdint>
#include <cstring>

namespace {
constexpr quint32 kLocalHeader = 0x04034b50;
constexpr quint32 kCentralHeader = 0x02014b50;

bool isRomName(const QString &name) {
    const QString suffix = QFileInfo(name).suffix().toLower();
    return suffix == "gb" || suffix == "gbc" || suffix == "sgb";
}

bool readLe16(const QByteArray &b, qsizetype p, quint16 &v) {
    if (p < 0 || p + 2 > b.size()) return false;
    v = quint8(b[p]) | (quint16(quint8(b[p + 1])) << 8);
    return true;
}
bool readLe32(const QByteArray &b, qsizetype p, quint32 &v) {
    if (p < 0 || p + 4 > b.size()) return false;
    v = quint8(b[p]) | (quint32(quint8(b[p + 1])) << 8) |
        (quint32(quint8(b[p + 2])) << 16) | (quint32(quint8(b[p + 3])) << 24);
    return true;
}

// Reads one GB ROM from a ZIP without extracting arbitrary paths. Supports stored and DEFLATE entries.
bool romFromZip(const QByteArray &zip, QByteArray &rom, QString &error) {
    const qsizetype minEocd = qMax<qsizetype>(0, zip.size() - 65557);
    qsizetype eocd = -1;
    for (qsizetype p = zip.size() - 22; p >= minEocd; --p) {
        quint32 sig = 0;
        if (readLe32(zip, p, sig) && sig == 0x06054b50) { eocd = p; break; }
    }
    if (eocd < 0) { error = QObject::tr("The selected file is not a valid ZIP archive."); return false; }
    quint16 entries = 0;
    quint32 centralSize = 0, centralOffset = 0;
    if (!readLe16(zip, eocd + 10, entries) ||
        !readLe32(zip, eocd + 12, centralSize) ||
        !readLe32(zip, eocd + 16, centralOffset) ||
        quint64(centralOffset) + centralSize > quint64(zip.size())) {
        error = QObject::tr("Unsupported or damaged ZIP directory."); return false;
    }
    qsizetype p = centralOffset;
    for (quint16 i = 0; i < entries; ++i) {
        quint32 sig = 0, crc = 0, compressed = 0, uncompressed = 0, localOffset = 0;
        quint16 flags = 0, method = 0, nameLen = 0, extraLen = 0, commentLen = 0;
        if (!readLe32(zip, p, sig) || sig != kCentralHeader ||
            !readLe16(zip, p + 8, flags) || !readLe16(zip, p + 10, method) ||
            !readLe32(zip, p + 16, crc) || !readLe32(zip, p + 20, compressed) ||
            !readLe32(zip, p + 24, uncompressed) || !readLe16(zip, p + 28, nameLen) ||
            !readLe16(zip, p + 30, extraLen) || !readLe16(zip, p + 32, commentLen) ||
            !readLe32(zip, p + 42, localOffset) ||
            p + 46 + nameLen + extraLen + commentLen > zip.size()) {
            error = QObject::tr("Damaged ZIP central directory."); return false;
        }
        const QString name = QString::fromUtf8(zip.constData() + p + 46, nameLen);
        p += 46 + nameLen + extraLen + commentLen;
        if (!isRomName(name)) continue;
        if (flags & 1) { error = QObject::tr("Encrypted ZIP entries are not supported."); return false; }
        if (method != 0 && method != 8) { error = QObject::tr("ZIP compression method is not supported (use Stored or Deflate)."); return false; }
        quint32 localSig = 0;
        quint16 localNameLen = 0, localExtraLen = 0;
        if (!readLe32(zip, localOffset, localSig) || localSig != kLocalHeader ||
            !readLe16(zip, localOffset + 26, localNameLen) ||
            !readLe16(zip, localOffset + 28, localExtraLen)) {
            error = QObject::tr("Damaged ZIP local header."); return false;
        }
        const quint64 dataOffset = quint64(localOffset) + 30 + localNameLen + localExtraLen;
        if (dataOffset + compressed > quint64(zip.size()) || uncompressed > 64u * 1024u * 1024u) {
            error = QObject::tr("ROM entry is truncated or unreasonably large."); return false;
        }
        const Bytef *src = reinterpret_cast<const Bytef *>(zip.constData() + dataOffset);
        rom.resize(uncompressed);
        if (method == 0) {
            if (compressed != uncompressed) { error = QObject::tr("Invalid stored ZIP entry."); return false; }
            if (uncompressed) std::memcpy(rom.data(), src, uncompressed);
        } else {
            z_stream stream{};
            stream.next_in = const_cast<Bytef *>(src);
            stream.avail_in = compressed;
            stream.next_out = reinterpret_cast<Bytef *>(rom.data());
            stream.avail_out = uncompressed;
            if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) { error = QObject::tr("Could not initialize ZIP decompressor."); return false; }
            const int result = inflate(&stream, Z_FINISH);
            inflateEnd(&stream);
            if (result != Z_STREAM_END || stream.total_out != uncompressed) {
                error = QObject::tr("Could not decompress the ROM from ZIP."); return false;
            }
        }
        if (crc32(0, reinterpret_cast<const Bytef *>(rom.constData()), uInt(rom.size())) != crc) {
            error = QObject::tr("ROM CRC inside ZIP does not match."); return false;
        }
        if (rom.size() < 0x150) { error = QObject::tr("The selected file is too small to be a Game Boy ROM."); return false; }
        return true;
    }
    error = QObject::tr("No .gb, .gbc or .sgb ROM was found inside the ZIP archive.");
    return false;
}
}

class Launcher final : public QWidget {
    QLabel *status = nullptr;
    QPushButton *chooseButton = nullptr;
    QString selectedPath;

    QString dataDirectory() const {
        const QString path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QDir().mkpath(path);
        return path;
    }
    QString runtimePath() const {
#ifdef Q_OS_WIN
        return QCoreApplication::applicationDirPath() + "/game-runtime.exe";
#else
        return QCoreApplication::applicationDirPath() + "/game-runtime";
#endif
    }
    void chooseAndLaunch() {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Choose Game Boy ROM or ZIP"),
            QStandardPaths::writableLocation(QStandardPaths::HomeLocation),
            tr("Game Boy ROMs and ZIP archives (*.gb *.gbc *.sgb *.zip);;All files (*)"));
        if (path.isEmpty()) return;
        selectedPath = path;
        launchSelected();
    }
    void launchSelected() {
        QFile input(selectedPath);
        if (!input.open(QIODevice::ReadOnly)) {
            QMessageBox::critical(this, tr("N0Rec"), tr("Cannot open the selected file:\n%1").arg(input.errorString()));
            return;
        }
        const QByteArray bytes = input.readAll();
        input.close();
        QByteArray rom;
        QString error;
        if (QFileInfo(selectedPath).suffix().compare("zip", Qt::CaseInsensitive) == 0) {
            if (!romFromZip(bytes, rom, error)) {
                QMessageBox::critical(this, tr("N0Rec"), error);
                return;
            }
        } else {
            rom = bytes;
            if (!isRomName(selectedPath) || rom.size() < 0x150) {
                QMessageBox::critical(this, tr("N0Rec"), tr("Choose a valid .gb, .gbc or .sgb ROM."));
                return;
            }
        }

        const QString localRom = dataDirectory() + "/game.gb";
        QSaveFile out(localRom);
        if (!out.open(QIODevice::WriteOnly) || out.write(rom) != rom.size() || !out.commit()) {
            QMessageBox::critical(this, tr("N0Rec"), tr("Could not save the selected ROM in the application data directory."));
            return;
        }
        const QString runtime = runtimePath();
        if (!QFileInfo(runtime).isExecutable()) {
            QMessageBox::critical(this, tr("N0Rec"), tr("SDL3 game runtime was not found:\n%1").arg(runtime));
            return;
        }
        chooseButton->setEnabled(false);
        status->setText(tr("Starting game…"));
        auto *process = new QProcess(this);
        process->setProgram(runtime);
        process->setArguments({localRom});
        process->setWorkingDirectory(dataDirectory());
        connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError) {
            status->setText(tr("Could not start the game: %1").arg(process->errorString()));
            chooseButton->setEnabled(true);
            process->deleteLater();
        });
        connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                this, [this, process](int, QProcess::ExitStatus) {
            chooseButton->setEnabled(true);
            status->setText(tr("Game closed. Select a ROM to play again."));
            process->deleteLater();
        });
        process->start();
    }

public:
    Launcher() {
        setWindowTitle(tr("N0Rec"));
        setMinimumWidth(440);
        auto *layout = new QVBoxLayout(this);
        auto *heading = new QLabel(tr("<h2>N0Rec</h2><p>Select a Game Boy ROM to start.</p>"));
        heading->setTextFormat(Qt::RichText);
        layout->addWidget(heading);
        chooseButton = new QPushButton(tr("Choose ROM…"));
        chooseButton->setDefault(true);
        layout->addWidget(chooseButton);
        status = new QLabel(tr("No ROM selected."));
        status->setWordWrap(true);
        layout->addWidget(status);
        connect(chooseButton, &QPushButton::clicked, this, [this] { chooseAndLaunch(); });
    }
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    Launcher launcher;
    if (argc > 1 && QString::fromLocal8Bit(argv[1]) == "--smoke-test")
        return 0;
    launcher.show();
    return app.exec();
}

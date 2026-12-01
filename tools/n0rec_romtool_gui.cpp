#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include <QKeySequence>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenuBar>
#include <QPixmap>
#include <QAbstractItemView>
#include <QStringList>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStatusBar>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QWidget>
#include <QCloseEvent>
#include <QSaveFile>
#include <QRegularExpression>
#include <algorithm>

class RomToolWindow final : public QMainWindow {
public:
    RomToolWindow() {
        setWindowTitle("N0Rec ROMTool");
        resize(1100, 760);

        tabs = new QTabWidget(this);
        setCentralWidget(tabs);
        buildInspectorTab();
        buildStringsTab();
        buildHexTab();
        buildTilesTab();

        auto *fileMenu = menuBar()->addMenu("&File");
        fileMenu->addAction("Open ROM...", QKeySequence::Open, this, [this] { openRom(); });
        fileMenu->addAction("Save", QKeySequence::Save, this, [this] { saveRom(); });
        fileMenu->addAction("Save As...", QKeySequence::SaveAs, this, [this] { saveRomAs(); });
        fileMenu->addSeparator();
        fileMenu->addAction("Quit", QKeySequence::Quit, this, [this] { close(); });
        statusBar()->showMessage("Open a GB, GBC, or iNES ROM to begin");
    }

protected:
    void closeEvent(QCloseEvent *event) override {
        if (modified && QMessageBox::question(this, "Unsaved changes",
                "Discard unsaved ROM changes?") != QMessageBox::Yes) {
            event->ignore();
            return;
        }
        event->accept();
    }

private:
    QByteArray bytes;
    QString filePath;
    bool modified = false;
    bool refreshingHex = false;
    bool rawBinary = false;
    QTabWidget *tabs = nullptr;
    QPlainTextEdit *inspector = nullptr;
    QTableWidget *stringsTable = nullptr;
    QTableWidget *hexTable = nullptr;
    QSpinBox *minStringLength = nullptr;
    QSpinBox *hexOffset = nullptr;
    QLineEdit *hexSearch = nullptr;
    QLabel *tilePreview = nullptr;
    QImage tileImage;
    QComboBox *tileMode = nullptr;
    QComboBox *tilePalette = nullptr;
    QSpinBox *tileOffset = nullptr;
    QLineEdit *gbTitle = nullptr;
    QSpinBox *gbCgbFlag = nullptr;
    QSpinBox *gbCartType = nullptr;
    QSpinBox *gbRomSizeCode = nullptr;
    QSpinBox *gbRamSizeCode = nullptr;

    static QString hexValue(quint64 value, int width = 2) {
        return QString("0x%1").arg(value, width, 16, QLatin1Char('0')).toUpper();
    }

    bool isNes() const {
        return bytes.size() >= 16 && bytes.left(4) == QByteArray("NES\x1a", 4);
    }

    bool isGb() const {
        if (bytes.size() < 0x150) return false;
        const QString suffix = QFileInfo(filePath).suffix().toLower();
        if (suffix == "gb" || suffix == "gbc" || suffix == "sgb") return true;
        unsigned char checksum = 0;
        for (int i = 0x134; i <= 0x14c; ++i)
            checksum = static_cast<unsigned char>(
                checksum - static_cast<unsigned char>(bytes[i]) - 1);
        return checksum == static_cast<unsigned char>(bytes[0x14d]);
    }

    void buildInspectorTab() {
        auto *page = new QWidget;
        auto *layout = new QVBoxLayout(page);
        inspector = new QPlainTextEdit;
        inspector->setReadOnly(true);
        inspector->setPlaceholderText("ROM header and cartridge information will appear here.");
        layout->addWidget(inspector);

        auto *form = new QFormLayout;
        gbTitle = new QLineEdit;
        auto makeByteField = [] {
            auto *field = new QSpinBox;
            field->setRange(0, 255);
            field->setDisplayIntegerBase(16);
            field->setPrefix("0x");
            field->setMaximumWidth(130);
            return field;
        };
        gbCgbFlag = makeByteField();
        gbCartType = makeByteField();
        gbRomSizeCode = makeByteField();
        gbRamSizeCode = makeByteField();
        auto *applyHeader = new QPushButton("Apply GB header fields");
        form->addRow("Game Boy title", gbTitle);
        form->addRow("CGB flag (0x143)", gbCgbFlag);
        form->addRow("Cartridge type (0x147)", gbCartType);
        form->addRow("ROM size code (0x148)", gbRomSizeCode);
        form->addRow("RAM size code (0x149)", gbRamSizeCode);
        form->addRow("", applyHeader);
        layout->addLayout(form);
        connect(applyHeader, &QPushButton::clicked, this, [this] { applyGbHeader(); });
        tabs->addTab(page, "Inspector");
    }

    void buildStringsTab() {
        auto *page = new QWidget;
        auto *layout = new QVBoxLayout(page);
        auto *controls = new QHBoxLayout;
        minStringLength = new QSpinBox;
        minStringLength->setRange(2, 128);
        minStringLength->setValue(4);
        auto *scan = new QPushButton("Scan strings");
        controls->addWidget(new QLabel("Minimum length"));
        controls->addWidget(minStringLength);
        controls->addWidget(scan);
        controls->addStretch();
        layout->addLayout(controls);
        stringsTable = new QTableWidget(0, 2);
        stringsTable->setHorizontalHeaderLabels({"File offset", "ASCII string"});
        stringsTable->horizontalHeader()->setStretchLastSection(true);
        stringsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        stringsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        layout->addWidget(stringsTable);
        connect(scan, &QPushButton::clicked, this, [this] { scanStrings(); });
        connect(stringsTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
            if (auto *item = stringsTable->item(row, 0)) {
                bool ok = false;
                const int offset = item->text().toInt(&ok, 16);
                if (ok) { hexOffset->setValue(offset); refreshHex(); tabs->setCurrentIndex(2); }
            }
        });
        tabs->addTab(page, "Strings");
    }

    void buildHexTab() {
        auto *page = new QWidget;
        auto *layout = new QVBoxLayout(page);
        auto *controls = new QHBoxLayout;
        hexOffset = new QSpinBox;
        hexOffset->setRange(0, 0x7fffffff);
        hexOffset->setDisplayIntegerBase(16);
        hexOffset->setPrefix("0x");
        hexOffset->setMaximumWidth(150);
        auto *go = new QPushButton("Go");
        hexSearch = new QLineEdit;
        hexSearch->setPlaceholderText("Search hex bytes, e.g. 4E 30 52 45 43");
        auto *search = new QPushButton("Find next");
        controls->addWidget(new QLabel("Offset"));
        controls->addWidget(hexOffset);
        controls->addWidget(go);
        controls->addSpacing(20);
        controls->addWidget(hexSearch, 1);
        controls->addWidget(search);
        layout->addLayout(controls);
        hexTable = new QTableWidget(512, 17);
        QStringList headers{"Offset"};
        for (int i = 0; i < 16; ++i) headers << QString("%1").arg(i, 2, 16, QLatin1Char('0')).toUpper();
        hexTable->setHorizontalHeaderLabels(headers);
        hexTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        for (int i = 1; i < 17; ++i) hexTable->horizontalHeader()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
        hexTable->verticalHeader()->setVisible(false);
        hexTable->setAlternatingRowColors(true);
        layout->addWidget(hexTable);
        connect(go, &QPushButton::clicked, this, [this] { refreshHex(); });
        connect(hexOffset, qOverload<int>(&QSpinBox::valueChanged), this, [this] { refreshHex(); });
        connect(search, &QPushButton::clicked, this, [this] { findHex(); });
        connect(hexTable, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
            if (refreshingHex || !item || item->column() == 0) return;
            bool ok = false;
            const int value = item->text().toInt(&ok, 16);
            const int row = item->row();
            const int col = item->column() - 1;
            const qint64 base = static_cast<qint64>(hexOffset->value() & ~15);
            const qint64 offset = base + row * 16 + col;
            if (!ok || value < 0 || value > 255 || offset < 0 || offset >= bytes.size()) {
                refreshHex();
                return;
            }
            bytes[static_cast<int>(offset)] = static_cast<char>(value);
            modified = true;
            setWindowModified(true);
            statusBar()->showMessage(QString("Modified byte at %1").arg(hexValue(offset, 6)));
            updateInspector();
        });
        tabs->addTab(page, "Hex Editor");
    }

    void buildTilesTab() {
        auto *page = new QWidget;
        auto *layout = new QVBoxLayout(page);
        auto *controls = new QHBoxLayout;
        tileMode = new QComboBox;
        tileMode->addItems({"GB / DMG VRAM dump", "GBC VRAM bank 0 dump",
                            "CGB VRAM bank 1 dump", "NES CHR ROM / dump"});
        tilePalette = new QComboBox;
        tilePalette->addItems({"DMG green", "Grayscale", "Amber", "Blue LCD"});
        tileOffset = new QSpinBox;
        tileOffset->setRange(0, 0x7fffffff);
        tileOffset->setDisplayIntegerBase(16);
        tileOffset->setPrefix("0x");
        tileOffset->setMaximumWidth(160);
        auto *render = new QPushButton("Render tiles");
        auto *exportPng = new QPushButton("Export PNG...");
        controls->addWidget(new QLabel("Format"));
        controls->addWidget(tileMode);
        controls->addSpacing(20);
        controls->addWidget(new QLabel("Palette"));
        controls->addWidget(tilePalette);
        controls->addSpacing(12);
        controls->addWidget(new QLabel("Data offset"));
        controls->addWidget(tileOffset);
        controls->addWidget(render);
        controls->addWidget(exportPng);
        controls->addStretch();
        layout->addLayout(controls);
        auto *note = new QLabel("Reads raw 2bpp tile data from the selected ROM or .bin/.vram dump. For CGB, open the desired VRAM bank dump; this is not a live emulator memory connection and does not decompress game-specific assets.");
        note->setWordWrap(true);
        layout->addWidget(note);
        tilePreview = new QLabel;
        tilePreview->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        tilePreview->setMinimumSize(512, 256);
        auto *scroll = new QScrollArea;
        scroll->setWidget(tilePreview);
        scroll->setWidgetResizable(true);
        layout->addWidget(scroll);
        connect(render, &QPushButton::clicked, this, [this] { renderTiles(); });
        connect(exportPng, &QPushButton::clicked, this, [this] { exportTiles(); });
        connect(tileMode, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { renderTiles(); });
        connect(tilePalette, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { renderTiles(); });
        tabs->addTab(page, "Tiles / VRAM");
    }

    void openRom() {
        if (modified && QMessageBox::question(this, "Unsaved changes", "Discard changes and open another ROM?") != QMessageBox::Yes)
            return;
        const QString path = QFileDialog::getOpenFileName(this, "Open ROM", {},
            "ROM and VRAM data (*.gb *.gbc *.sgb *.nes *.unf *.unif *.bin *.vram);;All files (*)");
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            QMessageBox::critical(this, "Open failed", file.errorString());
            return;
        }
        bytes = file.readAll();
        if (bytes.isEmpty()) {
            QMessageBox::critical(this, "Open failed", "The selected file is empty.");
            return;
        }
        filePath = path;
        const QString suffix = QFileInfo(path).suffix().toLower();
        rawBinary = (suffix == "vram") || (suffix == "bin" && !isNes() && !isGb());
        modified = false;
        setWindowModified(false);
        setWindowTitle("N0Rec ROMTool — " + QFileInfo(path).fileName() + "[*]");
        hexOffset->setValue(0);
        tileOffset->setValue(0);
        updateInspector();
        scanStrings();
        refreshHex();
        renderTiles();
        statusBar()->showMessage(QString("Loaded %1 (%2 bytes)").arg(path).arg(bytes.size()));
    }

    void updateInspector() {
        if (bytes.isEmpty()) return;
        QString text;
        if (isNes()) {
            const auto u = [this](int i) { return static_cast<unsigned char>(bytes[i]); };
            const bool nes2 = (u(7) & 0x0c) == 0x08;
            unsigned mapper = (u(6) >> 4) | (u(7) & 0xf0);
            unsigned submapper = 0;
            quint64 prg = static_cast<quint64>(u(4)) * 16384u;
            quint64 chr = static_cast<quint64>(u(5)) * 8192u;
            if (nes2) {
                mapper |= (u(8) & 0x0f) << 8;
                submapper = u(8) >> 4;
                const unsigned prgMsb = u(9) & 0x0f;
                const unsigned chrMsb = u(9) >> 4;
                prg = prgMsb == 0x0f
                    ? (static_cast<quint64>(1) << (u(4) >> 2)) * ((u(4) & 3) * 2 + 1)
                    : static_cast<quint64>((prgMsb << 8) | u(4)) * 16384u;
                chr = chrMsb == 0x0f
                    ? (static_cast<quint64>(1) << (u(5) >> 2)) * ((u(5) & 3) * 2 + 1)
                    : static_cast<quint64>((chrMsb << 8) | u(5)) * 8192u;
            }
            text = QString("System: NES\nFormat: %1\nMapper: %2\nSubmapper: %3\nPRG ROM: %4 bytes\nCHR ROM: %5 bytes\nTrainer: %6\nMirroring: %7\nActual file size: %8 bytes")
                .arg(nes2 ? "NES 2.0" : "iNES 1.0").arg(mapper).arg(nes2 ? QString::number(submapper) : QStringLiteral("n/a")).arg(prg).arg(chr)
                .arg((u(6) & 4) ? "512 bytes" : "none")
                .arg((u(6) & 8) ? "four-screen" : ((u(6) & 1) ? "vertical" : "horizontal"))
                .arg(bytes.size());
            gbTitle->setEnabled(false);
            gbTitle->setText("Not present in the iNES header");
            gbCgbFlag->setEnabled(false);
            gbCartType->setEnabled(false);
            gbRomSizeCode->setEnabled(false);
            gbRamSizeCode->setEnabled(false);
        } else if (rawBinary) {
            text = QString("System: Raw binary / VRAM data\\nSize: %1 bytes\\nUse the Tiles tab to select a 2bpp layout and palette.")
                .arg(bytes.size());
            gbTitle->setEnabled(false);
            gbTitle->setText("Raw binary data");
            gbCgbFlag->setEnabled(false);
            gbCartType->setEnabled(false);
            gbRomSizeCode->setEnabled(false);
            gbRamSizeCode->setEnabled(false);
        } else if (isGb()) {
            const auto u = [this](int i) { return static_cast<unsigned char>(bytes[i]); };
            const unsigned cart = u(0x147), cgb = u(0x143);
            const unsigned romCode = u(0x148), ramCode = u(0x149);
            QString title = QString::fromLatin1(bytes.mid(0x134, (cgb & 0x80) ? 11 : 16).split('\0').first());
            unsigned char checksum = 0;
            for (int i = 0x134; i <= 0x14c; ++i) checksum = static_cast<unsigned char>(checksum - u(i) - 1);
            unsigned global = 0;
            for (int i = 0; i < bytes.size(); ++i) if (i != 0x14e && i != 0x14f) global = (global + u(i)) & 0xffff;
            const unsigned storedGlobal = (u(0x14e) << 8) | u(0x14f);
            text = QString("System: Game Boy\nTitle: %1\nCartridge type: %2\nCGB mode: %3\nROM size code: %4\nRAM size code: %5\nHeader checksum: %6\nGlobal checksum: %7\nActual file size: %8 bytes")
                .arg(title).arg(hexValue(cart)).arg(cgb == 0xc0 ? "CGB-only" : ((cgb & 0x80) ? "CGB-compatible" : "DMG"))
                .arg(hexValue(romCode)).arg(hexValue(ramCode))
                .arg(checksum == u(0x14d) ? "valid" : "INVALID")
                .arg(global == storedGlobal ? "valid" : "INVALID").arg(bytes.size());
            gbTitle->setEnabled(true);
            gbTitle->setText(title);
            gbCgbFlag->setEnabled(true);
            gbCartType->setEnabled(true);
            gbRomSizeCode->setEnabled(true);
            gbRamSizeCode->setEnabled(true);
            gbCgbFlag->setValue(cgb);
            gbCartType->setValue(cart);
            gbRomSizeCode->setValue(romCode);
            gbRamSizeCode->setValue(ramCode);
        } else {
            text = "Unknown or truncated ROM format.";
            gbTitle->setEnabled(false);
            gbTitle->clear();
            gbCgbFlag->setEnabled(false);
            gbCartType->setEnabled(false);
            gbRomSizeCode->setEnabled(false);
            gbRamSizeCode->setEnabled(false);
        }
        inspector->setPlainText(text);
    }

    void applyGbHeader() {
        if (isNes() || rawBinary || !isGb()) return;
        const int length = (gbCgbFlag->value() & 0x80) ? 11 : 16;
        QByteArray title = gbTitle->text().toLatin1();
        if (title.size() > length) {
            QMessageBox::warning(this, "Title too long", QString("This header has a %1-byte title field.").arg(length));
            return;
        }
        title.resize(length, '\0');
        bytes[0x143] = static_cast<char>(gbCgbFlag->value());
        bytes.replace(0x134, length, title);
        bytes[0x147] = static_cast<char>(gbCartType->value());
        bytes[0x148] = static_cast<char>(gbRomSizeCode->value());
        bytes[0x149] = static_cast<char>(gbRamSizeCode->value());
        unsigned char checksum = 0;
        for (int i = 0x134; i <= 0x14c; ++i)
            checksum = static_cast<unsigned char>(checksum - static_cast<unsigned char>(bytes[i]) - 1);
        bytes[0x14d] = static_cast<char>(checksum);
        unsigned global = 0;
        for (int i = 0; i < bytes.size(); ++i)
            if (i != 0x14e && i != 0x14f) global = (global + static_cast<unsigned char>(bytes[i])) & 0xffff;
        bytes[0x14e] = static_cast<char>(global >> 8);
        bytes[0x14f] = static_cast<char>(global);
        modified = true;
        setWindowModified(true);
        updateInspector();
        refreshHex();
        statusBar()->showMessage("GB title updated and header/global checksums recalculated");
    }

    void scanStrings() {
        stringsTable->setRowCount(0);
        if (bytes.isEmpty()) return;
        const int minimum = minStringLength->value();
        int i = 0;
        while (i < bytes.size()) {
            const int start = i;
            while (i < bytes.size()) {
                const unsigned char c = static_cast<unsigned char>(bytes[i]);
                if (c < 0x20 || c > 0x7e) break;
                ++i;
            }
            if (i - start >= minimum) {
                const int row = stringsTable->rowCount();
                stringsTable->insertRow(row);
                stringsTable->setItem(row, 0, new QTableWidgetItem(QString("%1").arg(start, 8, 16, QLatin1Char('0')).toUpper()));
                stringsTable->setItem(row, 1, new QTableWidgetItem(QString::fromLatin1(bytes.constData() + start, i - start)));
            }
            if (i == start) ++i;
        }
        statusBar()->showMessage(QString("Found %1 printable strings").arg(stringsTable->rowCount()));
    }

    void refreshHex() {
        if (!hexTable || bytes.isEmpty()) return;
        refreshingHex = true;
        const int base = hexOffset->value() & ~15;
        for (int row = 0; row < hexTable->rowCount(); ++row) {
            const int rowOffset = base + row * 16;
            auto *address = new QTableWidgetItem(QString("%1").arg(rowOffset, 8, 16, QLatin1Char('0')).toUpper());
            address->setFlags(address->flags() & ~Qt::ItemIsEditable);
            hexTable->setItem(row, 0, address);
            for (int col = 0; col < 16; ++col) {
                const int offset = rowOffset + col;
                auto *cell = new QTableWidgetItem(offset < bytes.size()
                    ? QString("%1").arg(static_cast<unsigned char>(bytes[offset]), 2, 16, QLatin1Char('0')).toUpper()
                    : QString());
                if (offset >= bytes.size()) cell->setFlags(cell->flags() & ~Qt::ItemIsEditable);
                hexTable->setItem(row, col + 1, cell);
            }
        }
        refreshingHex = false;
    }

    void findHex() {
        QByteArray pattern = QByteArray::fromHex(hexSearch->text().toLatin1());
        if (pattern.isEmpty()) {
            QMessageBox::information(this, "Hex search", "Enter a non-empty hex byte pattern.");
            return;
        }
        const qsizetype start = std::min<qsizetype>(hexOffset->value() + 1, bytes.size());
        qsizetype found = bytes.indexOf(pattern, start);
        if (found < 0 && start > 0) found = bytes.indexOf(pattern, 0);
        if (found < 0) {
            statusBar()->showMessage("Pattern not found");
            return;
        }
        hexOffset->setValue(static_cast<int>(found));
        refreshHex();
        statusBar()->showMessage(QString("Pattern found at %1").arg(hexValue(found, 6)));
    }

    void renderTiles() {
        if (bytes.isEmpty()) return;
        const int start = tileOffset->value();
        tileImage = QImage(128, 128, QImage::Format_RGB32);
        static const QRgb palettes[4][4] = {
            {qRgb(224,248,208), qRgb(136,192,112), qRgb(52,104,86), qRgb(8,24,32)},
            {qRgb(255,255,255), qRgb(170,170,170), qRgb(85,85,85), qRgb(0,0,0)},
            {qRgb(255,240,190), qRgb(205,155,90), qRgb(135,85,45), qRgb(45,25,15)},
            {qRgb(215,235,255), qRgb(135,175,215), qRgb(65,105,155), qRgb(15,35,75)}
        };
        const QRgb *shades = palettes[tilePalette->currentIndex()];
        tileImage.fill(shades[0]);
        for (int tile = 0; tile < 64; ++tile) {
            const int base = start + tile * 16;
            if (base < 0 || base + 15 >= bytes.size()) break;
            const int tx = (tile % 8) * 8, ty = (tile / 8) * 8;
            for (int y = 0; y < 8; ++y) {
                const unsigned char lo = static_cast<unsigned char>(bytes[base + y]);
                const unsigned char hi = static_cast<unsigned char>(bytes[base + y + 8]);
                for (int x = 0; x < 8; ++x) {
                    const int bit = 7 - x;
                    const int color = ((lo >> bit) & 1) | (((hi >> bit) & 1) << 1);
                    tileImage.setPixel(tx + x, ty + y, shades[color]);
                }
            }
        }
        tilePreview->setPixmap(QPixmap::fromImage(tileImage).scaled(tileImage.size() * 3, Qt::KeepAspectRatio, Qt::FastTransformation));
        statusBar()->showMessage(QString("Rendered up to 64 tiles from %1 — %2, %3")
            .arg(hexValue(start, 6)).arg(tileMode->currentText()).arg(tilePalette->currentText()));
    }

    void exportTiles() {
        if (tileImage.isNull()) {
            QMessageBox::information(this, "Tile export", "Render a tile preview first.");
            return;
        }
        const QString path = QFileDialog::getSaveFileName(this, "Export tile atlas", "tiles.png", "PNG image (*.png)");
        if (path.isEmpty()) return;
        if (!tileImage.save(path, "PNG")) {
            QMessageBox::critical(this, "Export failed", "Could not write the PNG image.");
            return;
        }
        statusBar()->showMessage(QString("Exported tile atlas to %1").arg(path));
    }

    void saveRom() {
        if (bytes.isEmpty()) return;
        if (filePath.isEmpty()) { saveRomAs(); return; }
        QSaveFile file(filePath);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            QMessageBox::critical(this, "Save failed", file.errorString());
            return;
        }
        modified = false;
        setWindowModified(false);
        statusBar()->showMessage("ROM saved");
    }

    void saveRomAs() {
        if (bytes.isEmpty()) return;
        const QString path = QFileDialog::getSaveFileName(this, "Save ROM As", filePath,
            "ROM and VRAM data (*.gb *.gbc *.nes *.bin *.vram);;All files (*)");
        if (path.isEmpty()) return;
        filePath = path;
        saveRom();
        setWindowTitle("N0Rec ROMTool — " + QFileInfo(path).fileName() + "[*]");
    }
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    RomToolWindow window;
    if (argc > 1 && QString::fromLocal8Bit(argv[1]) == "--smoke-test")
        return 0;
    window.show();
    return app.exec();
}

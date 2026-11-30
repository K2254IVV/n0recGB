// N0Rec / GB: фронтенд на Qt6 (Widgets + Multimedia). Собирается флагом -DN0REC_FRONTEND=qt6.
// Первый запуск: диалог выбора ROM -> ROM копируется рядом с игрой (game.gb), потом диалога нет.
// Рядом лежат: game.gb, game.sav, config.ini. Папка: рядом с exe, а если туда нельзя писать - AppData.
#include <QApplication>
#include <QAudioFormat>
#include <QAudioSink>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QImage>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMainWindow>
#include <QMediaDevices>
#include <QMenuBar>
#include <QMessageBox>
#include <QMutex>
#include <QPainter>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>
#include <QWidget>
#include <atomic>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstring>
#include <vector>

extern "C" {
#include "gb_rt.h"
#include "config.h"
void gb_set_keys(uint8_t dir, uint8_t btn);
}

int gb_max_frames = 0;
const char *gb_ppm_path = nullptr;

#ifdef N0REC_EMBED_ROM
extern "C" const uint8_t GEN_ROM_DATA[];
extern "C" const size_t GEN_ROM_SIZE;
#endif

static uint32_t crc32_of(const QByteArray &d) {
    uint32_t t[256];
    for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; }
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned char b : d) c = t[(c ^ b) & 255] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

// ---------------- звук: кольцевой буфер + pull-устройство ----------------
static QMutex g_amtx;
static std::vector<int16_t> g_audio;
static void audio_push(int16_t l, int16_t r) {
    QMutexLocker lk(&g_amtx);
    g_audio.push_back(l);
    g_audio.push_back(r);
    size_t cap = (size_t)gb_cfg.sample_rate * 2 / 5 * 2; // не больше 0.4 с задержки
    if (g_audio.size() > cap) g_audio.erase(g_audio.begin(), g_audio.begin() + (g_audio.size() - cap));
}
class AudioPull : public QIODevice {
public:
    qint64 readData(char *data, qint64 maxlen) override {
        QMutexLocker lk(&g_amtx);
        qint64 have = (qint64)g_audio.size() * 2, n = std::min(have, maxlen);
        if (n > 0) { std::memcpy(data, g_audio.data(), (size_t)n); g_audio.erase(g_audio.begin(), g_audio.begin() + n / 2); }
        if (n < maxlen) std::memset(data + n, 0, (size_t)(maxlen - n));
        return maxlen;
    }
    qint64 writeData(const char *, qint64) override { return 0; }
    qint64 bytesAvailable() const override { return 1 << 16; }
};

// ---------------- экран ----------------
static QMutex g_imtx;
static QImage g_img;
static std::atomic<int> g_quit{0};
static std::atomic<bool> g_linear{false};
static std::atomic<uint64_t> g_mapdown{0}; // бит на каждую привязку клавиша->действие
struct KeyMap { int key; int act; };
static std::vector<KeyMap> g_keymap;       // не больше 64 штук

static double aspect_ratio() { // отношение ширины к высоте кадра; 0 = растянуть на всё окно
    const char *a = gb_cfg.aspect;
    int w = 0, h = 0;
    if (sscanf(a, "%d:%d", &w, &h) == 2 && w > 0 && h > 0) return (double)w / h;
    return 160.0 / 144.0;
}

class Screen : public QWidget {
public:
    Screen() { setFocusPolicy(Qt::StrongFocus); setMinimumSize(160, 144); setAutoFillBackground(false); }
    void keyPressEvent(QKeyEvent *e) override { handle(e, true); }
    void keyReleaseEvent(QKeyEvent *e) override { handle(e, false); }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), Qt::black);
        QImage img;
        { QMutexLocker lk(&g_imtx); img = g_img; }
        if (img.isNull()) return;
        QRect r;
        const QString mode = QString::fromUtf8(gb_cfg.aspect);
        if (mode == "stretch") r = rect();
        else if (mode == "integer") {
            int s = std::max(1, std::min(width() / 160, height() / 144));
            r = QRect((width() - 160 * s) / 2, (height() - 144 * s) / 2, 160 * s, 144 * s);
        } else {
            double ar = mode == "fit" ? 160.0 / 144.0 : aspect_ratio(); // W:H - картинка растягивается до этого формата
            double s = std::min(width() / ar, (double)height());
            int w = (int)(s * ar), h = (int)s;
            r = QRect((width() - w) / 2, (height() - h) / 2, w, h);
        }
        p.setRenderHint(QPainter::SmoothPixmapTransform, g_linear.load());
        p.drawImage(r, img);
    }
private:
    void handle(QKeyEvent *e, bool down) {
        if (e->isAutoRepeat()) return;
        int k = e->key();
        if (down && k == Qt::Key_Return && (e->modifiers() & Qt::AltModifier)) { toggleFs(); return; }
        for (size_t i = 0; i < g_keymap.size(); i++)
            if (g_keymap[i].key == k) {
                if (down) g_mapdown |= (1ull << i); else g_mapdown &= ~(1ull << i);
            }
    }
public:
    void toggleFs() { QWidget *w = window(); w->isFullScreen() ? w->showNormal() : w->showFullScreen(); }
};
static Screen *g_screen;

// ---------------- платформенные хуки для рантайма (вызываются из потока эмуляции) ----------------
extern "C" void gb_platform_frame(void) {
    static uint32_t big[GB_BUF_PIXELS];
    static auto next = std::chrono::steady_clock::now();
    static int frames = 0, skip_streak = 0;
    static uint64_t prev_down = 0;
    static std::chrono::steady_clock::time_point last_present;
    frames++;
    const bool was_skipped = gb_skip_render != 0;

    // действия из состояния клавиш
    uint64_t md = g_mapdown.load();
    int act[GB_ACT_COUNT] = {0};
    for (size_t i = 0; i < g_keymap.size(); i++) if (md >> i & 1) act[g_keymap[i].act] = 1;
    int dir = act[GB_ACT_RIGHT] | act[GB_ACT_LEFT] << 1 | act[GB_ACT_UP] << 2 | act[GB_ACT_DOWN] << 3;
    int btn = act[GB_ACT_A] | act[GB_ACT_B] << 1 | act[GB_ACT_SELECT] << 2 | act[GB_ACT_START] << 3;
    if ((dir & 3) == 3) dir &= ~3;
    if ((dir & 12) == 12) dir &= ~12;
    gb_set_keys((uint8_t)dir, (uint8_t)btn);
    if (act[GB_ACT_EXIT]) g_quit = 1;
    static int fs_prev = 0;
    if (act[GB_ACT_FULLSCREEN] && !fs_prev) QMetaObject::invokeMethod(g_screen, [] { g_screen->toggleFs(); }, Qt::QueuedConnection);
    fs_prev = act[GB_ACT_FULLSCREEN];
    (void)prev_down;

    const int ff = act[GB_ACT_FF];
    const int sp = ff ? gb_cfg.ff_speed : gb_cfg.speed;
    const bool unlimited = sp <= 0;
    const auto now0 = std::chrono::steady_clock::now();

    bool present = !was_skipped;
    if (present && unlimited && now0 - last_present < std::chrono::milliseconds(8)) present = false;
    if (present) {
        int k = gb_compose(big);
        QImage im(160 * k, 144 * k, QImage::Format_ARGB32);
        std::memcpy(im.bits(), big, (size_t)160 * 144 * k * k * 4);
        { QMutexLocker lk(&g_imtx); g_img = im; }
        QMetaObject::invokeMethod(g_screen, [] { g_screen->update(); }, Qt::QueuedConnection);
        last_present = now0;
    }
    if (ff || gb_cfg.speed != 100) { QMutexLocker lk(&g_amtx); g_audio.clear(); }

    if (g_quit.load() || (gb_max_frames && frames >= gb_max_frames)) {
        if (const char *sp2 = getenv("N0REC_QT_SHOT")) /* отладка: скриншот окна */
            QMetaObject::invokeMethod(g_screen, [sp2] { g_screen->grab().save(QString::fromUtf8(sp2)); }, Qt::BlockingQueuedConnection);
        gb_shutdown(0);
    }
    if (!unlimited) {
        const auto fns = std::chrono::nanoseconds((long long)16742706 * 100 / sp);
        next += fns;
        auto now = std::chrono::steady_clock::now();
        if (next > now) {
            if (next - now > std::chrono::milliseconds(2)) std::this_thread::sleep_until(next - std::chrono::milliseconds(2));
            while (std::chrono::steady_clock::now() < next) {}
            skip_streak = 0;
        } else if (now - next > std::chrono::milliseconds(100)) { next = now; skip_streak = 0; }
        gb_skip_render = gb_cfg.frameskip_auto && now > next + fns && skip_streak < 4;
        skip_streak = gb_skip_render ? skip_streak + 1 : 0;
    } else {
        next = std::chrono::steady_clock::now();
        gb_skip_render = (frames & 7) != 0;
    }
}
// gb_shutdown() уже сохранил .sav; завершаем процесс жёстко, чтобы не гонять деструкторы Qt из потока эмуляции
extern "C" void gb_platform_quit(void) { fflush(stdout); fflush(stderr); std::_Exit(0); }

class EmuThread : public QThread { void run() override { gb_run(); } };

// ---------------- выбор/копирование ROM ----------------
// Диалог "Choose a path to ROM…": поле пути + Browse… + OK. После OK ROM копируется в game.gb и больше не спрашивается.
static QString ask_rom_path() {
    QDialog dlg;
    dlg.setWindowTitle(QObject::tr("Choose a path to ROM…"));
    dlg.setMinimumWidth(480);
    auto *lay = new QVBoxLayout(&dlg);
    lay->addWidget(new QLabel(QObject::tr("Укажи ROM игры (нужен один раз, потом он копируется рядом с игрой):")));
    auto *row = new QHBoxLayout;
    auto *edit = new QLineEdit;
    auto *browse = new QPushButton(QObject::tr("Browse…"));
    row->addWidget(edit, 1);
    row->addWidget(browse);
    lay->addLayout(row);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    lay->addWidget(bb);
    bb->button(QDialogButtonBox::Ok)->setEnabled(false);
    QObject::connect(edit, &QLineEdit::textChanged, [&](const QString &t) { bb->button(QDialogButtonBox::Ok)->setEnabled(QFileInfo(t).isFile()); });
    QObject::connect(browse, &QPushButton::clicked, [&] {
        QString f = QFileDialog::getOpenFileName(&dlg, QObject::tr("ROM"), QStandardPaths::writableLocation(QStandardPaths::HomeLocation),
                                                 QObject::tr("Game Boy ROM (*.gb *.gbc *.bin);;Все файлы (*)"));
        if (!f.isEmpty()) edit->setText(f);
    });
    QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return QString();
    return edit->text();
}

static bool pick_rom(const QString &dst, const QString &preset) {
    QString src = preset;
    for (;;) {
        if (src.isEmpty()) src = ask_rom_path();
        if (src.isEmpty()) return false;
        QFile f(src);
        if (!f.open(QIODevice::ReadOnly)) { QMessageBox::warning(nullptr, "N0Rec", QObject::tr("Не могу открыть файл")); src.clear(); continue; }
        QByteArray d = f.readAll();
        f.close();
        if (crc32_of(d) != GEN_ROM_CRC32) {
            auto a = QMessageBox::question(nullptr, "N0Rec",
                QObject::tr("Этот ROM отличается от того, из которого сделана рекомпиляция (CRC32 %1, нужен %2).\n"
                            "Игра может работать неправильно. Использовать всё равно?")
                    .arg(crc32_of(d), 8, 16, QChar('0')).arg(GEN_ROM_CRC32, 8, 16, QChar('0')));
            if (a != QMessageBox::Yes) { src.clear(); if (!preset.isEmpty()) return false; continue; }
        }
        QFile::remove(dst);
        QFile out(dst);
        if (!out.open(QIODevice::WriteOnly) || out.write(d) != d.size()) {
            QMessageBox::critical(nullptr, "N0Rec", QObject::tr("Не удалось сохранить ROM в %1").arg(dst));
            return false;
        }
        return true;
    }
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QString presetRom;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) presetRom = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) gb_max_frames = atoi(argv[++i]);
    }
    QString dir = QCoreApplication::applicationDirPath();
    if (!QFileInfo(dir).isWritable()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir().mkpath(dir);
    }
    gb_config_load(dir.toUtf8().constData());
    for (int a = 0; a < GB_ACT_COUNT; a++) {
        char parts[8][32];
        int n = gb_bind_split(gb_cfg.binds[a], parts, 8);
        for (int i = 0; i < n; i++) {
            if (!strncmp(parts[i], "Pad:", 4)) continue; // геймпад только в SDL-версии
            QKeySequence ks(QString::fromUtf8(parts[i]));
            if (ks.isEmpty() || g_keymap.size() >= 64) continue;
            g_keymap.push_back({(int)ks[0].key(), a});
        }
    }
    g_linear = gb_filter_linear(gb_cfg.filter);

    QString savPath = dir + "/game.sav";
#ifdef N0REC_EMBED_ROM
    if (!gb_load_rom_mem(GEN_ROM_DATA, GEN_ROM_SIZE, savPath.toUtf8().constData())) return 1;
#else
    QString romPath = dir + "/game.gb";
    if (!presetRom.isEmpty()) {
        if (!pick_rom(romPath, presetRom)) return 0;
    } else if (!QFile::exists(romPath)) {
        // First launch: no local image yet, so the Qt ROM chooser is mandatory.
        if (!pick_rom(romPath, QString())) return 0;
    } else {
        // Do not silently run a stale ROM left by another build in this folder.
        QFile existing(romPath);
        bool validExisting = existing.open(QIODevice::ReadOnly);
        QByteArray existingData = validExisting ? existing.readAll() : QByteArray();
        if (validExisting) existing.close();
        if (!validExisting || crc32_of(existingData) != GEN_ROM_CRC32) {
            const auto answer = QMessageBox::question(nullptr, "N0Rec",
                QObject::tr("The saved game.gb does not match this recompile. Choose the correct ROM now?"));
            if (answer == QMessageBox::Yes) {
                if (!pick_rom(romPath, QString())) return 0;
            } else if (!validExisting) {
                QMessageBox::critical(nullptr, "N0Rec", QObject::tr("Cannot read the saved ROM."));
                return 1;
            }
        }
    }
    QFile rf(romPath);
    if (!rf.open(QIODevice::ReadOnly)) { QMessageBox::critical(nullptr, "N0Rec", QObject::tr("Не могу прочитать %1").arg(romPath)); return 1; }
    QByteArray rom = rf.readAll();
    rf.close();
    if (!gb_load_rom_mem((const uint8_t *)rom.constData(), (size_t)rom.size(), savPath.toUtf8().constData())) return 1;
#endif
    gb_reset();

    // звук
    AudioPull pull;
    QAudioSink *sink = nullptr;
    if (gb_cfg.audio_on && !QMediaDevices::defaultAudioOutput().isNull()) {
        QAudioFormat fmt;
        fmt.setSampleRate(gb_cfg.sample_rate);
        fmt.setChannelCount(2);
        fmt.setSampleFormat(QAudioFormat::Int16);
        sink = new QAudioSink(QMediaDevices::defaultAudioOutput(), fmt);
        sink->setBufferSize(gb_cfg.sample_rate / 10 * 4);
        pull.open(QIODevice::ReadOnly);
        apu_sink = audio_push;
        sink->start(&pull);
    }

    QMainWindow win;
    win.setWindowTitle(GEN_ROM_TITLE);
    g_screen = new Screen;
    win.setCentralWidget(g_screen);
    win.resize((int)(144 * aspect_ratio() * gb_cfg.win_scale + 0.5), 144 * gb_cfg.win_scale);
    if (gb_cfg.borderless) win.setWindowFlag(Qt::FramelessWindowHint, true);
    QMenu *mf = win.menuBar()->addMenu(QObject::tr("Файл"));
#ifndef N0REC_EMBED_ROM
    mf->addAction(QObject::tr("Заменить ROM…"), [&] {
        if (pick_rom(romPath, QString())) {
            gb_save();
            QProcess::startDetached(QCoreApplication::applicationFilePath(), {});
            g_quit = 1;
        }
    });
#endif
    mf->addAction(QObject::tr("Выход"), [&] { g_quit = 1; });
    QMenu *mv = win.menuBar()->addMenu(QObject::tr("Вид"));
    mv->addAction(QObject::tr("Полный экран (F11)"), [&] { win.isFullScreen() ? win.showNormal() : win.showFullScreen(); });
    if (gb_cfg.fullscreen) win.showFullScreen(); else win.show();
    g_screen->setFocus();

    EmuThread th;
    th.start();
    return app.exec();
}

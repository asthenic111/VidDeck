#include "dual_deck_player.h"
#include "async_shutdown_test_utils.h"

#include <QApplication>
#include <QDataStream>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QLoggingCategory>
#include <QPainter>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QWidget>
#include <gst/gst.h>

#include <cmath>
#include <iostream>

namespace {
bool require(bool condition, const char *message)
{
    std::cout << (condition ? "PASS: " : "FAIL: ") << message << '\n';
    return condition;
}
#define CHECK(condition, message) do { if (!require((condition), message)) return false; } while (false)

// This replacement exists only in this test process. Production initialization
// still uses its normal factory name, but cannot open a physical audio device.
bool substituteProgramSink()
{
    GstElement *fake = gst_element_factory_make("fakesink", nullptr);
    if (!fake) return false;
    const GType fakeType = G_OBJECT_TYPE(fake);
    gst_object_unref(fake);
    GstRegistry *registry = gst_registry_get();
    if (GstPluginFeature *feature = gst_registry_find_feature(
            registry, "wasapi2sink", GST_TYPE_ELEMENT_FACTORY)) {
        gst_registry_remove_feature(registry, feature);
        gst_object_unref(feature);
    }
    return gst_element_register(nullptr, "wasapi2sink", GST_RANK_NONE, fakeType);
}

bool writeWave(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    constexpr quint32 rate = 48000, frames = rate * 60, dataSize = frames * 4;
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + dataSize);
    stream.writeRawData("WAVEfmt ", 8);
    stream << quint32(16) << quint16(1) << quint16(2) << rate << quint32(rate * 4)
           << quint16(4) << quint16(16);
    stream.writeRawData("data", 4);
    stream << dataSize;
    for (quint32 index = 0; index < frames; ++index) {
        const qint16 sample = static_cast<qint16>(
            std::sin(6.283185307179586 * 440.0 * index / rate) * 2000.0);
        stream << sample << sample;
    }
    return stream.status() == QDataStream::Ok;
}

class Contract {
public:
    explicit Contract(DualDeckPlayer &player) : player_(player) { budget_.start(); }

    template<typename Predicate>
    bool wait(Predicate predicate, const char *message, int timeout = 8000)
    {
        QElapsedTimer elapsed;
        elapsed.start();
        do {
            QApplication::processEvents();
            player_.processBusMessages();
            if (predicate()) return require(true, message);
            QThread::msleep(5);
        } while (elapsed.elapsed() < timeout && budget_.elapsed() < 45000);
        std::cerr << "CUE=" << player_.cueErrorDetail().toStdString()
                  << " DSK=" << player_.dskErrorDetail().toStdString() << '\n';
        return require(false, message);
    }

    bool cueReady()
    {
        return wait([&] { return player_.cueStatus() == DualDeckPlayer::CueStatus::Ready; },
                    "public CUE reaches Ready");
    }

    bool fileAudio(const QStringList &paths)
    {
        using Source = DualDeckPlayer::DeckSource;
        CHECK(wait([&] { return player_.programAudioOutputReady(); }, "audio output is ready"),
              "file audio test has an output");
        player_.setMasterVolume(1.0);
        player_.setMasterMuted(false);
        player_.setFtbCoverage(0.0);
        const auto sustainedSignal = [&] {
            QElapsedTimer elapsed;
            elapsed.start();
            int input = 0, item = 0, master = 0;
            while (elapsed.elapsed() < 2200) {
                QApplication::processEvents();
                player_.processBusMessages();
                const auto levels = player_.audioLevels();
                if (elapsed.elapsed() > 500) {
                    input += levels.input.leftPeakDb > -55 || levels.input.rightPeakDb > -55;
                    item += levels.itemPostFader.leftPeakDb > -55 || levels.itemPostFader.rightPeakDb > -55;
                    master += levels.masterOutput.leftPeakDb > -55 || levels.masterOutput.rightPeakDb > -55;
                }
                QThread::msleep(20);
            }
            std::cout << "Sustained audio: input=" << input << " item=" << item
                      << " master=" << master << " position=" << player_.positionMs() << '\n';
            return input >= 10 && item >= 10 && master >= 10;
        };
        // The third TAKE reuses a deck whose previous graph was retired.
        for (int pass = 0; pass < 3; ++pass) {
            std::cout << "File audio pass " << pass << '\n';
            CHECK(player_.cue({Source::Type::File, paths.at(pass % paths.size())}) && cueReady()
                      && player_.takeCue(), "file prepares and takes on air");
            player_.setItemVolume(1.0);
            CHECK(player_.play() && sustainedSignal(), "file PCM continuously reaches input, item and master");
            CHECK(player_.pause() && player_.seek(1000) && player_.play() && sustainedSignal(),
                  "file PCM survives pause, seek and resume");
        }
        CHECK(player_.clearMedia() == DualDeckPlayer::ClearMediaResult::Cleared, "file audio test clears on air");
        return true;
    }

    bool run(const QString &wave, const QString &imageA, const QString &imageB)
    {
        using Source = DualDeckPlayer::DeckSource;
        using DskStatus = DualDeckPlayer::DskStatus;
        CHECK(player_.isAvailable(), "normal native DualDeckPlayer initializes");
        CHECK(wait([&] {
            return player_.programOutputDeviceStatusKey() == QStringLiteral("settings.output.applied");
        }, "asynchronous PROGRAM output initialization completes"), "PROGRAM output is usable");

        Source audio{Source::Type::File, wave};
        audio.inPointMs = 100;
        audio.outPointMs = 5000;
        // VidDeck 1.23.2: Program output health and the ON AIR timeline epoch.
        const auto health = player_.programOutputHealth();
        CHECK(health.compositorRunning && health.renderAgeMs >= 0 && health.renderAgeMs < 1000
                  && health.onAirDeck == -1,
              "OFF AIR Program renders continuously and reports no ON AIR deck");
        quint64 epoch = player_.timelineEpoch();
        const quint64 takeSerial = health.takeSerial;
        const auto advanced = [&](const char *message) {
            const quint64 now = player_.timelineEpoch();
            const bool changed = now > epoch;
            epoch = now;
            return require(changed && player_.timelineChangeAgeMs() >= 0
                               && player_.timelineChangeAgeMs() < 1000, message);
        };
        CHECK(player_.cue(audio) && cueReady(), "WAV material prepares with In/Out");
        CHECK(player_.timelineEpoch() == epoch, "CUE does not touch the ON AIR timeline epoch");
        CHECK(player_.takeCue() && player_.currentSourceHasAudio(), "TAKE selects the prepared audio source");
        CHECK(advanced("TAKE advances the timeline epoch")
                  && player_.programOutputHealth().takeSerial != takeSerial,
              "TAKE is a timeline discontinuity and a new ON AIR clip");
        CHECK(player_.play(), "PROGRAM play starts");
        CHECK(advanced("play advances the timeline epoch"), "resume is a discontinuity");
        CHECK(wait([&] { return player_.isPlaying(); }, "PROGRAM reports playing"), "play state settles");
        CHECK(player_.play() && player_.timelineEpoch() == epoch,
              "play while already playing does not change the epoch");
        CHECK(wait([&] {
            return player_.presentedPositionMs() >= 0
                && std::abs(player_.presentedPositionMs() - player_.positionMs()) <= 250;
        }, "an audio-only clip reports its player position as presented"), "audio-only presented position");
        CHECK(!player_.programOutputHealth().onAirHasVideo, "an audio-only clip has no video to check");
        CHECK(player_.pause(), "PROGRAM pause succeeds");
        CHECK(advanced("pause advances the timeline epoch"), "pause is a discontinuity");
        CHECK(player_.seek(1000), "PROGRAM seek succeeds");
        CHECK(advanced("seek advances the timeline epoch"), "seek is a discontinuity");
        CHECK(wait([&] { return std::abs(player_.positionMs() - 1000) <= 250; },
                   "PROGRAM seek reaches requested position"), "seek state settles");
        std::cout << "Rate diagnostic: position=" << player_.positionMs()
                  << " playing=" << player_.isPlaying() << '\n';
        CHECK(player_.setRate(1.25), "paused PROGRAM accepts rate 1.25");
        CHECK(advanced("rate change advances the timeline epoch"), "rate change is a discontinuity");
        QElapsedTimer rateSettling;
        rateSettling.start();
        CHECK(wait([&] {
            return rateSettling.elapsed() >= 150 && !player_.isPlaying()
                && std::abs(player_.positionMs() - 1000) <= 250;
        }, "paused rate change settles before the next transport operation"), "first rate change settles");
        CHECK(player_.setRate(1.0), "paused PROGRAM restores rate 1.0");
        rateSettling.restart();
        CHECK(wait([&] {
            return rateSettling.elapsed() >= 150 && !player_.isPlaying()
                && std::abs(player_.positionMs() - 1000) <= 250;
        }, "restored rate settles while PROGRAM remains paused"), "second rate change settles");
        CHECK(player_.play(), "PROGRAM resumes after seek and rate changes");
        CHECK(wait([&] { return player_.isPlaying(); }, "resumed PROGRAM reports playing"),
              "resume state settles before CUE isolation checks");

        Source invalid = audio;
        invalid.inPointMs = -1;
        CHECK(!player_.cue(invalid), "invalid CUE is rejected");
        CHECK(player_.currentSourceHasAudio() && player_.isPlaying(),
              "invalid CUE preserves the current PROGRAM source");
        CHECK(player_.cue(audio) && cueReady() && player_.clearCue()
                  && player_.cue(audio) && cueReady(),
              "serial CUE, clear and re-CUE cycles prepare the next source");
        CHECK(player_.clearCue() && player_.currentSourceHasAudio(),
              "clearing pending CUE preserves PROGRAM");

        CHECK(player_.cueDsk(imageA, 0, -1), "first still-image DSK starts CUE");
        CHECK(wait([&] { return player_.dskCueStatus() == DskStatus::Ready; }, "first DSK reaches Ready"),
              "first DSK preparation completes");
        CHECK(player_.takeDskCue(false, false, 0.8F), "first DSK becomes visible");
        CHECK(player_.dskStatus() == DskStatus::On && player_.setDskVideoOpacity(0.4F),
              "DSK opacity changes independently of audio");
        CHECK(player_.cueDsk(imageB, 0, -1), "second DSK prepares while the first remains on air");
        CHECK(wait([&] { return player_.dskCueStatus() == DskStatus::Ready; }, "second DSK reaches Ready"),
              "second DSK preparation completes");
        CHECK(player_.takeDskCue(false, true, 1.0F) && player_.dskCrossfadeActive(),
              "DSK crossfade uses both prepared decks");
        CHECK(player_.setDskCrossfadeProgress(0.5F) && player_.setDskCrossfadeProgress(1.0F)
                  && !player_.dskCrossfadeActive(), "DSK crossfade completes and retires its outgoing deck");

        VideoFrameCapture capturedFrame;
        CHECK(wait([&] {
            capturedFrame = player_.captureStillFrame();
            const auto image = capturedFrame ? capturedFrame() : QImage{};
            return image.size() == QSize(1920, 1080) &&
                   image.pixelColor(960, 540) == QColor("#c08040");
        }, "PROGRAM capture contains the composited DSK pixels at 1920x1080"),
        "PROGRAM captures its rendered output");
        const auto frozen = capturedFrame();
        player_.setFtbCoverage(1.0F);
        CHECK(wait([&] {
            const auto capture = player_.captureStillFrame();
            return capture && capture().pixelColor(960, 540) == QColor(Qt::black);
        }, "PROGRAM capture includes FTB"), "FTB is represented in the capture");
        CHECK(capturedFrame() == frozen, "the captured frame survives subsequent output changes");
        capturedFrame = {};
        player_.setFtbCoverage(0.0F);
        CHECK(player_.pauseDskAtEnd() && player_.restartDskFromIn(false), "still DSK end/restart controls remain valid");
        CHECK(player_.clearDsk() && player_.dskStatus() == DskStatus::Empty, "DSK clear releases both decks");
        CHECK(player_.cueDsk(imageA) && player_.cueDsk(imageB) && player_.clearDskCue(),
              "rapid DSK replacement and cancellation are accepted during retirement");
        CHECK(player_.dskCueStatus() == DskStatus::Empty, "cancelled DSK CUE remains empty");
        CHECK(player_.cueDsk(imageA) && wait([&] { return player_.dskCueStatus() == DskStatus::Ready; },
              "DSK prepares again after retirement"), "DSK reuse waits for the old pipeline to stop");
        CHECK(player_.takeDskCue(false, false, 1.0F) && player_.clearDsk(),
              "DSK TAKE and CLEAR remain usable after rapid replacement");

        Source still{Source::Type::File, imageA};
        CHECK(player_.cue(still) && cueReady(), "still image prepares while PROGRAM exists");
        CHECK(player_.takeCue() && !player_.currentSourceHasAudio(), "File to still image TAKE replaces the material route");
        CHECK(player_.programOutputHealth().onAirHasVideo
                  && wait([&] { return player_.presentedPositionMs() >= 0; },
                          "the still frame drawn on Program has a presented position"),
              "video presented position comes from the drawn frame");
        CHECK(player_.cue(audio) && cueReady() && player_.takeCue(), "still image to File TAKE restores the file material route");
        CHECK(player_.currentSourceHasAudio(), "audio file owns PROGRAM again");
        epoch = player_.timelineEpoch();
        CHECK(player_.clearMedia() == DualDeckPlayer::ClearMediaResult::Cleared,
              "PROGRAM clear completes after mixed source transitions");
        CHECK(advanced("OFF AIR advances the timeline epoch") && player_.presentedPositionMs() == -1,
              "OFF AIR is a discontinuity with no presented position");
        CHECK(!player_.currentSourceHasAudio(), "PROGRAM clear releases its audio source");
        return true;
    }

private:
    DualDeckPlayer &player_;
    QElapsedTimer budget_;
};
} // namespace

int main(int argc, char **argv)
{
    QTemporaryDir directory;
    if (!require(directory.isValid(), "temporary fixture/settings directory exists")) return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope,
                       directory.filePath(QStringLiteral("system-settings")));
    QApplication application(argc, argv);
    QLoggingCategory::setFilterRules(QStringLiteral("*.debug=false"));
    gst_init(nullptr, nullptr);
    if (!require(substituteProgramSink(), "test process routes wasapi2sink factory to fakesink")) return 1;

    const QString wave = directory.filePath(QStringLiteral("tone.wav"));
    const QString imageA = directory.filePath(QStringLiteral("dsk-a.png"));
    const QString imageB = directory.filePath(QStringLiteral("dsk-b.png"));
    QImage still(320, 180, QImage::Format_ARGB32);
    still.fill(QColor("#4080c0"));
    bool fixtures = still.save(imageA);
    still.fill(QColor("#c08040"));
    fixtures = still.save(imageB) && fixtures && writeWave(wave);
    if (!require(fixtures, "WAV and PNG fixtures are created locally")) return 1;

    QWidget programWindow, monitorWindow;
    programWindow.resize(640, 360);
    monitorWindow.resize(320, 180);
    bool ok = false;
    {
        // Native surfaces are created by the normal constructor. They remain
        // hidden; this test checks backend contracts, not visible acceptance.
        DualDeckPlayer player(&programWindow, &monitorWindow, false);
        Contract contract(player);
        const auto arguments = application.arguments();
        ok = arguments.size() >= 3 && arguments.at(1) == QStringLiteral("--file-audio")
            ? contract.fileAudio(arguments.mid(2))
            : contract.run(wave, imageA, imageB);
        player.requestShutdown();
        ok = require(awaitShutdown([&] { return player.shutdownComplete(); }),
                     "PROGRAM terminal worker finishes before surfaces are destroyed") && ok;
        player.shutdown();
        ok = require(!player.isAvailable(), "public shutdown disables further playback") && ok;
        // The normal facade destructor retains an unconfirmed backend. Surface,
        // manager and QApplication lifetimes cover all confirmed destruction.
    }
    return ok ? 0 : 1;
}

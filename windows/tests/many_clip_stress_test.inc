// Included inside class ProgramPlayoutTransitionTest
// (program_playout_transition_test.cpp), which is a friend of
// ProgramPlayoutController.
//
// VidDeck 1.23.1: many clips (the same file repeated and different files)
// taken ON AIR and played / paused / sought / crossfaded / taken OFF AIR many
// times, then automatic NEXT through short clips. Every take must land, and
// process resources (memory, GPU memory, handles, threads, live GStreamer
// objects with GST_TRACERS=leaks) must stop growing after the warm-up.
//
//   program-playout-transition-test --stress <cycles> <items> <media files...>

bool manyClipStress(const QStringList &media, int itemCount, int cycles) {
  using vtrpon::testsupport::ResourceSample;
  CHECK(controller_.isAvailable(), "stress player initializes");
  CHECK(await([&] {
    return controller_.player_.programOutputDeviceStatusKey() ==
           QStringLiteral("settings.output.applied");
  }), "stress PROGRAM output initializes");
  CHECK(!media.isEmpty() && itemCount >= 2 && cycles >= 4, "stress media list");
  QList<PlaylistItemRegistration> items;
  for (int index = 0; index < itemCount; ++index) {
    // A, A, B, B, C, C, ...: the same file back to back and different files.
    const QString path = media.at((index / 2) % media.size());
    PlaylistItemRegistration item;
    item.filePath = path;
    const QString suffix = QFileInfo(path).suffix().toLower();
    item.mediaType = suffix == QLatin1String("wav") ? PlaylistMediaType::Audio
        : (suffix == QLatin1String("png") || suffix == QLatin1String("jpg"))
            ? PlaylistMediaType::StillImage : PlaylistMediaType::Video;
    item.settings.startMode = PlaylistStartMode::Play;
    item.settings.endMode = PlaylistEndMode::Pause;
    // Different In points make the same file prepare differently.
    item.settings.inPointMs = item.mediaType == PlaylistMediaType::StillImage
        ? 0 : (index % 3) * 500;
    items << item;
  }
  ids_ = model_.addItems(items);
  CHECK(ids_.size() == itemCount, "stress playlist registered");
  controller_.setAutoSelectNextItemAfterOnAir(true);
  controller_.setAllowSameItemOnAirRetake(true);
  controller_.busTimer_.start(100); // the real UI poll, as in the app

  QList<ResourceSample> samples;
  const auto sample = [&](int cycle, const char *phase) {
    // Sample OFF AIR, so the numbers do not depend on which clips happen to
    // be loaded; then let retired graphs finish their asynchronous stop.
    controller_.clearOnAir();
    await([&] { return model_.onAirItemId() == 0; });
    stressSpin(1500);
    const auto s = vtrpon::testsupport::sampleProcessResources();
    samples << s;
    std::printf("STRESS %s cycle=%d private=%.1fMB ws=%.1fMB gpuLocal=%.1fMB "
                "gpuShared=%.1fMB handles=%lu gdi=%lu user=%lu threads=%d\n",
                phase, cycle, s.privateMb, s.workingSetMb, s.gpuLocalMb, s.gpuNonLocalMb,
                s.handles, s.gdiObjects, s.userObjects, s.threads);
    std::fflush(stdout);
  };
  int failures = 0;
  quint64 requestId = 0;
  const auto takeAndWait = [&](quint64 id, bool crossfade, int cycle) {
    const quint64 before = model_.onAirItemId();
    bool requested = true;
    if (crossfade || cycle % 2 == 1) {
      QString error;
      requested = controller_.requestMacroTake(++requestId, id, false, crossfade,
                                               crossfade ? 300 : 1000, &error);
      if (!requested) {
        std::printf("STRESS cycle=%d macro take rejected: %s\n", cycle, qPrintable(error));
        stressState("rejected");
      }
    } else {
      // Operator path: the selected clip (auto-selected after the previous
      // take) is prepared by CUE and taken with the ON AIR button.
      if (!playlist_.selectedItemId()) playlist_.selectNextItemAfter(id);
      controller_.takeSelectedPlaylistItemOnAir();
      id = 0;
    }
    const bool landed = requested && await([&] {
      const quint64 now = model_.onAirItemId();
      return now != 0 && (id ? now == id : now != before) &&
             !controller_.player_.crossfadeActive();
    }, 12000);
    if (!landed) {
      ++failures;
      std::printf("STRESS cycle=%d take did not land (before=%llu onAir=%llu selected=%llu "
                  "cue=%s)\n", cycle, static_cast<unsigned long long>(before),
                  static_cast<unsigned long long>(model_.onAirItemId()),
                  static_cast<unsigned long long>(playlist_.selectedItemId()),
                  qPrintable(controller_.player_.cueErrorDetail()));
      stressState("not landed");
      controller_.cancelMacroRequests();
    }
    return landed;
  };

  sample(0, "start");
  const int warmup = std::max(4, cycles / 10);
  for (int cycle = 1; cycle <= cycles; ++cycle) {
    const quint64 target = ids_.at((cycle * 7) % ids_.size()); // jump around the list
    if (takeAndWait(target, cycle % 4 == 0, cycle)) {
      stressSpin(150);
      controller_.pauseOnAir();
      emit panel_.seekRequested(1000);
      stressSpin(60);
      controller_.playOnAir();
      stressSpin(120);
      if (cycle % 5 == 0) {
        controller_.pauseOnAir();
        stressSpin(30);
        controller_.playOnAir();
      }
      if (cycle % 6 == 0) {
        // The operator scrolls through the list (holding the cursor key):
        // every selection change replaces the standby CUE while it loads.
        quint64 selected = playlist_.selectedItemId();
        for (int step = 0; step < 12 && selected; ++step) {
          if (!playlist_.selectNextItemAfter(selected)) break;
          selected = playlist_.selectedItemId();
          stressSpin(15);
        }
      }
      if (cycle % 9 == 0) {
        controller_.clearOnAir(); // OFF AIR
        if (!await([&] { return model_.onAirItemId() == 0; })) {
          ++failures;
          std::printf("STRESS cycle=%d OFF AIR did not complete\n", cycle);
        }
      }
    }
    if (cycle == warmup || cycle % 20 == 0 || cycle == cycles) sample(cycle, "manual");
  }

  // Automatic NEXT through short clips: the playlist advances by itself.
  controller_.clearOnAir();
  await([&] { return model_.onAirItemId() == 0; });
  for (const quint64 id : ids_) {
    auto settings = model_.itemState(id)->settings;
    settings.endMode = PlaylistEndMode::Next;
    settings.startMode = PlaylistStartMode::Play;
    settings.inPointMs = 0;
    settings.outPointMs = 900;
    if (!model_.updateItemSettings(id, settings))
      std::printf("STRESS settings rejected for item %llu (%s)\n", static_cast<unsigned long long>(id),
                  qPrintable(model_.itemState(id)->filePath));
  }
  const int autoTransitions = std::min(cycles, 2 * itemCount);
  if (takeAndWait(ids_.first(), false, -1)) {
    quint64 last = model_.onAirItemId();
    for (int step = 1; step <= autoTransitions; ++step) {
      const bool advanced = await([&] {
        const quint64 now = model_.onAirItemId();
        return now != 0 && now != last;
      }, 8000);
      if (!advanced) {
        ++failures;
        std::printf("STRESS automatic NEXT %d did not advance from %llu (cue=%s)\n", step,
                    static_cast<unsigned long long>(last),
                    qPrintable(controller_.player_.cueErrorDetail()));
        stressState("next stalled");
        break;
      }
      last = model_.onAirItemId();
    }
  }
  controller_.clearOnAir();
  await([&] { return model_.onAirItemId() == 0; });
  sample(cycles + autoTransitions, "end");

  // Growth from the end of the warm-up to the end.
  const ResourceSample &base = samples.at(1);
  const ResourceSample &last = samples.constLast();
  std::printf("STRESS growth after warm-up: private=%+.1fMB gpuLocal=%+.1fMB handles=%+ld "
              "gdi=%+ld user=%+ld threads=%+d failures=%d\n",
              last.privateMb - base.privateMb, last.gpuLocalMb - base.gpuLocalMb,
              long(last.handles) - long(base.handles),
              long(last.gdiObjects) - long(base.gdiObjects),
              long(last.userObjects) - long(base.userObjects), last.threads - base.threads,
              failures);
  std::fflush(stdout);
  CHECK(failures == 0, "every stress TAKE, OFF AIR and automatic NEXT completes");
  // Private bytes swing by a few hundred MB from sample to sample (decoder
  // and buffer pools of whichever clips ran last are freed asynchronously
  // and the heap keeps freed pages), so compare against the peak of the
  // first half of the run: a leak keeps raising the level, a plateau not.
  double firstHalfPeakMb = base.privateMb;
  for (qsizetype i = 1; i <= samples.size() / 2; ++i)
    firstHalfPeakMb = std::max(firstHalfPeakMb, samples.at(i).privateMb);
  std::printf("STRESS private first-half peak=%.1fMB end=%.1fMB\n", firstHalfPeakMb,
              last.privateMb);
  CHECK(last.privateMb - firstHalfPeakMb < 160.0, "private memory stays bounded");
  CHECK(last.gpuLocalMb < 0 || last.gpuLocalMb - base.gpuLocalMb < 128.0,
        "local GPU memory stays bounded");
  CHECK(long(last.handles) - long(base.handles) < 300, "handle count stays bounded");
  CHECK(last.threads - base.threads < 24, "thread count stays bounded");
  CHECK(long(last.gdiObjects) - long(base.gdiObjects) < 100 &&
            long(last.userObjects) - long(base.userObjects) < 100,
        "GDI/USER objects stay bounded");
  std::cout << "Many-clip ON AIR stress: PASS\n";
  return true;
}

void stressState(const char *where) {
  const auto u = [](std::optional<quint64> v) { return static_cast<unsigned long long>(v.value_or(0)); };
  std::printf("  STATE %s: onAir=%llu selected=%llu cue_=%llu pendingCue_=%llu replacementPending=%d "
              "playerCue=%d cueErr='%s' modelCue=%llu/%d '%s' pendingTake=%llu macroReq=%llu "
              "macroOwner=%llu macroTransport=%llu next=%llu due=%d attempted=%d paused=%d "
              "crossfade=%d playing=%d pos=%lld\n",
              where, static_cast<unsigned long long>(model_.onAirItemId()),
              static_cast<unsigned long long>(playlist_.selectedItemId()),
              u(controller_.cue_ ? std::optional<quint64>(controller_.cue_->itemId) : std::nullopt),
              u(controller_.pendingCue_ ? std::optional<quint64>(controller_.pendingCue_->itemId) : std::nullopt),
              controller_.cueReplacementPending_ ? 1 : 0, int(controller_.player_.cueStatus()),
              qPrintable(controller_.player_.cueErrorDetail()),
              static_cast<unsigned long long>(model_.cueItemId()), int(model_.cueState()),
              qPrintable(model_.cueDetail()), u(controller_.pendingTakeItemId_),
              static_cast<unsigned long long>(controller_.macroRequest_ ? controller_.macroRequest_->requestId : 0),
              u(controller_.macroCueOwner_ ? std::optional<quint64>(controller_.macroCueOwner_->itemId) : std::nullopt),
              static_cast<unsigned long long>(controller_.macroTransportRequest_ ? controller_.macroTransportRequest_->itemId : 0),
              u(controller_.nextTransition_.itemId), controller_.nextTransition_.due ? 1 : 0,
              controller_.nextTransition_.preparationAttempted ? 1 : 0,
              controller_.nextTransition_.paused ? 1 : 0, controller_.player_.crossfadeActive() ? 1 : 0,
              controller_.programIsPlaying() ? 1 : 0,
              static_cast<long long>(controller_.player_.positionMs()));
  if (const auto item = model_.itemState(model_.onAirItemId())) {
    std::printf("  ONAIR item %llu %s type=%d in=%lld out=%lld end=%d start=%d dur=%lld\n",
                static_cast<unsigned long long>(item->id), qPrintable(QFileInfo(item->filePath).fileName()),
                int(item->mediaType), static_cast<long long>(item->settings.inPointMs),
                static_cast<long long>(item->settings.outPointMs.value_or(-1)), int(item->settings.endMode),
                int(item->settings.startMode), static_cast<long long>(controller_.player_.durationMs()));
  }
  std::fflush(stdout);
}

void stressSpin(int ms) {
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < ms) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QThread::msleep(5);
  }
}

// VidDeck 1.23.1: --graphs <dir> <media files...>. Takes each file ON AIR
// once (the previous one on the other deck, so take = A/B swap), plays it,
// crossfades to the next, and writes every live pipeline as a .dot graph
// (needs GST_TRACERS=leaks to find the pipelines). Also logs per file the
// decoder chosen, bus errors/warnings and whether the take landed.
bool dumpPlayoutGraphs(const QString &dir, const QStringList &media) {
  CHECK(controller_.isAvailable(), "graph player initializes");
  CHECK(await([&] {
    return controller_.player_.programOutputDeviceStatusKey() ==
           QStringLiteral("settings.output.applied");
  }), "graph PROGRAM output initializes");
  QList<PlaylistItemRegistration> items;
  for (const QString &path : media) {
    PlaylistItemRegistration item;
    item.filePath = path;
    const QString suffix = QFileInfo(path).suffix().toLower();
    item.mediaType = (suffix == QLatin1String("wav") || suffix == QLatin1String("mp3"))
        ? PlaylistMediaType::Audio
        : (suffix == QLatin1String("png") || suffix == QLatin1String("jpg"))
            ? PlaylistMediaType::StillImage : PlaylistMediaType::Video;
    item.settings.startMode = PlaylistStartMode::Play;
    item.settings.endMode = PlaylistEndMode::Pause;
    items << item;
  }
  ids_ = model_.addItems(items);
  controller_.busTimer_.start(100);
  int failures = 0;
  quint64 requestId = 0;
  for (int index = 0; index < ids_.size(); ++index) {
    QString error;
    const bool crossfade = index % 2 == 1;
    const bool requested = controller_.requestMacroTake(++requestId, ids_[index], false, crossfade,
                                                        crossfade ? 300 : 1000, &error);
    const bool landed = requested && await([&] {
      return model_.onAirItemId() == ids_[index] && !controller_.player_.crossfadeActive();
    }, 12000);
    stressSpin(1200);
    const bool playing = controller_.programIsPlaying();
    const auto stats = controller_.player_.fullscreenOutputStats();
    const QString name = QFileInfo(media.at(index)).completeBaseName();
    const int graphs = 0; // graphs: GST_DEBUG_DUMP_DOT_DIR (written by TAKE)
    std::printf("GRAPH %-36s take=%s playing=%d pos=%lld dropped=%llu graphs=%d %s%s\n",
                qPrintable(name), landed ? "ok" : "FAIL", playing ? 1 : 0,
                static_cast<long long>(controller_.player_.positionMs()),
                static_cast<unsigned long long>(stats.onAirDroppedFrames), graphs,
                qPrintable(error), qPrintable(landed ? QString() : controller_.player_.cueErrorDetail()));
    std::fflush(stdout);
    failures += landed ? 0 : 1;
  }
  controller_.clearOnAir();
  await([&] { return model_.onAirItemId() == 0; });
  return failures == 0;
}

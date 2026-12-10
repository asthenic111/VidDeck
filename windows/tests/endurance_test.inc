// Included inside class ProgramPlayoutTransitionTest
// (program_playout_transition_test.cpp), which is a friend of
// ProgramPlayoutController.
//
// VidDeck 1.23.2: long ON AIR endurance run with real material. NOT part of
// ctest. Reproduces the field pattern: real controller, DualDeckPlayer and
// Program GPU compositor; NEXT-STANDBY (the next clip is selected and CUEd
// right after each TAKE), CUT takes with the ON AIR button, some crossfades
// and some jumps. Program audio goes to a fakesink (wasapi2sink replaced).
//
//   program-playout-transition-test --endurance
//
// Environment:
//   VIDDECK_ENDURANCE_FILES   text file with one media path per line, or a
//                             .viddeck project (read only: playlists[].items[].filePath)
//   VIDDECK_ENDURANCE_UNTIL   stop at local time HH:MM (next occurrence)
//   VIDDECK_ENDURANCE_MINUTES run time when UNTIL is not set (default 10)
//   VIDDECK_ENDURANCE_MODE    field (default): the field pattern. Every file
//                             once, played to its end, automatic NEXT (CUT),
//                             NEXT STANDBY cues the following clip right
//                             after each TAKE, the last entry GOTOs the first
//                             (loops forever).
//                             mix: as field, but each full-length entry is
//                             followed by 2-3 short In/Out segments (5-15 s)
//                             of the same file: many more end-of-clip takes.
//                             Random operator takes instead of clip ends:
//                             mixed (2-5 s, every ~10th 30-60 s), fast
//                             (2-5 s), normal (20-60 s).
//   VIDDECK_ENDURANCE_MANUAL  field/mix: 1 (default) = every 3-10 min the
//                             operator presses Enter (TakeSelectedOnAir from
//                             "Shortcut") on the NEXT STANDBY clip: 1-3 s
//                             after an automatic take, in the last 1-2 s of a
//                             clip, or mid-clip (logged MANUAL_TAKE); 0 = off
//   VIDDECK_ENDURANCE_ON_STALL continue (default) or exit
//   VIDDECK_ENDURANCE_LOG     log file (default %TEMP%\viddeck-endurance-<time>.log)
// Exit code: 0 clean, 1 take failures / setup error, 2 Program stall seen.

static QFile *&enduranceLogFile() {
  static QFile *file = nullptr;
  return file;
}

static void enduranceLine(const QString &line) {
  const QByteArray text = (QDateTime::currentDateTime().toString(
                               QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz ")) + line + u'\n')
                              .toUtf8();
  static QMutex mutex;
  QMutexLocker lock(&mutex);
  std::fwrite(text.constData(), 1, size_t(text.size()), stdout);
  std::fflush(stdout);
  if (QFile *file = enduranceLogFile()) {
    file->write(text);
    file->flush();
  }
}

static void enduranceMessage(QtMsgType type, const QMessageLogContext &, const QString &message) {
  // Hours of per-element state changes and the untranslated test-UI
  // placeholders would bury the interesting lines.
  if ((type == QtDebugMsg && message.startsWith(QLatin1String("GST_STATE"))) ||
      message.startsWith(QLatin1String("QString::arg:")))
    return;
  static const char *names[] = {"debug", "warning", "critical", "fatal", "info"};
  enduranceLine(QStringLiteral("[%1] %2").arg(QLatin1String(names[int(type) % 5]), message));
}

static QStringList enduranceMediaList(const QString &listPath) {
  QStringList result;
  QFile file(listPath);
  if (!file.open(QIODevice::ReadOnly)) return result;
  const QByteArray data = file.readAll();
  if (listPath.endsWith(QStringLiteral(".viddeck"), Qt::CaseInsensitive)) {
    const QJsonObject root = QJsonDocument::fromJson(data).object();
    for (const QJsonValue &playlist : root.value(QStringLiteral("playlists")).toArray()) {
      for (const QJsonValue &item : playlist.toObject().value(QStringLiteral("items")).toArray()) {
        const QString path = item.toObject().value(QStringLiteral("filePath")).toString();
        if (!path.isEmpty() && !result.contains(path)) result << path;
      }
    }
    return result;
  }
  for (QString line : QString::fromUtf8(data).split(u'\n')) {
    line = line.trimmed();
    if (line.startsWith(u'"') && line.endsWith(u'"') && line.size() >= 2)
      line = line.mid(1, line.size() - 2);
    if (!line.isEmpty() && !line.startsWith(u'#')) result << line;
  }
  return result;
}

bool endurance() {
  using vtrpon::testsupport::ResourceSample;
  const QString mode = qEnvironmentVariable("VIDDECK_ENDURANCE_MODE", QStringLiteral("field"));
  const bool autoMode = mode == QLatin1String("field") || mode == QLatin1String("mix");
  const bool exitOnStall =
      qEnvironmentVariable("VIDDECK_ENDURANCE_ON_STALL").compare(QStringLiteral("exit"),
                                                                 Qt::CaseInsensitive) == 0;
  // Run time.
  const QDateTime started = QDateTime::currentDateTime();
  QDateTime until = started.addSecs(
      60LL * qMax(1, qEnvironmentVariableIntValue("VIDDECK_ENDURANCE_MINUTES") > 0
                         ? qEnvironmentVariableIntValue("VIDDECK_ENDURANCE_MINUTES") : 10));
  if (const QString at = qEnvironmentVariable("VIDDECK_ENDURANCE_UNTIL"); !at.isEmpty()) {
    const QTime time = QTime::fromString(at, QStringLiteral("H:mm"));
    if (!time.isValid()) {
      enduranceLine(QStringLiteral("ENDURANCE invalid VIDDECK_ENDURANCE_UNTIL (HH:MM)"));
      return false;
    }
    until = QDateTime(started.date(), time);
    if (until <= started) until = until.addDays(1);
  }

  QStringList media;
  for (const QString &path : enduranceMediaList(qEnvironmentVariable("VIDDECK_ENDURANCE_FILES"))) {
    if (QFileInfo::exists(path)) media << path;
    else enduranceLine(QStringLiteral("ENDURANCE skipped missing file #%1").arg(media.size() + 1));
  }
  if (media.size() < 2) {
    enduranceLine(QStringLiteral("ENDURANCE needs at least 2 existing media files "
                                 "(VIDDECK_ENDURANCE_FILES)"));
    return false;
  }
  // VIDDECK_ENDURANCE_PRIORITY=1: the app's "prioritize playout" policy
  // (high CPU/GPU priority, no power throttling, 1 ms timer).
  if (qEnvironmentVariableIntValue("VIDDECK_ENDURANCE_PRIORITY") == 1)
    enduranceLine(QStringLiteral("ENDURANCE priority: %1").arg(vtrpon::applyPlayoutResourcePolicy(true)));
  enduranceLine(QStringLiteral("ENDURANCE start mode=%1 files=%2 until=%3 onStall=%4 "
                               "audio=fakesink (wasapi2sink substituted)")
                    .arg(mode).arg(media.size())
                    .arg(until.toString(QStringLiteral("yyyy-MM-dd HH:mm")))
                    .arg(exitOnStall ? QStringLiteral("exit") : QStringLiteral("continue")));
  for (int index = 0; index < media.size(); ++index) {
    const QFileInfo info(media.at(index));
    enduranceLine(QStringLiteral("ENDURANCE file %1: %2 (%3 MB)")
                      .arg(index + 1).arg(info.fileName())
                      .arg(double(info.size()) / 1048576.0, 0, 'f', 1));
  }

  if (!controller_.isAvailable()) {
    enduranceLine(QStringLiteral("ENDURANCE player unavailable"));
    return false;
  }
  if (!await([&] {
        return controller_.player_.programOutputDeviceStatusKey() ==
               QStringLiteral("settings.output.applied");
      }, 15000)) {
    enduranceLine(QStringLiteral("ENDURANCE PROGRAM output did not initialize"));
    return false;
  }

  // Two playlist rows per file (In 0 and In 5 s) in file order, like an
  // operator list; the playlist is walked in order with NEXT-STANDBY.
  QList<PlaylistItemRegistration> items;
  auto *random = QRandomGenerator::global();
  for (const QString &path : media) {
    if (!autoMode) break;
    // field / mix: played to the end, automatic NEXT with a CUT.
    PlaylistItemRegistration full;
    full.filePath = path;
    full.mediaType = PlaylistMediaType::Video;
    full.settings.startMode = PlaylistStartMode::Play;
    full.settings.endMode = PlaylistEndMode::Next;
    items << full;
    const int segments = mode == QLatin1String("mix") ? random->bounded(2, 4) : 0;
    for (int segment = 0; segment < segments; ++segment) {
      PlaylistItemRegistration part = full;
      part.settings.inPointMs = qint64(random->bounded(0, 21)) * 1000;
      part.settings.outPointMs = part.settings.inPointMs + random->bounded(5000, 15001);
      items << part;
    }
  }
  for (const QString &path : media) {
    if (autoMode) break;
    for (const qint64 in : {qint64(0), qint64(5000)}) {
      PlaylistItemRegistration item;
      item.filePath = path;
      item.mediaType = PlaylistMediaType::Video;
      item.settings.startMode = PlaylistStartMode::Play;
      item.settings.endMode = PlaylistEndMode::Pause; // hold the end frame
      item.settings.inPointMs = in;
      items << item;
    }
  }
  ids_ = model_.addItems(items);
  if (ids_.size() != items.size()) {
    enduranceLine(QStringLiteral("ENDURANCE playlist registration failed"));
    return false;
  }
  if (autoMode) {
    // Loop forever: the last entry goes back to the first.
    auto settings = model_.itemState(ids_.last())->settings;
    settings.endMode = PlaylistEndMode::Goto;
    settings.gotoTargetItemId = ids_.first();
    if (!model_.updateItemSettings(ids_.last(), settings)) {
      enduranceLine(QStringLiteral("ENDURANCE loop (GOTO first) rejected"));
      return false;
    }
    for (int index = 0; index < ids_.size(); ++index) {
      const auto item = model_.itemState(ids_.at(index));
      enduranceLine(QStringLiteral("ENDURANCE entry %1: file %2 in=%3 out=%4 end=%5")
                        .arg(index + 1).arg(media.indexOf(item->filePath) + 1)
                        .arg(item->settings.inPointMs)
                        .arg(item->settings.outPointMs.value_or(-1))
                        .arg(int(item->settings.endMode)));
    }
  }
  controller_.setAutoSelectNextItemAfterOnAir(true);
  controller_.setAllowSameItemOnAirRetake(true);
  controller_.busTimer_.start(100); // the real UI poll (runs the stall check)

  const auto holdMs = [&]() -> int {
    if (mode == QLatin1String("fast")) return random->bounded(2000, 5001);
    if (mode == QLatin1String("normal")) return random->bounded(20000, 60001);
    return random->bounded(10) == 0 ? random->bounded(30000, 60001)
                                    : random->bounded(2000, 5001);
  };

  quint64 transitions = 0, cuts = 0, crossfades = 0, jumps = 0, failures = 0, stalls = 0;
  quint64 autos = 0, manuals = 0, manualRequests = 0;
  quint64 requestId = 0;
  bool stallLatched = false;
  QElapsedTimer minute;
  minute.start();
  auto stats = controller_.player_.fullscreenOutputStats();
  auto health = controller_.player_.programOutputHealth();
  quint64 lastPresented = stats.presentedFrames, lastRender = health.renderCount;
  quint64 lastDropped = stats.onAirDroppedFrames, lastLate = stats.latePresents;
  quint64 lastTransitions = 0;
  ResourceSample first{};
  bool haveFirst = false;

  const auto report = [&](const char *phase) {
    const double seconds = qMax<qint64>(1, minute.restart()) / 1000.0;
    stats = controller_.player_.fullscreenOutputStats();
    health = controller_.player_.programOutputHealth();
    const auto s = vtrpon::testsupport::sampleProcessResources();
    if (!haveFirst) { first = s; haveFirst = true; }
    enduranceLine(
        QStringLiteral("ENDURANCE %1 elapsedMin=%2 transitions=%3 (+%4) cut=%5 xfade=%6 jump=%7 "
                       "failures=%8 stalls=%9 renderFps=%10 presentFps=%11 dropped+=%12 late+=%13 "
                       "renderAgeMs=%14 private=%15MB ws=%16MB gpuLocal=%17MB gpuShared=%18MB "
                       "handles=%19 gdi=%20 user=%21 threads=%22 auto=%23 manual=%24/%25 gpuBudget=%26MB")
            .arg(QLatin1String(phase))
            .arg(started.secsTo(QDateTime::currentDateTime()) / 60)
            .arg(transitions).arg(transitions - lastTransitions)
            .arg(cuts).arg(crossfades).arg(jumps).arg(failures).arg(stalls)
            .arg((health.renderCount - lastRender) / seconds, 0, 'f', 1)
            .arg((stats.presentedFrames - lastPresented) / seconds, 0, 'f', 1)
            // The ON AIR counters restart with each clip.
            .arg(stats.onAirDroppedFrames >= lastDropped ? stats.onAirDroppedFrames - lastDropped
                                                         : stats.onAirDroppedFrames)
            .arg(stats.latePresents >= lastLate ? stats.latePresents - lastLate
                                                : stats.latePresents)
            .arg(health.renderAgeMs)
            .arg(s.privateMb, 0, 'f', 1).arg(s.workingSetMb, 0, 'f', 1)
            .arg(s.gpuLocalMb, 0, 'f', 1).arg(s.gpuNonLocalMb, 0, 'f', 1)
            .arg(s.handles).arg(s.gdiObjects).arg(s.userObjects).arg(s.threads)
            .arg(autos).arg(manuals).arg(manualRequests)
            .arg(s.gpuLocalBudgetMb, 0, 'f', 1));
    lastPresented = stats.presentedFrames;
    lastRender = health.renderCount;
    lastDropped = stats.onAirDroppedFrames;
    lastLate = stats.latePresents;
    lastTransitions = transitions;
  };

  // Spins the event loop; returns false when the run must end.
  const auto spin = [&](int ms) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
      QThread::msleep(5);
      if (minute.elapsed() >= 60000) report("minute");
      const bool stalled = controller_.programOutputStalled();
      if (stalled && !stallLatched) {
        ++stalls;
        enduranceLine(QStringLiteral("ENDURANCE PROGRAM_STALL observed (#%1) after %2 transitions; "
                                     "diagnostics: %3")
                          .arg(stalls).arg(transitions)
                          .arg(controller_.player_.programOutputDiagnostics()));
        if (exitOnStall) {
          spin_stop_pending_ = true;
        }
      }
      stallLatched = stalled;
      if (spin_stop_pending_) {
        stressSpin(3000);
        return false;
      }
    }
    return QDateTime::currentDateTime() < until;
  };

  {
    // Inaudible: the PROGRAM audio output sink must be the test fakesink.
    GObject *sink = static_cast<GObject *>(g_weak_ref_get(&programTestSink));
    enduranceLine(QStringLiteral("ENDURANCE program audio sink: %1")
                      .arg(sink ? QString::fromUtf8(G_OBJECT_TYPE_NAME(sink))
                                : QStringLiteral("NOT the test fakesink")));
    if (sink) g_object_unref(sink);
    else return false; // never risk audible output
  }
  report("start");
  if (autoMode) {
    using A = ControllerOperations::Action;
    operations_.bindMember(A::TakeSelectedOnAir, &controller_,
                           &ProgramPlayoutController::takeSelectedPlaylistItemOnAir);
    const bool manualEnabled =
        qEnvironmentVariable("VIDDECK_ENDURANCE_MANUAL") != QStringLiteral("0");
    // VIDDECK_ENDURANCE_MANUAL_MAX_S shortens the 3-10 min interval (smoke runs).
    const int manualMaxS = qEnvironmentVariableIntValue("VIDDECK_ENDURANCE_MANUAL_MAX_S") > 0
        ? qEnvironmentVariableIntValue("VIDDECK_ENDURANCE_MANUAL_MAX_S") : 600;
    const auto nextManualDelayMs = [&] {
      return qint64(random->bounded(qMax(1, manualMaxS * 3 / 10), manualMaxS + 1)) * 1000;
    };
    QElapsedTimer clock;
    clock.start();
    qint64 manualDueAt = manualEnabled ? nextManualDelayMs() : -1;
    int manualKind = random->bounded(3); // 0 after an auto take, 1 before end, 2 mid-clip
    qint64 afterAutoAt = -1;
    bool manualExpected = false;
    quint64 lastOnAir = 0;
    qint64 notPlayingSince = -1, offAirSince = -1;
    const auto remainingMs = [&]() -> qint64 {
      const auto item = model_.itemState(model_.onAirItemId());
      if (!item) return -1;
      const qint64 duration = controller_.player_.durationMs();
      qint64 end = item->settings.outPointMs.value_or(duration);
      if (duration > 0 && end > duration) end = duration;
      const qint64 position = controller_.player_.positionMs();
      return end > 0 && position >= 0 ? end - position : -1;
    };
    const auto fireManual = [&](const char *why) {
      const qint64 remaining = remainingMs();
      const quint64 selected = playlist_.selectedItemId();
      const quint64 onAir = model_.onAirItemId();
      const auto result = operations_.executeFrom("Shortcut", A::TakeSelectedOnAir);
      manualExpected = result.invoked();
      ++manualRequests;
      enduranceLine(QStringLiteral("MANUAL_TAKE kind=%1 onAir=%2 selected=%3 remainingMs=%4 "
                                   "cueStatus=%5 invoked=%6")
                        .arg(QLatin1String(why)).arg(onAir).arg(selected).arg(remaining)
                        .arg(int(controller_.player_.cueStatus()))
                        .arg(manualExpected ? 1 : 0));
      manualDueAt = clock.elapsed() + nextManualDelayMs();
      manualKind = random->bounded(3);
      afterAutoAt = -1;
    };
    const auto recover = [&](const QString &why) {
      ++failures;
      enduranceLine(QStringLiteral("ENDURANCE FAILURE %1 (cue='%2')")
                        .arg(why, controller_.player_.cueErrorDetail()));
      stressState("endurance failure");
      controller_.cancelMacroRequests();
      const int index = int(ids_.indexOf(model_.onAirItemId()));
      controller_.requestMacroTake(++requestId, ids_.at((index + 1) % ids_.size()), false,
                                   false, 1000, nullptr);
    };
    controller_.requestMacroTake(++requestId, ids_.first(), false, false, 1000, nullptr);
    bool running = true;
    while (running) {
      running = spin(50);
      const qint64 now = clock.elapsed();
      const quint64 onAir = model_.onAirItemId();
      if (onAir != lastOnAir) {
        if (onAir) {
          ++transitions;
          if (manualExpected) {
            ++manuals;
          } else if (lastOnAir) {
            ++autos;
            if (manualKind == 0 && manualDueAt >= 0 && now >= manualDueAt && afterAutoAt < 0)
              afterAutoAt = now + random->bounded(1000, 3001);
          }
        }
        manualExpected = false;
        lastOnAir = onAir;
      }
      if (manualDueAt >= 0 && now >= manualDueAt && onAir &&
          !controller_.player_.crossfadeActive()) {
        if (now >= manualDueAt + 15 * 60000) {
          fireManual("mid-clip"); // no window came up
        } else if (manualKind == 0) {
          if (afterAutoAt >= 0 && now >= afterAutoAt) fireManual("after-auto");
        } else if (manualKind == 1) {
          const qint64 remaining = remainingMs();
          if (remaining >= 1000 && remaining <= 2000) fireManual("before-end");
        } else {
          fireManual("mid-clip");
        }
      }
      // Watchdogs: the playlist must keep advancing by itself.
      if (!onAir) {
        if (offAirSince < 0) offAirSince = now;
        else if (now - offAirSince > 20000) {
          recover(QStringLiteral("nothing ON AIR for 20 s"));
          offAirSince = -1;
        }
      } else {
        offAirSince = -1;
      }
      if (onAir && !controller_.programIsPlaying() && !controller_.player_.crossfadeActive()) {
        if (notPlayingSince < 0) notPlayingSince = now;
        else if (now - notPlayingSince > 20000) {
          recover(QStringLiteral("ON AIR clip not playing for 20 s (automatic NEXT did not happen)"));
          notPlayingSince = -1;
        }
      } else {
        notPlayingSince = -1;
      }
    }
  } else {
  // First clip.
  controller_.requestMacroTake(++requestId, ids_.first(), false, false, 1000, nullptr);
  await([&] { return model_.onAirItemId() == ids_.first(); }, 15000);
  bool running = spin(holdMs());
  while (running) {
    const quint64 before = model_.onAirItemId();
    const int choice = random->bounded(100);
    quint64 target = 0;
    QString error;
    bool requested = true;
    const char *kind = "cut";
    if (choice < 15) {
      // Crossfade to the clip after the current one.
      const int index = qMax(0, int(ids_.indexOf(before)));
      target = ids_.at((index + 1) % ids_.size());
      kind = "crossfade";
      requested = controller_.requestMacroTake(++requestId, target, false, true,
                                               random->bounded(300, 1001), &error);
    } else if (choice < 22) {
      // Jump (macro CUT) to a random clip, replacing the standby CUE.
      target = ids_.at(random->bounded(int(ids_.size())));
      kind = "jump";
      requested = controller_.requestMacroTake(++requestId, target, false, false, 1000, &error);
    } else {
      // Operator CUT of the NEXT-STANDBY clip with the ON AIR button.
      if (!playlist_.selectedItemId() && before) playlist_.selectNextItemAfter(before);
      controller_.takeSelectedPlaylistItemOnAir();
    }
    const bool landed = requested && await([&] {
      const quint64 now = model_.onAirItemId();
      return now != 0 && (target ? now == target : now != before) &&
             !controller_.player_.crossfadeActive();
    }, 15000);
    if (landed) {
      ++transitions;
      if (qstrcmp(kind, "crossfade") == 0) ++crossfades;
      else if (qstrcmp(kind, "jump") == 0) ++jumps;
      else ++cuts;
    } else {
      ++failures;
      enduranceLine(QStringLiteral("ENDURANCE %1 did not land (%2) cue='%3'")
                        .arg(QLatin1String(kind), error, controller_.player_.cueErrorDetail()));
      stressState("endurance not landed");
      controller_.cancelMacroRequests();
      if (!model_.onAirItemId()) {
        controller_.requestMacroTake(++requestId, ids_.first(), false, false, 1000, nullptr);
      }
    }
    running = spin(holdMs());
  }
  }
  report("end");
  controller_.clearOnAir();
  await([&] { return model_.onAirItemId() == 0; }, 15000);
  stressSpin(1500);
  const auto last = vtrpon::testsupport::sampleProcessResources();
  enduranceLine(QStringLiteral("ENDURANCE finished transitions=%1 failures=%2 stalls=%3 "
                               "growth private=%4MB gpuLocal=%5MB handles=%6 gdi=%7 threads=%8")
                    .arg(transitions).arg(failures).arg(stalls)
                    .arg(last.privateMb - first.privateMb, 0, 'f', 1)
                    .arg(last.gpuLocalMb - first.gpuLocalMb, 0, 'f', 1)
                    .arg(long(last.handles) - long(first.handles))
                    .arg(long(last.gdiObjects) - long(first.gdiObjects))
                    .arg(last.threads - first.threads));
  enduranceResult_ = stalls ? 2 : failures ? 1 : 0;
  return true;
}

bool spin_stop_pending_ = false;
int enduranceResult_ = 1;

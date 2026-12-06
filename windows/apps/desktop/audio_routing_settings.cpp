#include "audio_routing_settings.h"

#include "controller_settings.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace vtrpon {
namespace {

constexpr auto kKey = "audio/routing";

QString matrixToText(const AudioMatrix &matrix) { return audioMatrixText(matrix); }

AudioMatrix matrixFromText(const QString &text) {
  AudioMatrix matrix{};
  for (const QString &entry : text.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
    const QStringList parts = entry.split(QLatin1Char(':'));
    if (parts.size() < 2) continue;
    const int in = parts.at(0).toInt() - 1;
    const int out = parts.at(1).toInt() - 1;
    const float gain = parts.size() > 2 ? parts.at(2).toFloat() : 1.0F;
    if (in < 0 || in >= kAudioBusChannels || out < 0 || out >= kAudioBusChannels) continue;
    matrix[size_t(in * kAudioBusChannels + out)] = gain;
  }
  return matrix;
}

} // namespace

AudioMatrix defaultStereoMatrix() {
  AudioMatrix matrix{};
  matrix[0 * kAudioBusChannels + 0] = 1.0F;
  matrix[1 * kAudioBusChannels + 1] = 1.0F;
  return matrix;
}

AudioRoutingConfig defaultAudioRoutingConfig() {
  AudioRoutingConfig config;
  config.mainMatrix = defaultStereoMatrix();
  return config;
}

AudioRoutingConfig savedAudioRoutingConfig() {
  AudioRoutingConfig config = defaultAudioRoutingConfig();
  const QByteArray raw = makeControllerSettings().value(QString::fromLatin1(kKey)).toByteArray();
  const QJsonObject root = QJsonDocument::fromJson(raw).object();
  if (root.isEmpty()) return config;
  config.multichannel = root.value(QStringLiteral("multichannel")).toBool(false);
  if (root.contains(QStringLiteral("mainMatrix")))
    config.mainMatrix = matrixFromText(root.value(QStringLiteral("mainMatrix")).toString());
  config.mainDelayMs = std::clamp(root.value(QStringLiteral("mainDelayMs")).toInt(), 0, kMaximumIoDelayMs);
  config.pflChannelOffset = std::clamp(root.value(QStringLiteral("pflChannelOffset")).toInt(), 0, 14) / 2 * 2;
  const QJsonArray trims = root.value(QStringLiteral("masterTrimTenthsDb")).toArray();
  for (int i = 0; i < trims.size() && i < kAudioBusChannels; ++i)
    config.masterTrimTenthsDb[size_t(i)] = std::clamp(trims.at(i).toInt(), -600, 120);
  for (const QJsonValue &value : root.value(QStringLiteral("outputs")).toArray()) {
    const QJsonObject object = value.toObject();
    AudioIoOutput output;
    output.deviceId = object.value(QStringLiteral("deviceId")).toString();
    output.deviceName = object.value(QStringLiteral("deviceName")).toString();
    output.channels = std::clamp(object.value(QStringLiteral("channels")).toInt(2), 1, kAudioBusChannels);
    output.delayMs = std::clamp(object.value(QStringLiteral("delayMs")).toInt(), 0, kMaximumIoDelayMs);
    output.enabled = object.value(QStringLiteral("enabled")).toBool(true);
    output.matrices[0] = matrixFromText(object.value(QStringLiteral("deckMatrix")).toString());
    output.matrices[1] = matrixFromText(object.value(QStringLiteral("mixMatrix")).toString());
    config.outputs.append(output);
    if (config.outputs.size() >= kMaximumExtraAudioOutputs) break;
  }
  return config;
}

void saveAudioRoutingConfig(const AudioRoutingConfig &config) {
  QJsonObject root;
  root.insert(QStringLiteral("multichannel"), config.multichannel);
  root.insert(QStringLiteral("mainMatrix"), matrixToText(config.mainMatrix));
  root.insert(QStringLiteral("mainDelayMs"), config.mainDelayMs);
  root.insert(QStringLiteral("pflChannelOffset"), config.pflChannelOffset);
  QJsonArray trims;
  for (int trim : config.masterTrimTenthsDb) trims.append(trim);
  root.insert(QStringLiteral("masterTrimTenthsDb"), trims);
  QJsonArray outputs;
  for (const AudioIoOutput &output : config.outputs) {
    QJsonObject object;
    object.insert(QStringLiteral("deviceId"), output.deviceId);
    object.insert(QStringLiteral("deviceName"), output.deviceName);
    object.insert(QStringLiteral("channels"), output.channels);
    object.insert(QStringLiteral("delayMs"), output.delayMs);
    object.insert(QStringLiteral("enabled"), output.enabled);
    object.insert(QStringLiteral("deckMatrix"), matrixToText(output.matrices[0]));
    object.insert(QStringLiteral("mixMatrix"), matrixToText(output.matrices[1]));
    outputs.append(object);
  }
  root.insert(QStringLiteral("outputs"), outputs);
  auto settings = makeControllerSettings();
  settings.setValue(QString::fromLatin1(kKey), QJsonDocument(root).toJson(QJsonDocument::Compact));
  settings.sync();
}

bool audioRoutingNeedsRestart(const AudioRoutingConfig &before, const AudioRoutingConfig &after) {
  const bool beforeExtra = before.multichannel && !before.outputs.isEmpty();
  const bool afterExtra = after.multichannel && !after.outputs.isEmpty();
  if (beforeExtra != afterExtra) return true;
  if (!afterExtra) return false;
  if (before.outputs.size() != after.outputs.size()) return true;
  for (int i = 0; i < after.outputs.size(); ++i) {
    const auto &a = before.outputs.at(i);
    const auto &b = after.outputs.at(i);
    if (a.deviceId != b.deviceId || a.channels != b.channels || a.enabled != b.enabled) return true;
  }
  return false;
}

AudioMatrix effectiveMainMatrix(const AudioRoutingConfig &config) {
  if (config.multichannel) return config.mainMatrix;
  // 2CH mode: odd channels -> L, even channels -> R. Only the channels
  // checked in EDIT play (automatic = 1/2), so by default this is 1->L, 2->R
  // and a checked pair such as 3/4 is heard on L/R too.
  AudioMatrix matrix{};
  for (int channel = 0; channel < kAudioBusChannels; ++channel)
    matrix[size_t(channel * kAudioBusChannels + (channel % 2))] = 1.0F;
  return matrix;
}

int effectiveItemChannelMask(int mask, bool multichannel) {
  if (mask >= 0) return mask & 0xFFFF;
  return multichannel ? 0xFFFF : 0x3;
}

std::array<float, kAudioBusChannels> itemChannelGains(const std::array<int, kAudioBusChannels> &trimTenthsDb,
                                                      int mask, bool multichannel) {
  std::array<float, kAudioBusChannels> gains = trimGains(trimTenthsDb);
  const int enabled = effectiveItemChannelMask(mask, multichannel);
  for (int i = 0; i < kAudioBusChannels; ++i)
    if (!(enabled & (1 << i))) gains[size_t(i)] = 0.0F;
  return gains;
}

std::array<float, kAudioBusChannels> itemChannelGains(const std::array<int, kAudioBusChannels> &trimTenthsDb,
                                                      int mask) {
  return itemChannelGains(trimTenthsDb, mask, savedAudioRoutingConfig().multichannel);
}

float trimTenthsDbToGain(int tenthsDb) {
  if (tenthsDb <= -600) return 0.0F;
  return float(std::pow(10.0, double(tenthsDb) / 200.0));
}

std::array<float, kAudioBusChannels> trimGains(const std::array<int, kAudioBusChannels> &tenthsDb) {
  std::array<float, kAudioBusChannels> gains{};
  for (int i = 0; i < kAudioBusChannels; ++i) gains[size_t(i)] = trimTenthsDbToGain(tenthsDb[size_t(i)]);
  return gains;
}

} // namespace vtrpon

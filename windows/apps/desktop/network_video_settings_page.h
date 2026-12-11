#pragma once
#include "network_video.h"
#include "language_text.h"
#include "addon_runtime_status_widget.h"
#include "settings_style.h"
#include "ndi_notice.h"
#include "ndi_outputs.h"
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QCheckBox>
#include <QComboBox>
#include <QToolButton>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>

class NetworkVideoSettingsPage final : public QWidget {
public:
    std::function<void()> changed;
    explicit NetworkVideoSettingsPage(QWidget *parent = nullptr) : QWidget(parent) {
        setObjectName(QStringLiteral("networkVideoSettingsPage"));
        vtrpon::setSettingsRole(this, "page");
        auto *layout = new QVBoxLayout(this);
        title_ = new QLabel(QStringLiteral("NDI\u00AE"), this);
        title_->setObjectName(QStringLiteral("settingsPageTitle"));
        vtrpon::setSettingsRole(title_, "pageTitle");
        layout->addWidget(title_);
        description_ = new QLabel(this); description_->setWordWrap(true);
        vtrpon::setSettingsRole(description_, "description");
        layout->addWidget(description_);
        layout->addWidget(vtrpon::createNdiNotice(this));
        auto *scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame);
        auto *content = new QWidget(scroll);
        auto *contentLayout = new QVBoxLayout(content);
        contentLayout->setContentsMargins(0, 0, 0, 0);
        scroll->setWidget(content);
        // setWidget enables background filling; keep the settings page visible underneath.
        content->setAutoFillBackground(false);
        scroll->viewport()->setAutoFillBackground(false);
        layout->addWidget(scroll, 1);
        layout = vtrpon::addSettingsGroup(contentLayout, "settings.group.ndi", false);
        runtime_ = new vtrpon::AddonRuntimeStatusWidget(
            vtrpon::networkVideoAddonPath(), this);
        layout->addWidget(runtime_);
        // VidDeck 1.39.4: one switch for all NDI output (it was ON AIR's
        // switch up to 1.38 and was missing in 1.39.0-1.39.3).
        enabled_ = new QCheckBox(this); enabled_->setObjectName(QStringLiteral("networkVideoOutputEnabled"));
        layout->addWidget(enabled_);
        enabledNote_ = new QLabel(this); enabledNote_->setWordWrap(true);
        vtrpon::setSettingsRole(enabledNote_, "description"); layout->addWidget(enabledNote_);
        // VidDeck 1.39.0: the NDI destinations (sender names) in one list,
        // and which output sends to which. The same choice is in
        // Multi-Output and Preview Output.
        layout = vtrpon::addSettingsGroup(contentLayout, "ndi_outputs.list_group", false);
        listNote_ = new QLabel(this); listNote_->setWordWrap(true);
        vtrpon::setSettingsRole(listNote_, "description"); layout->addWidget(listNote_);
        list_ = new QListWidget(this); list_->setObjectName(QStringLiteral("ndiOutputList"));
        list_->setMinimumHeight(vtrpon::scalePx(120));
        // VidDeck 1.39.1: the frame and the selection always show (settings.qss).
        layout->addWidget(list_);
        auto *listButtons = new QHBoxLayout;
        add_ = new QPushButton(this); add_->setObjectName(QStringLiteral("ndiOutputAdd"));
        rename_ = new QPushButton(this); rename_->setObjectName(QStringLiteral("ndiOutputRename"));
        remove_ = new QPushButton(this); remove_->setObjectName(QStringLiteral("ndiOutputRemove"));
        listButtons->addWidget(add_); listButtons->addWidget(rename_); listButtons->addWidget(remove_);
        listButtons->addStretch(1); layout->addLayout(listButtons);
        // VidDeck 1.39.4: a destination an output uses cannot be removed;
        // the output is set to None first.
        inUse_ = new QLabel(this); inUse_->setWordWrap(true);
        vtrpon::setSettingsRole(inUse_, "description"); layout->addWidget(inUse_); inUse_->hide();
        layout = vtrpon::addSettingsGroup(contentLayout, "ndi_outputs.assign_group", false);
        assignNote_ = new QLabel(this); assignNote_->setWordWrap(true);
        vtrpon::setSettingsRole(assignNote_, "description"); layout->addWidget(assignNote_);
        auto *grid = new QGridLayout;
        grid->setHorizontalSpacing(vtrpon::scalePx(16));
        for (int i = 0; i < vtrpon::kNdiSourceCount; ++i) {
            sourceLabels_[size_t(i)] = new QLabel(this);
            vtrpon::setSettingsRole(sourceLabels_[size_t(i)], "fieldLabel");
            combos_[size_t(i)] = new vtrpon::NdiDestinationCombo(vtrpon::NdiSource(i), this);
            sourceStates_[size_t(i)] = new QLabel(this);
            vtrpon::setSettingsRole(sourceStates_[size_t(i)], "status");
            grid->addWidget(sourceLabels_[size_t(i)], i, 0);
            grid->addWidget(combos_[size_t(i)], i, 1);
            grid->addWidget(sourceStates_[size_t(i)], i, 2);
        }
        grid->setColumnStretch(2, 1);
        layout->addLayout(grid);
        layout = vtrpon::addSettingsGroup(contentLayout, "ndi_outputs.on_air_group", false);
        outputsLabel_ = new QLabel(this);
        vtrpon::setSettingsRole(outputsLabel_, "fieldLabel"); layout->addWidget(outputsLabel_);
        const std::array<const char *, 4> objects{"networkVideoCompositeEnabled", "networkVideoFillEnabled", "networkVideoKeyEnabled", "networkVideoAlphaEnabled"};
        for (unsigned i = 0; i < kinds_.size(); ++i) {
            kinds_[i] = new QCheckBox(this); kinds_[i]->setObjectName(QString::fromLatin1(objects[i]));
            layout->addWidget(kinds_[i]);
        }
        details_ = new QToolButton(this); details_->setCheckable(true);
        details_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); details_->setArrowType(Qt::RightArrow);
        details_->setObjectName(QStringLiteral("networkVideoDetails")); layout->addWidget(details_);
        detailsBody_ = new QWidget(this);
        auto *detailsLayout = new QFormLayout(detailsBody_); detailsLayout->setContentsMargins(0, 0, 0, 0);
        fillLabel_ = new QLabel(detailsBody_); vtrpon::setSettingsRole(fillLabel_, "fieldLabel");
        fillFormat_ = new QComboBox(detailsBody_); fillFormat_->setObjectName(QStringLiteral("networkVideoFillFormat"));
        fillFormat_->addItems({QStringLiteral("Straight"), QStringLiteral("Premultiplied")});
        fillLabel_->setBuddy(fillFormat_); detailsLayout->addRow(fillLabel_, fillFormat_);
        layout->addWidget(detailsBody_); detailsBody_->hide();
        alphaHelp_ = new QLabel(this); alphaHelp_->setWordWrap(true);
        vtrpon::setSettingsRole(alphaHelp_, "description"); layout->addWidget(alphaHelp_);
        connect(details_, &QToolButton::toggled, this, [this](bool expanded) {
            detailsBody_->setVisible(expanded); details_->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        });
        status_ = new QLabel(this); status_->setWordWrap(true);
        vtrpon::setSettingsRole(status_, "status");
        status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(status_); layout->addStretch();
        reload(); retranslate();
        connect(enabled_, &QCheckBox::toggled, this, [this](bool on) {
            auto config = vtrpon::savedNdiOutputs();
            if (config.enabled == on) return;
            config.enabled = on;
            vtrpon::saveNdiOutputs(config);
            save();
        });
        connect(add_, &QPushButton::clicked, this, [this] { addEntry(); });
        connect(rename_, &QPushButton::clicked, this, [this] { renameEntry(); });
        connect(list_, &QListWidget::itemDoubleClicked, this, [this] { renameEntry(); });
        connect(remove_, &QPushButton::clicked, this, [this] { removeEntry(); });
        connect(list_, &QListWidget::currentRowChanged, this, [this] { updateControls(); });
        connect(vtrpon::NdiOutputsNotifier::instance(), &vtrpon::NdiOutputsNotifier::changed, this,
                [this] {
                    { const QSignalBlocker block(enabled_); enabled_->setChecked(vtrpon::savedNdiOutputs().enabled); }
                    reloadList(); reloadKinds(); refreshStatus();
                });
        for (auto *kind : kinds_) connect(kind, &QCheckBox::toggled, this, [this] { save(); });
        connect(fillFormat_, &QComboBox::currentIndexChanged, this, [this] { save(); });
        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this] { refreshStatus(); });
        timer->start(500);
    }
    void reload() {
        reloadList();
        { const QSignalBlocker block(enabled_); enabled_->setChecked(vtrpon::savedNdiOutputs().enabled); }
        for (auto *combo : combos_) static_cast<vtrpon::NdiDestinationCombo *>(combo)->reload();
        reloadKinds();
    }
    void reloadKinds() {
        const auto settings = vtrpon::savedNetworkVideoSettings();
        const std::array<bool, 4> enabled{settings.compositeEnabled, settings.fillEnabled, settings.keyEnabled, settings.alphaEnabled};
        for (unsigned i = 0; i < kinds_.size(); ++i) {
            const QSignalBlocker block(kinds_[i]); kinds_[i]->setChecked(enabled[i]);
        }
        const QSignalBlocker format(fillFormat_);
        fillFormat_->setCurrentIndex(settings.premultipliedFill ? 1 : 0);
        updateControls();
    }
    void retranslate() {
        vtrpon::retranslateSettingsGroups(this);
        runtime_->retranslate();
        description_->setText(vtrpon::uiText("network_video.description"));
        enabled_->setText(vtrpon::uiText("network_video.enable_output"));
        enabledNote_->setText(vtrpon::uiText("ndi_outputs.enable_note"));
        listNote_->setText(vtrpon::uiText("ndi_outputs.list_note"));
        assignNote_->setText(vtrpon::uiText("ndi_outputs.assign_note"));
        add_->setText(vtrpon::uiText("ndi_outputs.add"));
        rename_->setText(vtrpon::uiText("ndi_outputs.rename"));
        remove_->setText(vtrpon::uiText("ndi_outputs.remove"));
        updateControls();
        for (int i = 0; i < vtrpon::kNdiSourceCount; ++i) {
            sourceLabels_[size_t(i)]->setText(vtrpon::ndiSourceLabel(vtrpon::NdiSource(i)));
            combos_[size_t(i)]->setAccessibleName(sourceLabels_[size_t(i)]->text());
            static_cast<vtrpon::NdiDestinationCombo *>(combos_[size_t(i)])->reload();
        }
        reloadList();
        outputsLabel_->setText(vtrpon::uiText("network_video.outputs"));
        const std::array<const char *, 4> labels{"output.on_air_composite", "output.on_air_fill", "output.on_air_key", "output.on_air_alpha"};
        for (unsigned i = 0; i < kinds_.size(); ++i) kinds_[i]->setText(vtrpon::uiText(labels[i]));
        details_->setText(vtrpon::uiText("network_video.details"));
        fillLabel_->setText(vtrpon::uiText("network_video.fill_format"));
        fillFormat_->setAccessibleName(fillLabel_->text());
        alphaHelp_->setText(vtrpon::uiText("network_video.alpha_help"));
        refreshStatus();
    }
private:
    bool onAirAssigned() const {
        return !vtrpon::savedNdiOutputs().sendingName(vtrpon::NdiSource::OnAir).isEmpty();
    }
    QString selectedId() const {
        const auto *item = list_->currentItem();
        return item ? item->data(Qt::UserRole).toString() : QString();
    }
    void reloadList() {
        const auto config = vtrpon::savedNdiOutputs();
        const QString keep = selectedId();
        const QSignalBlocker block(list_);
        list_->clear();
        for (const auto &entry : config.entries) {
            QString text = entry.name;
            for (int i = 0; i < vtrpon::kNdiSourceCount; ++i)
                if (config.assigned[size_t(i)] == entry.id)
                    text = vtrpon::uiText("ndi_outputs.used_by").arg(entry.name, vtrpon::ndiSourceLabel(vtrpon::NdiSource(i)));
            auto *item = new QListWidgetItem(text, list_);
            item->setData(Qt::UserRole, entry.id);
            if (entry.id == keep) list_->setCurrentItem(item);
        }
        if (!list_->currentItem() && list_->count() > 0) list_->setCurrentRow(0);
    }
    // Asks for a name no other destination has; empty when cancelled.
    QString askName(const vtrpon::NdiOutputsConfig &config, const QString &initial, const QString &ownId) {
        QString name = initial;
        for (;;) {
            bool ok = false;
            name = QInputDialog::getText(this, vtrpon::uiText("ndi_outputs.list_group"),
                vtrpon::uiText("ndi_outputs.name_prompt"), QLineEdit::Normal, name, &ok).trimmed();
            if (!ok) return {};
            bool used = name.isEmpty() || name.size() > 200;
            // ON AIR also sends "<name> Fill" / " Key" / " Alpha": no
            // destination may take one of those names.
            const std::array<QString, 4> suffixes{QString(), QStringLiteral(" Fill"), QStringLiteral(" Key"), QStringLiteral(" Alpha")};
            for (const auto &entry : config.entries) {
                if (entry.id == ownId) continue;
                for (const QString &suffix : suffixes)
                    used = used || (entry.name + suffix).compare(name, Qt::CaseInsensitive) == 0
                                || (name + suffix).compare(entry.name, Qt::CaseInsensitive) == 0;
            }
            if (!used) return name;
            QMessageBox::warning(this, vtrpon::uiText("ndi_outputs.list_group"), vtrpon::uiText("ndi_outputs.name_invalid"));
        }
    }
    void addEntry() {
        auto config = vtrpon::savedNdiOutputs();
        const QString name = askName(config, vtrpon::uniqueNdiOutputName(config, QStringLiteral("VidDeck-NDI")), {});
        if (name.isEmpty()) return;
        const QString id = config.addEntry(name);
        vtrpon::saveNdiOutputs(config);
        for (int row = 0; row < list_->count(); ++row)
            if (list_->item(row)->data(Qt::UserRole).toString() == id) list_->setCurrentRow(row);
    }
    void renameEntry() {
        auto config = vtrpon::savedNdiOutputs();
        const QString id = selectedId();
        const auto *entry = config.entry(id);
        if (!entry) return;
        const QString name = askName(config, entry->name, id);
        if (name.isEmpty() || name == entry->name) return;
        for (auto &e : config.entries) if (e.id == id) e.name = name;
        vtrpon::saveNdiOutputs(config);
    }
    void removeEntry() {
        auto config = vtrpon::savedNdiOutputs();
        const QString id = selectedId();
        if (!config.entry(id) || !usedBy(config, id).isEmpty()) return;
        config.removeEntry(id);
        vtrpon::saveNdiOutputs(config);
    }
    // The output using the destination, or empty.
    static QString usedBy(const vtrpon::NdiOutputsConfig &config, const QString &id) {
        for (int i = 0; i < vtrpon::kNdiSourceCount; ++i)
            if (!id.isEmpty() && config.assigned[size_t(i)] == id) return vtrpon::ndiSourceLabel(vtrpon::NdiSource(i));
        return {};
    }
    void save() {
        const auto ndi = vtrpon::savedNdiOutputs();
        const QString onAir = ndi.assignedName(vtrpon::NdiSource::OnAir);
        vtrpon::saveNetworkVideoSettings({!ndi.sendingName(vtrpon::NdiSource::OnAir).isEmpty(), onAir,
            kinds_[0]->isChecked(), kinds_[1]->isChecked(), kinds_[2]->isChecked(), kinds_[3]->isChecked(),
            fillFormat_->currentIndex() == 1});
        if (changed) changed();
        updateControls(); refreshStatus();
    }
    void refreshStatus() {
        const auto state = vtrpon::networkVideoState();
        QString text;
        const std::array<QString, 4> names{vtrpon::uiText("output.on_air_composite"), vtrpon::uiText("output.on_air_fill"), vtrpon::uiText("output.on_air_key"), vtrpon::uiText("output.on_air_alpha")};
        refreshSourceStates();
        if (!vtrpon::savedNdiOutputs().enabled) text = vtrpon::uiText("network_video.output_disabled");
        else if (!onAirAssigned()) text = vtrpon::uiText("ndi_outputs.on_air_off");
        else for (unsigned i = 0; i < kinds_.size(); ++i) if (kinds_[i]->isChecked()) {
            if (!text.isEmpty()) text += QLatin1Char('\n');
            const auto &output = state.outputs[i];
            text += names[i] + QStringLiteral(": ") + (output.error.isEmpty()
                ? vtrpon::uiText(output.running ? "network_video.output_running" : "network_video.output_starting")
                : vtrpon::uiText("network_video.output_error") + QStringLiteral(" ") + output.error);
            if (!output.name.isEmpty()) text += QStringLiteral(" — ") + output.name;
        }
        if (text.isEmpty()) text = vtrpon::uiText("network_video.no_outputs");
        if (!state.error.isEmpty()) text += QLatin1Char('\n') + state.error;
        status_->setText(text);
    }
    void refreshSourceStates() {
        const auto config = vtrpon::savedNdiOutputs();
        const auto onAir = vtrpon::networkVideoState();
        const auto preview = vtrpon::previewNetworkVideoState();
        for (int i = 0; i < vtrpon::kNdiSourceCount; ++i) {
            QString text;
            if (!config.enabled) {
                text = vtrpon::uiText("network_video.output_disabled");
            } else if (config.assignedName(vtrpon::NdiSource(i)).isEmpty()) {
                text = vtrpon::uiText("ndi_outputs.unassigned");
            } else if (i == int(vtrpon::NdiSource::OnAir)) {
                const auto &composite = onAir.outputs[0];
                text = !composite.error.isEmpty() ? vtrpon::uiText("network_video.output_error") + QStringLiteral(" ") + composite.error
                    : vtrpon::uiText(composite.running ? "network_video.output_running" : "network_video.output_starting");
            } else if (i == int(vtrpon::NdiSource::Preview)) {
                text = !preview.error.isEmpty() ? vtrpon::uiText("network_video.output_error") + QStringLiteral(" ") + preview.error
                    : vtrpon::uiText(preview.running ? "network_video.output_running" : "network_video.output_starting");
            } else {
                text = vtrpon::uiText("ndi_outputs.aux_state");
            }
            if (sourceStates_[size_t(i)]->text() != text) sourceStates_[size_t(i)]->setText(text);
        }
    }
    void updateControls() {
        const bool onAir = onAirAssigned();
        const QString id = selectedId();
        const QString user = usedBy(vtrpon::savedNdiOutputs(), id);
        const bool ndiOn = vtrpon::savedNdiOutputs().enabled;
        list_->setEnabled(ndiOn);
        add_->setEnabled(ndiOn);
        rename_->setEnabled(ndiOn && !id.isEmpty());
        remove_->setEnabled(ndiOn && !id.isEmpty() && user.isEmpty());
        inUse_->setVisible(!user.isEmpty());
        if (!user.isEmpty()) inUse_->setText(vtrpon::uiText("ndi_outputs.remove_in_use").arg(user));
        // VidDeck 1.39.4: without an ON AIR destination no kind is ticked
        // (ndi_outputs.cpp clears them); with NDI output off they keep their
        // ticks. In both cases none can be changed. With one, at least one stays ticked: the last ticked
        // box cannot be cleared (set ON AIR to None to stop it).
        int ticked = 0;
        for (auto *kind : kinds_) ticked += kind->isChecked() ? 1 : 0;
        for (auto *kind : kinds_) kind->setEnabled(onAir && !(ticked == 1 && kind->isChecked()));
        outputsLabel_->setEnabled(onAir);
        fillFormat_->setEnabled(onAir && kinds_[1]->isChecked());
        fillLabel_->setEnabled(fillFormat_->isEnabled());
        alphaHelp_->setVisible(onAir && (kinds_[1]->isChecked() || kinds_[2]->isChecked() || kinds_[3]->isChecked()));
    }
    std::array<QCheckBox *, 4> kinds_{};
    QLabel *outputsLabel_, *fillLabel_, *alphaHelp_;
    QToolButton *details_;
    QWidget *detailsBody_;
    QComboBox *fillFormat_;
    QLabel *title_, *description_, *status_;
    QLabel *listNote_, *assignNote_, *enabledNote_, *inUse_;
    QCheckBox *enabled_;
    QListWidget *list_;
    QPushButton *add_, *rename_, *remove_;
    std::array<QLabel *, vtrpon::kNdiSourceCount> sourceLabels_{}, sourceStates_{};
    std::array<QComboBox *, vtrpon::kNdiSourceCount> combos_{};
    vtrpon::AddonRuntimeStatusWidget *runtime_;
};

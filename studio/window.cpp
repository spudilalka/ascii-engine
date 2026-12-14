#include "window.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFormLayout>
#include <QGroupBox>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QSplitter>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>

#include <algorithm>
#include <array>
#include <climits>
#include <utility>
#include <cmath>

namespace studio {
namespace {

QLabel* label(const QString& text = {})
{
    auto* result = new QLabel(text);
    result->setTextFormat(Qt::PlainText);
    return result;
}
QScrollArea* scrollPanel(QWidget* content)
{
    auto* area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setWidget(content);
    return area;
}
template <typename Control, typename Value> void showValue(Control* control, Value value)
{
    const QSignalBlocker block(control);
    control->setValue(value);
}
int decimals(double step)
{
    for (int places = 0; places < 45; ++places, step *= 10)
        if (std::abs(step - std::round(step)) < 1e-5 && step >= .99999)
            return places;
    return 45;
}
QString valueText(QJsonValue value)
{
    if (value.isBool())
        return value.toBool() ? QObject::tr("On") : QObject::tr("Off");
    return QString::number(value.toDouble(), 'g', 6);
}
QIcon thumbnail(const QString& path)
{
    const QFileInfo file(path);
    if (path.isEmpty() || !file.isFile() || file.size() > 8 * 1024 * 1024)
        return {};
    QImageReader reader(path);
    const auto source = reader.size();
    if (!source.isValid() || source.width() > 4096 || source.height() > 4096)
        return {};
    reader.setScaledSize(source.scaled(QSize(64, 48), Qt::KeepAspectRatio));
    const auto image = reader.read();
    return image.isNull() ? QIcon{} : QIcon(QPixmap::fromImage(image));
}
void showColor(QPushButton* button, const QString& color)
{
    button->setText("#" + color);
    QPixmap sample(20, 14);
    sample.fill(QColor("#" + color));
    button->setIcon(QIcon(sample));
}

} // namespace

ParameterForm::ParameterForm(QString prefix, QWidget* parent)
    : QWidget(parent), form_(new QFormLayout(this)), prefix_(std::move(prefix))
{
    form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
}

void ParameterForm::present(const QJsonArray& parameters)
{
    QJsonArray definitions;
    for (const auto& item : parameters) {
        auto def = item.toObject();
        def.remove("value");
        definitions.append(def);
    }
    if (definitions != definition_) {
        while (form_->rowCount())
            form_->removeRow(0);
        setters_.clear();
        definition_ = definitions;
        for (const auto& item : parameters) {
            const auto def = item.toObject();
            const auto id = def.value("id").toString();
            const auto type = def.value("type").toString();
            if (id.isEmpty() || setters_.contains(id))
                continue;
            QWidget* editor = nullptr;
            if (type == "bool") {
                auto* box = new QCheckBox;
                connect(box, &QCheckBox::toggled, this, [this, id](bool value) { emit edited(id, value); });
                setters_[id] = [box](QJsonValue value) {
                    const QSignalBlocker block(box);
                    box->setChecked(value.toBool());
                };
                editor = box;
            } else if (type == "int") {
                auto* field = new QSpinBox;
                field->setRange(def.value("min").toInt(INT_MIN), def.value("max").toInt(INT_MAX));
                field->setSingleStep(std::max(1, def.value("step").toInt(1)));
                field->setKeyboardTracking(false);
                connect(field, &QSpinBox::valueChanged, this,
                        [this, id](int value) { emit edited(id, value); });
                setters_[id] = [field](QJsonValue value) { showValue(field, value.toInt()); };
                editor = field;
            } else if (type == "float") {
                auto* field = new QDoubleSpinBox;
                const auto low = def.value("min").toDouble(-1e30);
                const auto high = def.value("max").toDouble(1e30);
                const auto step = def.value("step").toDouble(.1);
                field->setDecimals(std::max(3, decimals(step)));
                field->setRange(low, high);
                field->setSingleStep(step);
                field->setKeyboardTracking(false);
                connect(field, &QDoubleSpinBox::valueChanged, this,
                        [this, id](double value) { emit edited(id, value); });
                setters_[id] = [field](QJsonValue value) { showValue(field, value.toDouble()); };
                editor = field;
            }
            if (!editor)
                continue;
            editor->setObjectName(prefix_ + id);
            auto* name = label(def.value("label").toString(id));
            name->setBuddy(editor);
            auto* defaultValue = label(tr("Default %1").arg(valueText(def.value("default"))));
            const auto description = def.value("description").toString();
            name->setToolTip(description);
            editor->setToolTip(description);
            auto* row = new QHBoxLayout;
            editor->setMaximumWidth(220);
            row->addWidget(editor);
            row->addWidget(defaultValue);
            row->addStretch(1);
            form_->addRow(name, row);
        }
    }
    for (const auto& item : parameters) {
        const auto def = item.toObject();
        const auto found = setters_.constFind(def.value("id").toString());
        if (found != setters_.cend())
            (*found)(def.value("value"));
    }
}

Window::Window(const QString& instance)
{
    setWindowTitle(tr("ASCII Studio"));
    resize(880, 660);
    setMinimumSize(700, 480);
    auto* main = new QVBoxLayout(this);
    auto* bar = new QHBoxLayout;
    instance_ = new QLineEdit(instance);
    instance_->setObjectName("instance");
    instance_->setMaxLength(32);
    instance_->setMaximumWidth(150);
    auto* connectButton = new QPushButton(tr("Connect"));
    auto* refreshButton = new QPushButton(tr("Refresh"));
    refreshButton->setObjectName("refresh");
    connection_ = label();
    connection_->setObjectName("connection");
    bar->addWidget(label(tr("Instance")));
    bar->addWidget(instance_);
    bar->addWidget(connectButton);
    bar->addStretch();
    bar->addWidget(connection_);
    bar->addWidget(refreshButton);
    main->addLayout(bar);

    controls_ = new QSplitter;
    controls_->setEnabled(false);
    main->addWidget(controls_, 1);
    auto* libraryPanel = new QWidget;
    libraryPanel->setMaximumWidth(340);
    auto* libraryLayout = new QVBoxLayout(libraryPanel);
    auto* heading = label(tr("Wallpaper library"));
    auto bold = heading->font();
    bold.setBold(true);
    heading->setFont(bold);
    libraryLayout->addWidget(heading);
    library_ = new QListWidget;
    library_->setObjectName("library");
    library_->setIconSize({64, 48});
    library_->setAlternatingRowColors(true);
    libraryLayout->addWidget(library_, 1);
    sceneInfo_ = label();
    sceneInfo_->setWordWrap(true);
    libraryLayout->addWidget(sceneInfo_);
    auto* sceneButtons = new QHBoxLayout;
    auto* rescan = new QPushButton(tr("Rescan"));
    auto* reload = new QPushButton(tr("Reload shader"));
    rescan->setObjectName("rescan");
    reload->setObjectName("reload");
    sceneButtons->addWidget(rescan);
    sceneButtons->addWidget(reload);
    libraryLayout->addLayout(sceneButtons);
    static_cast<QSplitter*>(controls_)->addWidget(libraryPanel);

    auto* tabs = new QTabWidget;
    tabs->setObjectName("settingsTabs");
    static_cast<QSplitter*>(controls_)->addWidget(tabs);
    static_cast<QSplitter*>(controls_)->setSizes({275, 605});

    auto* rendering = new QWidget;
    auto* form = new QFormLayout(rendering);
    font_ = new QLineEdit;
    font_->setObjectName("fontFile");
    auto* fileModel = new QFileSystemModel(font_);
    fileModel->setFilter(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot);
    fileModel->setRootPath("/");
    auto* fileCompleter = new QCompleter(fileModel, font_);
    font_->setCompleter(fileCompleter);
    fontApply_ = new QPushButton(tr("Apply"));
    fontApply_->setObjectName("fontApply");
    auto* file = new QHBoxLayout;
    file->addWidget(font_, 1);
    file->addWidget(fontApply_);
    form->addRow(tr("Font file"), file);
    fontSize_ = new QSpinBox;
    fontSize_->setObjectName("fontSize");
    fontSize_->setRange(1, 256);
    fontSize_->setSuffix(tr(" px"));
    fontSize_->setMaximumWidth(170);
    fontSize_->setKeyboardTracking(false);
    form->addRow(tr("Font size"), fontSize_);
    fps_ = new QSpinBox;
    fps_->setObjectName("fps");
    fps_->setRange(1, 120);
    fps_->setMaximumWidth(170);
    fps_->setKeyboardTracking(false);
    form->addRow(tr("Target FPS"), fps_);
    speed_ = new QDoubleSpinBox;
    speed_->setObjectName("speed");
    speed_->setRange(.01, 8);
    speed_->setMaximumWidth(170);
    speed_->setSingleStep(.05);
    speed_->setKeyboardTracking(false);
    speed_->setSuffix(tr("×"));
    form->addRow(tr("Animation speed"), speed_);
    foregroundButton_ = new QPushButton;
    foregroundButton_->setObjectName("foreground");
    backgroundButton_ = new QPushButton;
    backgroundButton_->setObjectName("background");
    foregroundButton_->setMaximumWidth(170);
    backgroundButton_->setMaximumWidth(170);
    form->addRow(tr("Foreground"), foregroundButton_);
    form->addRow(tr("Background"), backgroundButton_);
    pause_ = new QCheckBox(tr("Paused"));
    pause_->setObjectName("paused");
    form->addRow(tr("Playback"), pause_);
    tabs->addTab(scrollPanel(rendering), tr("Rendering"));

    auto* scene = new QWidget;
    auto* sceneLayout = new QVBoxLayout(scene);
    parameters_ = new ParameterForm("parameter.");
    sceneLayout->addWidget(parameters_);
    sceneLayout->addStretch();
    auto* reset = new QPushButton(tr("Reset to defaults"));
    reset->setObjectName("resetParameters");
    sceneLayout->addWidget(reset, 0, Qt::AlignRight);
    tabs->addTab(scrollPanel(scene), tr("Scene parameters"));

    auto* interaction = new QWidget;
    auto* interactionLayout = new QVBoxLayout(interaction);
    wallpaperInputControls_ = new QWidget;
    auto* inputLayout = new QFormLayout(wallpaperInputControls_);
    inputLayout->setContentsMargins(0, 0, 0, 0);
    wallpaperInput_ = new QComboBox;
    wallpaperInput_->setObjectName("wallpaperInput");
    inputLayout->addRow(tr("Wallpaper input"), wallpaperInput_);
    wallpaperInputHint_ = label();
    wallpaperInputHint_->setObjectName("wallpaperInputHint");
    wallpaperInputHint_->setWordWrap(true);
    inputLayout->addRow(wallpaperInputHint_);
    wallpaperInputControls_->hide();
    interactionLayout->addWidget(wallpaperInputControls_);
    connect(wallpaperInput_, qOverload<int>(&QComboBox::activated), this, [this](int index) {
        stage("wallpaperInput", "set-wallpaper-input", {{"value", wallpaperInput_->itemData(index).toString()}});
    });

    auto* profileForm = new QFormLayout;
    profile_ = new QComboBox;
    profile_->setObjectName("interactionPreset");
    profile_->addItem(tr("Disabled"), "none");
    profile_->addItem(tr("Flow"), "flow");
    profile_->addItem(tr("Water"), "water");
    profileForm->addRow(tr("Interaction profile"), profile_);
    interactionLayout->addLayout(profileForm);
    auto* triggerGroup = new QGroupBox(tr("Triggers"));
    auto* triggerLayout = new QGridLayout(triggerGroup);
    const std::array triggers{std::pair{"hover", tr("Hover")}, std::pair{"move", tr("Movement")},
                              std::pair{"click", tr("Press")}, std::pair{"hold", tr("Hold")},
                              std::pair{"release", tr("Release")}};
    int i = 0;
    for (const auto& [id, text] : triggers) {
        auto* box = new QCheckBox(text);
        box->setObjectName("trigger." + QString(id));
        triggerLayout->addWidget(box, i / 3, i % 3);
        triggers_[id] = box;
        connect(box, &QCheckBox::toggled, this, [this, id](bool value) {
            stage("trigger." + QString(id), "set-interaction", {{"name", id}, {"value", value}});
        });
        ++i;
    }
    interactionLayout->addWidget(triggerGroup);
    effects_ = new ParameterForm("effect.");
    interactionLayout->addWidget(effects_);
    interactionLayout->addStretch();
    tabs->addTab(scrollPanel(interaction), tr("Interaction"));

    details_ = label();
    details_->setObjectName("details");
    details_->setWordWrap(true);
    outputs_ = label();
    outputs_->setObjectName("outputs");
    outputs_->setWordWrap(true);
    outputs_->setTextFormat(Qt::PlainText);
    outputs_->hide();
    notice_ = label();
    notice_->setObjectName("notice");
    notice_->setWordWrap(true);
    main->addWidget(details_);
    main->addWidget(outputs_);
    main->addWidget(notice_);

    debounce_.setSingleShot(true);
    debounce_.setInterval(160);
    connect(&debounce_, &QTimer::timeout, this, &Window::flush);
    connect(connectButton, &QPushButton::clicked, this,
            [this] { client_.attach(instance_->text().trimmed()); });
    connect(instance_, &QLineEdit::returnPressed, connectButton, &QPushButton::click);
    connect(refreshButton, &QPushButton::clicked, this, &Window::refresh);
    connect(&client_, &Connection::connectionChanged, this, [this](bool online, const QString& message) {
        ready_ = false;
        scenePending_ = false;
        controls_->setEnabled(false);
        debounce_.stop();
        edits_.clear();
        needsRefresh_ = false;
        connection_->setText((online ? tr("Connected · %1") : tr("Disconnected · %1")).arg(client_.instance()));
        if (online) {
            notice_->clear();
            refresh();
        } else {
            details_->clear();
            outputs_->hide();
            notice_->setText(
                tr("%1\nStart a scene preview or wallpaper with --ipc %2, then connect here.").arg(message, client_.instance()));
        }
    });
    connect(&client_, &Connection::completed, this, &Window::reviewResponse);
    connect(&client_, &Connection::error, this, [this](const QString& error) { notice_->setText(error); });
    connect(&client_, &Connection::drained, this, [this] {
        if (needsRefresh_ && edits_.isEmpty())
            refresh();
    });
    connect(library_, &QListWidget::itemClicked, this, [this] { chooseScene(); });
    connect(library_, &QListWidget::itemActivated, this, [this] { chooseScene(); });
    connect(rescan, &QPushButton::clicked, this, [this] {
        notice_->clear();
        flush();
        client_.submit("rescan-scenes");
    });
    connect(reload, &QPushButton::clicked, this, [this] {
        notice_->clear();
        flush();
        client_.submit("reload");
    });
    connect(reset, &QPushButton::clicked, this, [this] {
        clearSceneEdits();
        client_.submit("reset-parameters", scoped());
    });
    connect(fontApply_, &QPushButton::clicked, this,
            [this] { stage("fontFile", "set-font", {{"value", QDir::cleanPath(font_->text().trimmed())}}); });
    connect(font_, &QLineEdit::returnPressed, fontApply_, &QPushButton::click);
    connect(fontSize_, &QSpinBox::valueChanged, this,
            [this](int v) { stage("fontSize", "set-font-size", {{"value", v}}); });
    connect(fps_, &QSpinBox::valueChanged, this, [this](int v) { stage("fps", "set-fps", {{"value", v}}); });
    connect(speed_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { stage("speed", "set-speed", {{"value", v}}); });
    connect(pause_, &QCheckBox::toggled, this,
            [this](bool paused) { stage("pause", paused ? "pause" : "resume", {}); });
    connect(foregroundButton_, &QPushButton::clicked, this,
            [this] { chooseColor("set-foreground", QColor("#" + foreground_)); });
    connect(backgroundButton_, &QPushButton::clicked, this,
            [this] { chooseColor("set-background", QColor("#" + background_)); });
    connect(parameters_, &ParameterForm::edited, this, [this](const QString& id, QJsonValue value) {
        if (!scenePending_)
            stage("parameter." + id, "set-parameter", scoped({{"id", id}, {"value", value}}));
    });
    connect(effects_, &ParameterForm::edited, this, [this](const QString& id, QJsonValue value) {
        stage("effect." + id, "set-interaction", {{"name", id}, {"value", value}});
    });
    connect(profile_, &QComboBox::activated, this, [this](int index) {
        stage("profile", "set-interaction",
              {{"name", "preset"}, {"value", profile_->itemData(index).toString()}});
    });
    client_.attach(instance);
}

void Window::stage(const QString& key, QString command, QJsonObject arguments)
{
    if (!ready_)
        return;
    if (edits_.isEmpty())
        notice_->clear();
    edits_[key] = {std::move(command), std::move(arguments)};
    debounce_.start();
}

void Window::flush()
{
    debounce_.stop();
    const auto edits = std::exchange(edits_, {});
    for (auto it = edits.cbegin(); it != edits.cend(); ++it)
        if (!client_.submit(it->command, it->arguments, it.key()))
            needsRefresh_ = true;
    if (needsRefresh_ && edits.isEmpty())
        refresh();
}

void Window::refresh()
{
    if (!edits_.isEmpty()) {
        needsRefresh_ = true;
        return;
    }
    needsRefresh_ = false;
    client_.submit("get-state", {}, "state");
}

QJsonObject Window::scoped(QJsonObject arguments) const
{
    if (!sceneRevision_.isEmpty()) {
        arguments["scene"] = sceneId_;
        arguments["revision"] = sceneRevision_;
    }
    return arguments;
}

void Window::clearSceneEdits()
{
    for (auto it = edits_.begin(); it != edits_.end();) {
        if (it->command == "set-parameter" || it->command == "reset-parameters")
            it = edits_.erase(it);
        else
            ++it;
    }
    client_.discardSceneEdits();
}

void Window::chooseScene()
{
    const auto* item = library_->currentItem();
    if (!item)
        return;
    const auto id = item->data(Qt::UserRole).toString();
    if (id == (scenePending_ ? requestedScene_ : sceneId_))
        return;
    requestedScene_ = id;
    clearSceneEdits();
    scenePending_ = true;
    notice_->clear();
    parameters_->setEnabled(false);
    if (!client_.submit("set-scene", {{"id", id}}, "scene")) {
        scenePending_ = false;
        refresh();
    }
}

void Window::chooseColor(const QString& command, const QColor& color)
{
    auto* dialog = new QColorDialog(color, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(command == "set-foreground" ? tr("Foreground color") : tr("Background color"));
    connect(dialog, &QColorDialog::colorSelected, this, [this, command](const QColor& chosen) {
        stage(command, command, {{"value", chosen.name().mid(1).toUpper()}});
    });
    dialog->open();
}

void Window::reviewResponse(const QString& command, const QJsonObject& response)
{
    const bool ok = response.value("ok").toBool();
    if (!ok)
        notice_->setText(response.value("error").toObject().value("message").toString());
    if (command == "get-state") {
        if (ok && edits_.isEmpty() && !scenePending_)
            present(response.value("result").toObject());
        return;
    }
    if (command == "set-scene")
        scenePending_ = false;
    needsRefresh_ = true;
}

void Window::present(const QJsonObject& state)
{
    const auto scene = state.value("scene").toObject();
    if (!scene.value("id").isString() || !state.value("scenes").isArray() ||
        !state.value("parameters").isArray() || !state.value("font").isObject()) {
        notice_->setText(tr("The engine returned an incomplete state snapshot."));
        return;
    }
    const auto revision = state.value("sceneRevision").toString();
    if (sceneId_ != scene.value("id").toString() || sceneRevision_ != revision) {
        clearSceneEdits();
        sceneId_ = scene.value("id").toString();
        sceneRevision_ = revision;
    }
    ready_ = true;
    controls_->setEnabled(true);
    parameters_->setEnabled(true);
    sceneInfo_->setText(scene.value("description").toString());
    const auto scenes = state.value("scenes").toArray();
    if (libraryNames_ != scenes) {
        libraryNames_ = scenes;
        library_->clear();
        for (const auto& value : scenes) {
            const auto item = value.toObject();
            auto* row = new QListWidgetItem(thumbnail(item.value("preview").toString()),
                                            item.value("name").toString(), library_);
            row->setData(Qt::UserRole, item.value("id").toString());
            row->setSizeHint({0, row->icon().isNull() ? 28 : 50});
            row->setToolTip(item.value("description").toString());
        }
    }
    for (int i = 0; i < library_->count(); ++i) {
        auto* row = library_->item(i);
        const bool active = row->data(Qt::UserRole).toString() == sceneId_;
        auto style = row->font();
        style.setBold(active);
        row->setFont(style);
        if (active)
            library_->setCurrentItem(row);
    }

    const auto font = state.value("font").toObject();
    const auto capabilities = state.value("capabilities").toObject();
    font_->setText(font.value("path").toString());
    font_->setEnabled(capabilities.value("runtimeFontFile").toBool());
    fontApply_->setEnabled(font_->isEnabled());
    fontSize_->setEnabled(capabilities.value("runtimeFontSize").toBool());
    showValue(fontSize_, font.value("size").toInt());
    showValue(fps_, state.value("fps").toInt());
    showValue(speed_, state.value("speed").toDouble());
    foreground_ = state.value("foreground").toString();
    background_ = state.value("background").toString();
    showColor(foregroundButton_, foreground_);
    showColor(backgroundButton_, background_);
    const bool paused = state.value("paused").toBool();
    {
        const QSignalBlocker block(pause_);
        pause_->setChecked(paused);
    }
    parameters_->present(state.value("parameters").toArray());
    const auto input = state.value("wallpaperInput").toObject();
    wallpaperInputControls_->setVisible(!input.isEmpty());
    if (!input.isEmpty()) {
        const QSignalBlocker block(wallpaperInput_);
        wallpaperInput_->clear();
        for (const auto& item : input.value("available").toArray()) {
            const auto mode = item.toString();
            if (mode == "none")
                wallpaperInput_->addItem(tr("None (click-through)"), mode);
            else if (mode == "surface")
                wallpaperInput_->addItem(tr("Exposed wallpaper"), mode);
            else if (mode == "hyprland")
                wallpaperInput_->addItem(tr("Hyprland cursor"), mode);
        }
        const auto mode = input.value("mode").toString();
        wallpaperInput_->setCurrentIndex(wallpaperInput_->findData(mode));
        if (mode == "surface")
            wallpaperInputHint_->setText(tr("Exposed wallpaper receives motion and buttons. Windows and panels keep their input."));
        else if (mode == "hyprland")
            wallpaperInputHint_->setText(tr("Cursor position and movement across monitors. Click-through stays on. Press, hold and release effects are inactive."));
        else
            wallpaperInputHint_->setText(tr("Click-through is on. Pointer effects are inactive."));
    }
    const auto interaction = state.value("interaction").toObject();
    profile_->setVisible(interaction.contains("preset"));
    profile_->setCurrentIndex(profile_->findData(interaction.value("preset").toString()));
    const auto triggers = interaction.value("triggers").toObject();
    for (auto it = triggers_.cbegin(); it != triggers_.cend(); ++it) {
        const QSignalBlocker block(*it);
        (*it)->setVisible(triggers.value(it.key()).isBool());
        (*it)->setChecked(triggers.value(it.key()).toBool());
    }
    QJsonArray effects;
    const auto settings = interaction.value("settings").toObject();
    for (const auto& item : interaction.value("definitions").toArray()) {
        auto def = item.toObject();
        const auto value = settings.value(def.value("id").toString());
        if (!value.isDouble())
            continue;
        def["value"] = value;
        effects.append(def);
    }
    effects_->present(effects);
    const bool showOutputs = state.contains("outputMode");
    outputs_->setVisible(showOutputs);
    if (showOutputs) {
        QStringList lines;
        for (const auto& item : state.value("outputs").toArray()) {
            const auto output = item.toObject();
            const auto name = output.value("name").toString();
            if (!output.value("rendering").toBool()) {
                lines << (output.value("connected").toBool() ? tr("%1 · Waiting for a drawable surface").arg(name)
                                                            : tr("%1 · Disconnected").arg(name));
                continue;
            }
            const auto surface = output.value("surface").toObject();
            const auto framebuffer = output.value("framebuffer").toObject();
            const auto outputGrid = output.value("grid").toObject();
            lines << tr("%1 · %2 × %3 logical @ %4× · %5 × %6 framebuffer · %7 × %8 cells")
                         .arg(name)
                         .arg(surface.value("width").toInt()).arg(surface.value("height").toInt())
                         .arg(surface.value("bufferScale").toInt())
                         .arg(framebuffer.value("width").toInt()).arg(framebuffer.value("height").toInt())
                         .arg(outputGrid.value("columns").toInt()).arg(outputGrid.value("rows").toInt());
        }
        if (lines.empty())
            lines << tr("Waiting for outputs");
        if (state.value("outputMode").toString() == "all")
            lines.prepend(tr("All outputs"));
        outputs_->setText(lines.join('\n'));
        details_->setText(tr("%1 · %2 FPS target · %3 × %4 px glyph · %5 px font · %6")
                              .arg(scene.value("name").toString()).arg(fps_->value())
                              .arg(font.value("cellWidth").toInt()).arg(font.value("cellHeight").toInt())
                              .arg(fontSize_->value()).arg(paused ? tr("Paused") : tr("Playing")));
        return;
    }
    const auto fb = state.value("framebuffer").toObject();
    const auto grid = state.value("grid").toObject();
    details_->setText(
        tr("%1 · %2 FPS target · %3 × %4 framebuffer · %5 × %6 cells · %7 × %8 px glyph · %9 px font · %10")
            .arg(scene.value("name").toString())
            .arg(fps_->value())
            .arg(fb.value("width").toInt())
            .arg(fb.value("height").toInt())
            .arg(grid.value("columns").toInt())
            .arg(grid.value("rows").toInt())
            .arg(font.value("cellWidth").toInt())
            .arg(font.value("cellHeight").toInt())
            .arg(fontSize_->value())
            .arg(paused ? tr("Paused") : tr("Playing")));
}

} // namespace studio

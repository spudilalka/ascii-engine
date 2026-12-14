#pragma once

#include "connection.hpp"

#include <QJsonArray>
#include <QMap>
#include <QWidget>
#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;

namespace studio {

class ParameterForm final : public QWidget {
    Q_OBJECT
public:
    explicit ParameterForm(QString prefix, QWidget* parent = nullptr);
    void present(const QJsonArray& parameters);

signals:
    void edited(const QString& id, QJsonValue value);

private:
    QFormLayout* form_;
    QString prefix_;
    QJsonArray definition_;
    QMap<QString, std::function<void(QJsonValue)>> setters_;
};

class Window final : public QWidget {
    Q_OBJECT
public:
    explicit Window(const QString& instance);

private:
    struct Edit {
        QString command;
        QJsonObject arguments;
    };
    void stage(const QString& key, QString command, QJsonObject arguments);
    void flush();
    void refresh();
    void chooseScene();
    void present(const QJsonObject& state);
    void chooseColor(const QString& command, const QColor& color);
    void clearSceneEdits();
    QJsonObject scoped(QJsonObject arguments = {}) const;
    void reviewResponse(const QString& command, const QJsonObject& response);

    Connection client_;
    QTimer debounce_;
    QMap<QString, Edit> edits_;
    bool needsRefresh_{}, ready_{}, scenePending_{};
    QString sceneId_, sceneRevision_, requestedScene_;
    QString foreground_, background_;
    QJsonArray libraryNames_;
    QWidget* controls_;
    QLabel *connection_, *details_, *sceneInfo_, *outputs_, *notice_;
    QLineEdit *instance_, *font_;
    QListWidget* library_;
    QSpinBox *fontSize_, *fps_;
    QDoubleSpinBox* speed_;
    QCheckBox* pause_;
    QPushButton *fontApply_, *foregroundButton_, *backgroundButton_;
    ParameterForm *parameters_, *effects_;
    QComboBox *profile_, *wallpaperInput_;
    QWidget* wallpaperInputControls_;
    QLabel* wallpaperInputHint_;
    QMap<QString, QCheckBox*> triggers_;
};

} // namespace studio

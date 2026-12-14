#include "connection.hpp"
#include "window.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QColorDialog>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocalServer>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>

namespace {
QJsonObject decode(const QByteArray& bytes) { return QJsonDocument::fromJson(bytes).object(); }
struct Peer {
    QTemporaryDir root;
    QLocalServer listener;
    QPointer<QLocalSocket> socket;
    QList<QJsonObject> requests;
    const QString old = qEnvironmentVariable("XDG_RUNTIME_DIR");

    Peer()
    {
        qputenv("XDG_RUNTIME_DIR", root.path().toUtf8());
        QDir(root.path()).mkdir("ascii-engine");
        QFile::setPermissions(root.filePath("ascii-engine"),
                              QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QObject::connect(&listener, &QLocalServer::newConnection, &listener, [this] {
            socket = listener.nextPendingConnection();
            QObject::connect(socket, &QLocalSocket::readyRead, &listener, [this] {
                while (socket && socket->canReadLine())
                    requests.append(decode(socket->readLine()));
            });
        });
    }
    ~Peer()
    {
        if (old.isEmpty())
            qunsetenv("XDG_RUNTIME_DIR");
        else
            qputenv("XDG_RUNTIME_DIR", old.toUtf8());
    }
    bool listen() { return listener.listen(root.filePath("ascii-engine/default.sock")); }
    QByteArray reply(int index) const
    {
        return QJsonDocument(QJsonObject{{"version", 1},
                                         {"id", requests.at(index).value("id")},
                                         {"ok", true},
                                         {"result", QJsonObject{}}})
                   .toJson(QJsonDocument::Compact) +
               '\n';
    }
};
} // namespace

class StudioTests : public QObject {
    Q_OBJECT
private slots:
    void transport()
    {
        Peer peer;
        QVERIFY(peer.root.isValid() && peer.listen());
        studio::Connection connection;
        QSignalSpy completed(&connection, &studio::Connection::completed);
        QSignalSpy status(&connection, &studio::Connection::connectionChanged);
        connection.attach("default");
        QTRY_VERIFY(connection.connected());
        QVERIFY(connection.submit("ping"));
        QTRY_COMPARE(peer.requests.size(), 1);

        for (int n = 0; n < 80; ++n)
            QVERIFY(connection.submit("set-fps", {{"value", n}}, "fps"));
        QVERIFY(
            connection.submit("set-parameter", {{"scene", "old"}, {"id", "amount"}, {"value", 3}}, "amount"));
        connection.discardSceneEdits();
        QVERIFY(connection.submit("set-scene", {{"id", "new"}}));
        QCOMPARE(peer.requests.size(), 1);
        const auto reply = peer.reply(0);
        peer.socket->write(reply.first(8));
        peer.socket->flush();
        QTest::qWait(30);
        QCOMPARE(completed.size(), 0);
        peer.socket->write(reply.sliced(8));
        QTRY_COMPARE(peer.requests.size(), 2);
        QCOMPARE(peer.requests[1].value("args").toObject().value("value").toInt(), 79);
        peer.socket->write(peer.reply(1));
        QTRY_COMPARE(peer.requests.size(), 3);
        QCOMPARE(peer.requests[2].value("command").toString(), QString("set-scene"));
        peer.socket->write("{bad}\n");
        QTRY_VERIFY(!connection.connected());

        peer.listener.close();
        QVERIFY(peer.listen());
        QTRY_VERIFY_WITH_TIMEOUT(connection.connected(), 3500);
        QVERIFY(connection.submit("get-state"));
        QTRY_COMPARE(peer.requests.size(), 4);
        peer.socket->write(peer.reply(3));
        QTRY_COMPARE(completed.size(), 3);
        QVERIFY(status.size() >= 4);
        peer.socket->disconnectFromServer();
        QTRY_VERIFY(!connection.connected());
    }

    void dynamicForm()
    {
        studio::ParameterForm form("fixture.");
        QSignalSpy changed(&form, &studio::ParameterForm::edited);
        const QJsonObject enabled{
            {"id", "enable"}, {"label", "Enable"}, {"type", "bool"}, {"default", false}, {"value", true}};
        const QJsonObject amount{{"id", "amount"}, {"label", "Amount"}, {"description", "Example"},
                                 {"type", "int"},  {"min", 1},          {"max", 24},
                                 {"step", 2},      {"default", 4},      {"value", 6}};
        const QJsonObject fraction{{"id", "fraction"}, {"label", "Fraction"}, {"type", "float"},
                                   {"min", 0.0},       {"max", 1.0},          {"step", .005},
                                   {"default", .25},   {"value", .625}};
        form.present({enabled, amount, fraction});
        auto* spin = form.findChild<QSpinBox*>("fixture.amount");
        QVERIFY(spin);
        QCOMPARE(spin->value(), 6);
        QCOMPARE(spin->singleStep(), 2);
        QCOMPARE(spin->maximum(), 24);
        QCOMPARE(form.findChild<QDoubleSpinBox*>("fixture.fraction")->value(), .625);
        QVERIFY(form.findChild<QCheckBox*>("fixture.enable")->isChecked());
        QCOMPARE(changed.size(), 0);
        spin->setValue(8);
        QCOMPARE(changed.size(), 1);
        form.present({enabled, amount, fraction});
        QCOMPARE(spin->value(), 6);
        QCOMPARE(changed.size(), 1);
        form.present({fraction});
        QVERIFY(!form.findChild<QSpinBox*>("fixture.amount"));
    }

    void liveWindow()
    {
        const auto scenes = qEnvironmentVariable("STUDIO_TEST_SCENES");
        const auto artifacts = qEnvironmentVariable("STUDIO_TEST_OUTPUT");
        QVERIFY2(!scenes.isEmpty() && !artifacts.isEmpty(),
                 "Run with a real engine and the integration fixture");
        const auto testInstance = qEnvironmentVariable("STUDIO_TEST_INSTANCE", "studio-test");
        studio::Window window(testInstance);
        window.show();
        auto find = [&]<typename Widget>(const QString& name) { return window.findChild<Widget*>(name); };
        auto* list = find.operator()<QListWidget>("library");
        auto* details = find.operator()<QLabel>("details");
        auto* notice = find.operator()<QLabel>("notice");
        auto* tabs = find.operator()<QTabWidget>("settingsTabs");
        QTRY_COMPARE(list->count(), 4);
        const auto outputs = qEnvironmentVariable("STUDIO_TEST_EXPECT_OUTPUTS");
        if (!outputs.isEmpty()) {
            const auto* outputLabel = find.operator()<QLabel>("outputs");
            QVERIFY(outputLabel);
            for (const auto& output : outputs.split(','))
                QTRY_VERIFY(outputLabel->text().contains(output));
            QVERIFY(outputLabel->text().contains("1920"));
            QVERIFY(outputLabel->text().contains("1080"));
        }
        auto itemFor = [&](const QString& id) -> QListWidgetItem* {
            for (int i = 0; i < list->count(); ++i)
                if (list->item(i)->data(Qt::UserRole) == id)
                    return list->item(i);
            return nullptr;
        };
        auto clickScene = [&](const QString& id) {
            auto* item = itemFor(id);
            QVERIFY(item);
            list->scrollToItem(item);
            QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(item).center());
            QTRY_VERIFY(details->text().startsWith(item->text()));
        };
        clickScene("orbit");
        QVERIFY(find.operator()<QSpinBox>("parameter.bands"));
        QVERIFY(find.operator()<QCheckBox>("parameter.reverse"));
        clickScene("water");
        clickScene("flow");
        clickScene("koi-pond");
        tabs->setCurrentIndex(1);
        auto* fish = find.operator()<QSpinBox>("parameter.fish_count");
        QVERIFY(fish);
        QCOMPARE(fish->maximum(), 24);
        fish->setValue(10);
        fish->setValue(12);
        fish->setValue(16);
        find.operator()<QCheckBox>("parameter.shoal")->setChecked(true);

        tabs->setCurrentIndex(0);
        find.operator()<QSpinBox>("fontSize")->setValue(18);
        find.operator()<QSpinBox>("fps")->setValue(60);
        find.operator()<QDoubleSpinBox>("speed")->setValue(.8);
        find.operator()<QCheckBox>("paused")->setChecked(true);
        QTRY_VERIFY(details->text().contains("18 px font") && details->text().contains("60 FPS") &&
                    details->text().endsWith("Paused"));
        const auto initialFont = find.operator()<QLineEdit>("fontFile")->text();
        const QString otherFont = qEnvironmentVariable("STUDIO_TEST_FONT");
        QVERIFY(!otherFont.isEmpty());
        find.operator()<QLineEdit>("fontFile")->setText(otherFont);
        find.operator()<QPushButton>("fontApply")->click();
        QTRY_VERIFY(details->text().contains("18 px font"));
        QTest::qWait(350);
        QCOMPARE(find.operator()<QLineEdit>("fontFile")->text(), otherFont);
        find.operator()<QLineEdit>("fontFile")->setText("/missing-font.ttf");
        find.operator()<QPushButton>("fontApply")->click();
        QTRY_VERIFY(notice->text().contains("regular file"));
        QTRY_COMPARE(find.operator()<QLineEdit>("fontFile")->text(), otherFont);
        QVERIFY(initialFont != otherFont);

        for (const auto& [id, code] :
             {std::pair{"foreground", "AABBC0"}, std::pair{"background", "182129"}}) {
            auto* button = find.operator()<QPushButton>(id);
            button->click();
            auto* dialog = window.findChild<QColorDialog*>();
            QVERIFY(dialog);
            dialog->setCurrentColor(QColor("#" + QString(code)));
            dialog->accept();
            QTRY_COMPARE(button->text(), "#" + QString(code));
        }
        tabs->setCurrentIndex(2);
        if (qEnvironmentVariableIsSet("STUDIO_TEST_WALLPAPER_INPUT")) {
            auto* input = find.operator()<QComboBox>("wallpaperInput");
            const auto* hint = find.operator()<QLabel>("wallpaperInputHint");
            QVERIFY(input && hint && input->isVisible());
            auto selectMode = [&](const QString& mode) {
                const int index = input->findData(mode);
                QVERIFY(index >= 0);
                QVERIFY(QMetaObject::invokeMethod(input, "activated", Q_ARG(int, index)));
                QTRY_COMPARE(input->currentData().toString(), mode);
            };
            selectMode("surface");
            QTRY_VERIFY(hint->text().contains("receives motion and buttons"));
            selectMode("hyprland");
            QTRY_VERIFY(hint->text().contains("Press, hold and release effects are inactive"));
            selectMode("none");
            QTRY_VERIFY(hint->text().contains("Pointer effects are inactive"));
        }
        auto* move = find.operator()<QCheckBox>("trigger.move");
        QVERIFY(move->isChecked());
        move->setChecked(false);
        auto* damping = find.operator()<QDoubleSpinBox>("effect.ripple-damping");
        QVERIFY(damping);
        damping->setValue(1.65);
        QTest::qWait(350);
        QVERIFY(window.grab().save(QDir(artifacts).filePath("studio-interaction.png")));

        tabs->setCurrentIndex(1);
        QCOMPARE(fish->value(), 16);
        QVERIFY(find.operator()<QCheckBox>("parameter.shoal")->isChecked());
        QVERIFY(window.grab().save(QDir(artifacts).filePath("studio-koi.png")));
        tabs->setCurrentIndex(0);
        find.operator()<QCheckBox>("paused")->setChecked(false);
        QTRY_VERIFY(details->text().endsWith("Playing"));

        clickScene("water");
        QFile shader(QDir(scenes).filePath("water/scene.frag"));
        QVERIFY(shader.open(QIODevice::WriteOnly | QIODevice::Truncate));
        shader.write("float scene(vec2 p) { return 0.3; }\n");
        shader.close();
        auto* reload = find.operator()<QPushButton>("reload");
        reload->click();
        QTest::qWait(300);
        QVERIFY(notice->text().isEmpty());
        QVERIFY(shader.open(QIODevice::WriteOnly | QIODevice::Truncate));
        shader.write("invalid GLSL\n");
        shader.close();
        reload->click();
        QTRY_VERIFY(notice->text().contains("Previous scene retained"));
        QVERIFY(details->text().startsWith("Water"));

        const QDir root(scenes);
        QVERIFY(root.mkdir("studio-fixture"));
        QFile manifest(root.filePath("studio-fixture/scene.toml"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        manifest.write(
            "schema=1\nid='studio-fixture'\nname='Studio Test Scene'\ndescription='Temporary scene'\n"
            "shader='scene.frag'\ninteraction='none'\n"
            "[[parameters]]\nid='tone'\nlabel='Tone'\ntype='float'\ndefault=0.2\nmin=0.0\nmax=1.0\n");
        manifest.close();
        QFile newShader(root.filePath("studio-fixture/scene.frag"));
        QVERIFY(newShader.open(QIODevice::WriteOnly));
        newShader.write("float scene(vec2 p) { return param_tone; }\n");
        newShader.close();
        find.operator()<QPushButton>("rescan")->click();
        QTRY_COMPARE(list->count(), 5);
        clickScene("studio-fixture");
        QVERIFY(find.operator()<QDoubleSpinBox>("parameter.tone"));
        window.close();

        studio::Window reopened(testInstance);
        reopened.show();
        auto* reopenedDetails = reopened.findChild<QLabel*>("details");
        QTRY_VERIFY(reopenedDetails->text().startsWith("Studio Test Scene") &&
                    reopenedDetails->text().contains("60 FPS") &&
                    reopenedDetails->text().contains("18 px font"));
        QCOMPARE(reopened.findChild<QPushButton*>("foreground")->text(), QString("#AABBC0"));
        QVERIFY(reopened.grab().save(QDir(artifacts).filePath("studio-rendering.png")));
    }
};

QTEST_MAIN(StudioTests)
#include "studio_tests.moc"

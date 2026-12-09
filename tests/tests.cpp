#include "backup.h"
#include "banner.h"
#include "editing.h"
#include "findbar.h"
#include "formatting.h"
#include "highlighter.h"
#include "mainwindow.h"
#include "markdown.h"
#include "textfile.h"
#include "views.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTest>
#include <QTimer>
#include <QTextLayout>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

using namespace Qt::StringLiterals;

namespace {

QString fixture(const QString &name)
{
    return QStringLiteral(TESTS_DIR "/fixtures/") + name;
}

QString readFixture(const QString &name)
{
    QString error;
    const auto file = TextFile::read(fixture(name), &error);
    return file ? file->text : QString();
}

QAction *previewAction(QMainWindow &window)
{
    for (QAction *action : window.menuBar()->findChildren<QAction *>()) {
        if (action->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_Slash))
            return action;
    }
    return nullptr;
}

// The text of a block styled with the format property, e.g. "**bold**" -> "bold".
QString styled(const QTextBlock &block, const std::function<bool(const QTextCharFormat &)> &has)
{
    QString result;
    for (const QTextLayout::FormatRange &range : block.layout()->formats()) {
        if (has(range.format))
            result += block.text().mid(range.start, range.length);
    }
    return result;
}

// Characters dimmed as markup in the editor's palette.
QString dimmed(const Editor &editor, const QTextBlock &block)
{
    const QColor dim = mix(editor.palette().color(QPalette::Base), editor.palette().color(QPalette::Text), 0.45);
    return styled(block, [&](const QTextCharFormat &f) { return f.foreground().color() == dim; });
}

void writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bytes);
}

void clickBanner(MainWindow &window, const QString &button)
{
    auto *banner = window.findChild<Banner *>();
    QVERIFY(!banner->isHidden());
    for (auto *b : banner->findChildren<QPushButton *>()) {
        if (!b->isHidden() && b->text() == button) {
            b->click();
            return;
        }
    }
    QFAIL(qPrintable(u"No button "_s + button));
}

// Runs a command on text where `|` marks the cursor and `⟨…⟩` the selection,
// and returns the result marked the same way.
QString edited(QString text, const std::function<void(QTextCursor &)> &command)
{
    const QChar open(0x27E8), close(0x27E9), bar(QLatin1Char('|'));
    int anchor = text.indexOf(open);
    int position;
    if (anchor >= 0) {
        text.remove(anchor, 1);
        position = text.indexOf(close);
        text.remove(position, 1);
    } else {
        anchor = position = text.indexOf(bar);
        text.remove(position, 1);
    }

    QTextDocument doc(text);
    QTextCursor cursor(&doc);
    cursor.setPosition(anchor);
    cursor.setPosition(position, QTextCursor::KeepAnchor);
    command(cursor);

    QString result = doc.toPlainText();
    if (!cursor.hasSelection())
        return result.insert(cursor.position(), bar);
    result.insert(cursor.selectionEnd(), close);
    return result.insert(cursor.selectionStart(), open);
}

} // namespace

class Tests : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Backups go to a test folder, not to the real state folder.
        QStandardPaths::setTestModeEnabled(true);
        QDir(Backup::directory()).removeRecursively();
    }

    void cleanupTestCase()
    {
        QDir(Backup::directory()).removeRecursively();
    }

    void textFileRoundTrip_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<bool>("crlf");
        QTest::addColumn<bool>("bom");
        QTest::newRow("lf") << QByteArray("# Title\n\ntext\n") << false << false;
        QTest::newRow("crlf") << QByteArray("# Title\r\n\r\ntext\r\n") << true << false;
        QTest::newRow("bom") << QByteArray("\xEF\xBB\xBF# Title\n") << false << true;
        QTest::newRow("no final newline") << QByteArray("text") << false << false;
    }

    void textFileRoundTrip()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(bool, crlf);
        QFETCH(bool, bom);

        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("file.md"));
        QFile out(path);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(bytes);
        out.close();

        QString error;
        auto file = TextFile::read(path, &error);
        QVERIFY2(file, qPrintable(error));
        QCOMPARE(file->crlf, crlf);
        QCOMPARE(file->bom, bom);
        QVERIFY(!file->text.contains(QLatin1Char('\r')));

        QVERIFY2(file->write(path, &error), qPrintable(error));
        QFile in(path);
        QVERIFY(in.open(QIODevice::ReadOnly));
        QCOMPARE(in.readAll(), bytes);
    }

    void textFileRefusesInvalidUtf8()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("latin1.md"));
        QFile out(path);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write("caf\xE9\n");
        out.close();

        QString error;
        QVERIFY(!TextFile::read(path, &error));
        QVERIFY(!error.isEmpty());
    }

    void gfmStaysText()
    {
        const QString html = markdown::toHtml(QStringLiteral("| a | b |\n|---|---|\n| 1 | 2 |\n\n- [ ] task\n"));
        QVERIFY(!html.contains(QLatin1String("<table")));
        QVERIFY(!html.contains(QLatin1String("<input")));
        QVERIFY(html.contains(QLatin1String("<li>[ ] task</li>")));
    }

    void exportHasNoPreviewMarkup()
    {
        const QString html = markdown::toHtml(QStringLiteral("# Title\n\ntext\n"));
        QCOMPARE(html, QStringLiteral("<h1>Title</h1>\n<p>text</p>\n"));
    }

    void previewAnchors()
    {
        QList<int> lines;
        const QString html = markdown::toPreviewHtml(
            QStringLiteral("# Title\n\ntext\n\n- item\n\n```\ncode\n```\n"), &lines);
        QCOMPARE(lines, (QList<int>{1, 3, 5, 7}));
        QVERIFY(!html.contains(QLatin1String("data-sourcepos")));
        QVERIFY(html.contains(QLatin1String("<p><a name=\"L3\"></a>text</p>")));
        QVERIFY(html.contains(QLatin1String("code</code></pre>"))); // no trailing blank line
    }

    // Code → preview: the preview opens at the nearest block at or above the line.
    // Preview → code: after the user scrolls, the block at the top of the preview
    // lands at the top of the editor.
    void syncViews()
    {
        const QString source = readFixture(QStringLiteral("sync.md"));
        QVERIFY(!source.isEmpty());
        QList<int> anchors;
        markdown::toPreviewHtml(source, &anchors);

        Editor editor;
        Preview preview;
        for (QWidget *view : {static_cast<QWidget *>(&editor), static_cast<QWidget *>(&preview)}) {
            view->resize(900, 700);
            view->show();
        }
        editor.setPlainText(source);
        preview.render(source, QUrl::fromLocalFile(fixture({})));
        QCoreApplication::processEvents();

        const int lines = editor.document()->blockCount();
        for (int line = 1; line <= lines; ++line) {
            preview.scrollToLine(line);
            QCoreApplication::processEvents();
            auto it = std::upper_bound(anchors.cbegin(), anchors.cend(), line);
            const int expected = it == anchors.cbegin() ? 1 : *std::prev(it);
            QScrollBar *bar = preview.verticalScrollBar();
            // Near the end the preview cannot bring the block to the top.
            if (bar->value() != bar->maximum())
                QVERIFY2(preview.topLine() == expected,
                         qPrintable(QStringLiteral("line %1: top L%2, expected L%3")
                                        .arg(line).arg(preview.topLine()).arg(expected)));
        }

        for (int line = 1; line <= lines; line += 10) {
            preview.scrollToLine(line);
            preview.verticalScrollBar()->triggerAction(QAbstractSlider::SliderPageStepAdd);
            QCoreApplication::processEvents();
            const int top = preview.topLine();
            editor.scrollToLine(top);
            QScrollBar *bar = editor.verticalScrollBar();
            if (bar->value() != bar->maximum())
                QCOMPARE(bar->value() + 1, top);
        }
    }

    // Switching to the preview and back without scrolling must not move anything,
    // even where the preview cannot scroll the block to the top.
    void roundTripKeepsPosition()
    {
        MainWindow window;
        window.resize(900, 700);
        window.openFromCommandLine(fixture(QStringLiteral("sync.md")));
        window.show();
        QCoreApplication::processEvents();

        auto *editor = window.findChild<QPlainTextEdit *>();
        QAction *toggle = previewAction(window);
        QVERIFY(editor && toggle);

        for (int line : {1, 20, 60, 110, 140, 149}) {
            editor->setTextCursor(QTextCursor(editor->document()->findBlockByNumber(line - 1)));
            editor->ensureCursorVisible();
            const int scroll = editor->verticalScrollBar()->value();
            toggle->trigger();
            QCoreApplication::processEvents();
            QVERIFY(toggle->isChecked());
            toggle->trigger();
            QCoreApplication::processEvents();
            QVERIFY(!toggle->isChecked());
            QCOMPARE(editor->textCursor().blockNumber() + 1, line);
            QCOMPARE(editor->verticalScrollBar()->value(), scroll);
        }
    }

    // On a Russian layout the "/" key types "." — Ctrl+/ must still switch modes,
    // while Ctrl+. on the actual period key must not. The key is matched by its
    // xkb keycode, which only Linux reports. The numbers are put into the events
    // as they are: this checks the matching, not what a keyboard really sends.
    void previewShortcutOnRussianLayout()
    {
        MainWindow window;
        window.show();
        auto *editor = window.findChild<QPlainTextEdit *>();
        QAction *toggle = previewAction(window);
        QVERIFY(editor && toggle);

        const auto press = [&](quint32 keycode) {
            QKeyEvent event(QEvent::KeyPress, Qt::Key_Period, Qt::ControlModifier, keycode, 0, 0,
                            QStringLiteral("."));
            QApplication::sendEvent(editor, &event);
        };
        press(60); // the period key
        QVERIFY(!toggle->isChecked());
#ifdef Q_OS_LINUX
        press(61); // the slash key
        QVERIFY(toggle->isChecked());
#else
        press(61); // no xkb keycode here: another key, which must not switch modes
        QVERIFY(!toggle->isChecked());
#endif
    }

    void formatInline_data()
    {
        QTest::addColumn<QString>("marker");
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::newRow("wrap") << u"**"_s << u"a ⟨word⟩ b"_s << u"a **⟨word⟩** b"_s;
        QTest::newRow("unwrap outside") << u"**"_s << u"a **⟨word⟩** b"_s << u"a ⟨word⟩ b"_s;
        QTest::newRow("unwrap inside") << u"**"_s << u"a ⟨**word**⟩ b"_s << u"a ⟨word⟩ b"_s;
        QTest::newRow("spaces stay out") << u"*"_s << u"a⟨ word ⟩b"_s << u"a *⟨word⟩* b"_s;
        QTest::newRow("empty pair") << u"`"_s << u"a |"_s << u"a `|`"_s;
        QTest::newRow("remove empty pair") << u"`"_s << u"a `|`"_s << u"a |"_s;
        QTest::newRow("italic inside bold") << u"*"_s << u"**⟨word⟩**"_s << u"***⟨word⟩***"_s;
        QTest::newRow("italic off bold") << u"*"_s << u"***⟨word⟩***"_s << u"**⟨word⟩**"_s;
        QTest::newRow("bold off bold italic") << u"**"_s << u"***⟨word⟩***"_s << u"*⟨word⟩*"_s;
        QTest::newRow("step out of bold") << u"**"_s << u"**word|**"_s << u"**word**|"_s;
        QTest::newRow("step out of italic") << u"*"_s << u"a *word|* b"_s << u"a *word*| b"_s;
        QTest::newRow("step out of code") << u"`"_s << u"`word|`"_s << u"`word`|"_s;
        QTest::newRow("italic out of bold italic") << u"*"_s << u"***word|***"_s << u"***word*|**"_s;
        QTest::newRow("bold out of bold italic") << u"**"_s << u"***word|***"_s << u"***word**|*"_s;
        QTest::newRow("no step over an opening marker") << u"**"_s << u"a |**b**"_s << u"a **|****b**"_s;
        QTest::newRow("no step into bold") << u"**"_s << u"foo|**bar**"_s << u"foo**|****bar**"_s;
        QTest::newRow("no step into italic") << u"*"_s << u"foo|*bar*"_s << u"foo*|**bar*"_s;
        QTest::newRow("no step into code") << u"`"_s << u"`a` b|`c`"_s << u"`a` b`|``c`"_s;
        QTest::newRow("step out past a bullet") << u"*"_s << u"* foo *bar|*"_s << u"* foo *bar*|"_s;
        QTest::newRow("step out on the next line") << u"**"_s << u"**foo\nbar|**"_s << u"**foo\nbar**|"_s;
        QTest::newRow("no step over an escaped span") << u"*"_s << u"a \\*b|*"_s << u"a \\*b*|**"_s;
        QTest::newRow("no step over a span in code") << u"*"_s << u"`*a` b|*"_s << u"`*a` b*|**"_s;
        QTest::newRow("step out past code") << u"*"_s << u"*a `*` b|*"_s << u"*a `*` b*|"_s;
        QTest::newRow("step out of code with a backslash") << u"`"_s << u"`a\\|`"_s << u"`a\\`|"_s;
        QTest::newRow("no step past a paragraph") << u"**"_s << u"**a\n\nb|**c**"_s << u"**a\n\nb**|****c**"_s;
    }

    void formatInline()
    {
        QFETCH(QString, marker);
        QFETCH(QString, before);
        QFETCH(QString, after);
        QCOMPARE(edited(before, [&](QTextCursor &c) { formatting::toggleInline(c, marker); }), after);
    }

    void formatLink()
    {
        const auto link = [](QTextCursor &c) { formatting::insertLink(c); };
        QCOMPARE(edited(u"see ⟨docs⟩"_s, link), u"see [docs](|)"_s);
        QCOMPARE(edited(u"see ⟨https://commonmark.org⟩"_s, link), u"see [|](https://commonmark.org)"_s);
        QCOMPARE(edited(u"see |"_s, link), u"see [](|)"_s);
    }

    void formatHeading()
    {
        const auto heading = [](int level) {
            return [level](QTextCursor &c) { formatting::setHeading(c, level); };
        };
        QCOMPARE(edited(u"Ti|tle"_s, heading(2)), u"## Ti|tle"_s);
        QCOMPARE(edited(u"### Ti|tle"_s, heading(1)), u"# Ti|tle"_s);
        QCOMPARE(edited(u"## Ti|tle"_s, heading(2)), u"Ti|tle"_s);
        QCOMPARE(edited(u"## Ti|tle"_s, heading(0)), u"Ti|tle"_s);
        QCOMPARE(edited(u"|"_s, heading(1)), u"# |"_s);
        QCOMPARE(edited(u"⟨a\n\nb⟩"_s, heading(3)), u"### ⟨a\n\n### b⟩"_s);
        QCOMPARE(edited(u"#hashtag|"_s, heading(1)), u"# #hashtag|"_s);
    }

    void formatLinePrefix()
    {
        using formatting::LinePrefix;
        const auto prefix = [](LinePrefix p) {
            return [p](QTextCursor &c) { formatting::toggleLinePrefix(c, p); };
        };
        QCOMPARE(edited(u"⟨a\nb⟩"_s, prefix(LinePrefix::Quote)), u"> ⟨a\n> b⟩"_s);
        QCOMPARE(edited(u"⟨a\n\nb⟩"_s, prefix(LinePrefix::Quote)), u"> ⟨a\n>\n> b⟩"_s);
        QCOMPARE(edited(u"⟨> a\n>\n> b⟩"_s, prefix(LinePrefix::Quote)), u"⟨a\n\nb⟩"_s);
        QCOMPARE(edited(u"⟨a\nb⟩"_s, prefix(LinePrefix::Bullet)), u"- ⟨a\n- b⟩"_s);
        QCOMPARE(edited(u"⟨- a\n- b⟩"_s, prefix(LinePrefix::Bullet)), u"⟨a\nb⟩"_s);
        QCOMPARE(edited(u"⟨- a\n  - b⟩"_s, prefix(LinePrefix::Numbered)), u"1. ⟨a\n  2. b⟩"_s);
        QCOMPARE(edited(u"⟨1. a\n2. b⟩"_s, prefix(LinePrefix::Numbered)), u"⟨a\nb⟩"_s);
        // The selection ends at the start of u"c"_s, so u"c"_s is not touched.
        QCOMPARE(edited(u"⟨a\nb\n⟩c"_s, prefix(LinePrefix::Bullet)), u"- ⟨a\n- b\n⟩c"_s);
        QCOMPARE(edited(u"---|"_s, prefix(LinePrefix::Bullet)), u"- ---|"_s);
    }

    void formatCodeBlock()
    {
        const auto block = [](QTextCursor &c) { formatting::wrapCodeBlock(c); };
        QCOMPARE(edited(u"a\nx = |1\nb"_s, block), u"a\n```\nx = |1\n```\nb"_s);
        QCOMPARE(edited(u"⟨x\ny⟩"_s, block), u"```\n⟨x\ny⟩\n```"_s);
        QCOMPARE(edited(u"|"_s, block), u"```\n|\n```"_s);
    }

    void formatIsOneUndoStep()
    {
        QTextDocument doc(QStringLiteral("a\nb\nc"));
        QTextCursor cursor(&doc);
        cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        formatting::toggleLinePrefix(cursor, formatting::LinePrefix::Numbered);
        QCOMPARE(doc.toPlainText(), QStringLiteral("1. a\n2. b\n3. c"));
        doc.undo();
        QCOMPARE(doc.toPlainText(), QStringLiteral("a\nb\nc"));
    }

    // Format shortcuts reach the editor and are off in the preview.
    void formatShortcuts()
    {
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto *editor = window.findChild<QPlainTextEdit *>();
        editor->setFocus();
        editor->setPlainText(QStringLiteral("word"));
        editor->selectAll();
        QTest::keyClick(editor, Qt::Key_B, Qt::ControlModifier);
        QCOMPARE(editor->toPlainText(), QStringLiteral("**word**"));
        QTest::keyClick(editor, Qt::Key_1, Qt::ControlModifier);
        QCOMPARE(editor->toPlainText(), QStringLiteral("# **word**"));
        QTest::keyClick(editor, Qt::Key_K, Qt::ControlModifier);
        QCOMPARE(editor->toPlainText(), QStringLiteral("# **[word]()**"));

        previewAction(window)->trigger();
        QTest::keyClick(window.focusWidget() ? window.focusWidget() : &window, Qt::Key_0, Qt::ControlModifier);
        QCOMPARE(editor->toPlainText(), QStringLiteral("# **[word]()**"));
    }

    void findAndReplace()
    {
        QWidget window;
        auto *layout = new QVBoxLayout(&window);
        auto *editor = new QPlainTextEdit(u"one two one ONE"_s);
        auto *bar = new FindBar;
        layout->addWidget(editor);
        layout->addWidget(bar);
        bar->setView(editor);
        window.show();

        auto *find = bar->findChild<QLineEdit *>(u"find"_s);
        auto *replace = bar->findChild<QLineEdit *>(u"replace"_s);
        auto *count = bar->findChild<QLabel *>(u"count"_s);
        const auto selection = [&] {
            return std::pair(editor->textCursor().selectionStart(), editor->textCursor().selectionEnd());
        };

        bar->showReplace();
        QTest::keyClicks(find, u"one"_s);
        QCOMPARE(selection(), std::pair(0, 3));
        QCOMPARE(count->text(), u"1 of 3"_s);
        QTest::keyClick(find, Qt::Key_Return);
        QCOMPARE(selection(), std::pair(8, 11));
        QTest::keyClick(find, Qt::Key_Return);
        QCOMPARE(selection(), std::pair(12, 15));
        QTest::keyClick(find, Qt::Key_Return); // round the end
        QCOMPARE(selection(), std::pair(0, 3));
        QTest::keyClick(find, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(selection(), std::pair(12, 15));

        bar->findChild<QToolButton *>(u"matchCase"_s)->setChecked(true);
        QCOMPARE(count->text(), u"1 of 2"_s);

        QTest::keyClicks(replace, u"1"_s);
        QTest::keyClick(replace, Qt::Key_Return); // replaces the current match, finds the next
        QCOMPARE(editor->toPlainText(), u"1 two one ONE"_s);
        QCOMPARE(selection(), std::pair(6, 9));
        for (QPushButton *button : bar->findChildren<QPushButton *>()) {
            if (button->text() == u"All"_s)
                button->click();
        }
        QCOMPARE(editor->toPlainText(), u"1 two 1 ONE"_s);
        editor->undo(); // "All" is one step
        QCOMPARE(editor->toPlainText(), u"1 two one ONE"_s);
    }

    // Escape closes the bar from the bar and from the text, and the text gets
    // the focus back. There is nothing to replace in the preview.
    void findBarInWindow()
    {
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto *editor = window.findChild<QPlainTextEdit *>();
        auto *bar = window.findChild<FindBar *>();
        auto *find = bar->findChild<QLineEdit *>(u"find"_s);
        auto *replace = bar->findChild<QLineEdit *>(u"replace"_s);
        editor->setFocus();

        QTest::keyClick(editor, Qt::Key_F, Qt::ControlModifier);
        QVERIFY(bar->isVisible());
        QVERIFY(find->hasFocus());
        QVERIFY(!replace->isVisible());
        QTest::keyClick(find, Qt::Key_Escape);
        QVERIFY(!bar->isVisible());
        QVERIFY(editor->hasFocus());

        QTest::keyClick(editor, Qt::Key_H, Qt::ControlModifier);
        QVERIFY(replace->isVisible());
        editor->setFocus();
        QTest::keyClick(editor, Qt::Key_Escape);
        QVERIFY(!bar->isVisible());

        previewAction(window)->trigger();
        QTest::keyClick(window.focusWidget(), Qt::Key_H, Qt::ControlModifier);
        QVERIFY(!bar->isVisible());
        QTest::keyClick(window.focusWidget(), Qt::Key_F, Qt::ControlModifier);
        QVERIFY(bar->isVisible());
        QVERIFY(!replace->isVisible());
    }

    void continueBlock_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::newRow("bullet") << u"- one|"_s << u"- one\n- |"_s;
        QTest::newRow("star, wide spacing") << u"*   one|"_s << u"*   one\n*   |"_s;
        QTest::newRow("numbered") << u"9. nine|"_s << u"9. nine\n10. |"_s;
        QTest::newRow("paren") << u"1) one|"_s << u"1) one\n2) |"_s;
        QTest::newRow("nested") << u"- a\n  - b|"_s << u"- a\n  - b\n  - |"_s;
        QTest::newRow("quote") << u"> text|"_s << u"> text\n> |"_s;
        QTest::newRow("list in quote") << u"> - a|"_s << u"> - a\n> - |"_s;
        QTest::newRow("splits the item") << u"- one| two"_s << u"- one\n- | two"_s;
        QTest::newRow("empty item ends list") << u"- a\n- |"_s << u"- a\n|"_s;
        QTest::newRow("empty item in quote") << u"> - a\n> - |"_s << u"> - a\n> |"_s;
        QTest::newRow("empty quote line ends quote") << u"> a\n> |"_s << u"> a\n|"_s;
    }

    void continueBlock()
    {
        QFETCH(QString, before);
        QFETCH(QString, after);
        QCOMPARE(edited(before, [](QTextCursor &c) { QVERIFY(editing::continueBlock(c)); }), after);
    }

    void continueBlockDoesNotApply()
    {
        for (const QString &text : {u"plain|"_s, u"-| a"_s, u"---|"_s, u"**bold**|"_s}) {
            QTextDocument doc(QString(text).remove(u'|'));
            QTextCursor cursor(&doc);
            cursor.setPosition(text.indexOf(u'|'));
            QVERIFY2(!editing::continueBlock(cursor), qPrintable(text));
        }
    }

    void indentListItems_data()
    {
        QTest::addColumn<bool>("outdent");
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::newRow("nest under bullet") << false << u"- a\n- b|"_s << u"- a\n  - b|"_s;
        QTest::newRow("nest under number") << false << u"1. a\n2. b|"_s << u"1. a\n   2. b|"_s;
        QTest::newRow("across a blank line") << false << u"- a\n\n- b|"_s << u"- a\n\n  - b|"_s;
        QTest::newRow("first item stays") << false << u"- a|\n- b"_s << u"- a|\n- b"_s;
        QTest::newRow("already nested stays") << false << u"- a\n  - b\n  - |c"_s << u"- a\n  - b\n    - |c"_s;
        QTest::newRow("in quote") << false << u"> - a\n> - b|"_s << u"> - a\n>   - b|"_s;
        QTest::newRow("outdent") << true << u"- a\n  - b|"_s << u"- a\n- b|"_s;
        QTest::newRow("outdent to parent") << true << u"1. a\n   - b\n     - c|"_s << u"1. a\n   - b\n   - c|"_s;
        QTest::newRow("outdent top") << true << u"- a|"_s << u"- a|"_s;
        QTest::newRow("selection") << false << u"- a\n⟨- b\n- c⟩"_s << u"- a\n  ⟨- b\n  - c⟩"_s;
    }

    void indentListItems()
    {
        QFETCH(bool, outdent);
        QFETCH(QString, before);
        QFETCH(QString, after);
        QCOMPARE(edited(before, [&](QTextCursor &c) { QVERIFY(editing::indentListItems(c, outdent)); }), after);
    }

    void linkSelection()
    {
        const auto paste = [](const QString &text) {
            return [text](QTextCursor &c) { editing::linkSelection(c, text); };
        };
        QCOMPARE(edited(u"see ⟨docs⟩"_s, paste(u"https://commonmark.org "_s)), u"see [docs](https://commonmark.org)|"_s);
        QCOMPARE(edited(u"see ⟨docs⟩"_s, paste(u"plain text"_s)), u"see ⟨docs⟩"_s);
        QCOMPARE(edited(u"see |"_s, paste(u"https://commonmark.org"_s)), u"see |"_s);
    }

    // Typing goes through the editor: Enter, Tab, Shift+Tab, Shift+Enter, paste.
    void editorKeys()
    {
        Editor editor;
        editor.show();
        editor.setFocus();
        QTest::keyClicks(&editor, u"- a"_s);
        QTest::keyClick(&editor, Qt::Key_Return);
        QTest::keyClicks(&editor, u"b"_s);
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.text(), u"- a\n  - b"_s);
        QTest::keyClick(&editor, Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(editor.text(), u"- a\n- b"_s);
        QTest::keyClick(&editor, Qt::Key_Return, Qt::ShiftModifier);
        QTest::keyClick(&editor, Qt::Key_Tab); // not a list item: a tab as usual
        QCOMPARE(editor.text(), u"- a\n- b\n\t"_s);
        editor.undo();
        editor.undo();
        QCOMPARE(editor.text(), u"- a\n- b"_s);

        editor.moveCursor(QTextCursor::End);
        editor.moveCursor(QTextCursor::Left, QTextCursor::KeepAnchor);
        QApplication::clipboard()->setText(u"https://example.org"_s);
        editor.paste();
        QCOMPARE(editor.text(), u"- a\n- [b](https://example.org)"_s);
    }

    // Items that belong together sit together, so the separators split groups
    // of meaning.
    void menuGroups()
    {
        MainWindow window;
        const auto texts = [&](const QString &title) {
            QStringList texts;
            for (QAction *menu : window.menuBar()->actions()) {
                if (menu->text() != title)
                    continue;
                for (QAction *action : menu->menu()->actions())
                    texts << (action->isSeparator() ? u"-"_s : action->text());
            }
            return texts;
        };
        QCOMPARE(texts(u"&Edit"_s),
                 (QStringList{u"&Undo"_s, u"&Redo"_s, u"-"_s, u"Cu&t"_s, u"&Copy"_s, u"Copy as &HTML"_s, u"&Paste"_s,
                              u"-"_s, u"Select &All"_s, u"-"_s, u"&Find…"_s, u"Find &Next"_s, u"Find Pre&vious"_s,
                              u"R&eplace…"_s}));
        QCOMPARE(texts(u"&View"_s),
                 (QStringList{u"&Preview"_s, u"-"_s, u"Zoom &In"_s, u"Zoom &Out"_s, u"&Reset Zoom"_s, u"-"_s,
                              u"&Status Bar"_s, u"&Full Screen"_s}));
    }

    void editorContextMenu()
    {
        MainWindow window;
        window.show();
        auto *editor = window.findChild<QPlainTextEdit *>();
        editor->setPlainText(u"word and more words"_s);
        QTextCursor cursor(editor->document());
        cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, 4);
        editor->setTextCursor(cursor);

        // Right-clicks at a point of the text and runs check() on the open menu.
        const auto rightClick = [&](int position, const std::function<void(QMenu *)> &check) {
            QTextCursor at(editor->document());
            at.setPosition(position);
            const QPoint pos = editor->cursorRect(at).center();
            bool opened = false;
            QTimer::singleShot(0, editor, [&] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                opened = menu;
                if (menu) {
                    check(menu);
                    menu->close();
                }
            });
            QContextMenuEvent event(QContextMenuEvent::Mouse, pos, editor->viewport()->mapToGlobal(pos));
            QApplication::sendEvent(editor->viewport(), &event);
            QVERIFY(opened);
        };

        // The formats and editing, the same menu whatever is selected.
        const auto texts = [](QMenu *menu) {
            QStringList texts;
            for (QAction *action : menu->actions())
                texts << (action->isSeparator() ? u"-"_s : action->text());
            return texts;
        };
        const QStringList items = {u"&Bold"_s, u"&Italic"_s, u"&Code"_s, u"&Link"_s, u"-"_s,
                                   u"&Heading"_s, u"&Quote"_s, u"&List"_s, u"Code &Block"_s, u"-"_s,
                                   u"&Undo"_s, u"&Redo"_s, u"-"_s, u"Cu&t"_s, u"&Copy"_s, u"&Paste"_s, u"-"_s,
                                   u"Select &All"_s};

        // Inside the selection of a word: the selection stays.
        rightClick(2, [&](QMenu *menu) {
            QCOMPARE(editor->textCursor().selectedText(), u"word"_s);
            QCOMPARE(texts(menu), items);
            menu->actions()[0]->trigger();
        });
        QCOMPARE(editor->toPlainText(), u"**word** and more words"_s);

        // Outside it: the cursor moves to the click.
        rightClick(15, [&](QMenu *menu) {
            QVERIFY(!editor->textCursor().hasSelection());
            QCOMPARE(editor->textCursor().position(), 15);
            QCOMPARE(texts(menu), items);
            QCOMPARE(menu->actions()[5]->menu()->actions().size(), 8); // six levels, a line, normal text
            QCOMPARE(texts(menu->actions()[7]->menu()), (QStringList{u"B&ulleted List"_s, u"&Numbered List"_s}));
        });

        // The Format menu of the menu bar is in the same order.
        const QList<QAction *> bar = window.menuBar()->actions();
        const auto format = std::find_if(bar.begin(), bar.end(),
                                         [](QAction *action) { return action->text() == u"F&ormat"_s; });
        QVERIFY(format != bar.end());
        QCOMPARE(texts((*format)->menu()), items.mid(0, 9));
    }

    // Non-breaking spaces and U+2028 must survive a save.
    void saveKeepsText()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"file.md"_s);
        const QByteArray bytes = "a\xC2\xA0" "b\xE2\x80\xA8" "c\n";
        QFile out(path);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(bytes);
        out.close();

        MainWindow window;
        window.openFromCommandLine(path);
        auto *editor = window.findChild<QPlainTextEdit *>();
        editor->moveCursor(QTextCursor::End);
        editor->insertPlainText(u"d"_s);
        editor->undo(); // modified, same text
        editor->document()->setModified(true);
        for (QAction *action : window.menuBar()->findChildren<QAction *>()) {
            if (action->shortcut() == QKeySequence::Save)
                action->trigger();
        }
        QFile in(path);
        QVERIFY(in.open(QIODevice::ReadOnly));
        QCOMPARE(in.readAll(), bytes);
    }

    void highlighterLines()
    {
        using Kind = Highlighter::Kind;
        const QList<Highlighter::Line> lines = Highlighter::parse(
            u"# a\n```\n# b\n```\ntext\n===\n\n    # c\n> - item\n>   more\n---"_s);
        const QList<Kind> kinds{Kind::Heading, Kind::Fence, Kind::Code, Kind::Fence, Kind::Heading,
                                Kind::HeadingUnderline, Kind::Text, Kind::Code, Kind::Text, Kind::Text,
                                Kind::Break};
        QCOMPARE(lines.size(), kinds.size());
        for (qsizetype i = 0; i < kinds.size(); ++i)
            QVERIFY2(lines[i].kind == kinds[i], qPrintable(QString::number(i)));
        QCOMPARE(lines[8].quoteDepth, 1);
        QCOMPARE(lines[8].marker, 2);
        QCOMPARE(lines[9].marker, -1);
        // An unclosed fence runs to the end.
        QVERIFY(Highlighter::parse(u"```\n# a"_s).at(1).kind == Kind::Code);
        // cmark ends a setext heading on the next line even when that line
        // is another block.
        const QList<Highlighter::Line> setext = Highlighter::parse(u"a\nb\n===\n# c"_s);
        QVERIFY(setext[1].kind == Kind::Heading);
        QVERIFY(setext[2].kind == Kind::HeadingUnderline);
        QVERIFY(setext[3].kind == Kind::Heading);
        // In a list item the underline is indented like the item's text.
        const QList<Highlighter::Line> item = Highlighter::parse(u"10. Title\n    =====\n- x\n  - Sub\n    ---"_s);
        QVERIFY(item[1].kind == Kind::HeadingUnderline);
        QVERIFY(item[4].kind == Kind::HeadingUnderline);
        QVERIFY(Highlighter::parse(u"> a\n> ==="_s).at(1).kind == Kind::HeadingUnderline);
        // An indented === is part of the text, and a second one is a paragraph.
        const QList<Highlighter::Line> lazy = Highlighter::parse(u"a\n    ===\nb\n===\n===\n"_s);
        QVERIFY(lazy[1].kind == Kind::Heading);
        QVERIFY(lazy[3].kind == Kind::HeadingUnderline);
        QVERIFY(lazy[4].kind == Kind::Text);
        // The underline counts from the container, not from the heading's own indent.
        const QList<Highlighter::Line> indented = Highlighter::parse(u"   a\n     ===\n===\nz"_s);
        QVERIFY(indented[1].kind == Kind::Heading);
        QVERIFY(indented[2].kind == Kind::HeadingUnderline);
    }

    void highlighterStyles()
    {
        Editor editor;
        editor.setPlainText(u"## Title ##\nSome **bold**, *it*, `**code**`, [link](url) and <ab:c>.\n> quote"_s);
        QTextBlock block = editor.document()->firstBlock();
        QCOMPARE(dimmed(editor, block), u"## ##"_s);
        block = block.next();
        QCOMPARE(dimmed(editor, block), u"******``[](url)<>"_s);
        QCOMPARE(dimmed(editor, block.next()), u"> "_s);

        // Only markup is styled: the text keeps the plain look of the source.
        for (QTextBlock b = editor.document()->firstBlock(); b.isValid(); b = b.next()) {
            QCOMPARE(styled(b, [](const QTextCharFormat &f) {
                         return f.fontWeight() > QFont::Normal || f.fontItalic()
                             || f.hasProperty(QTextFormat::BackgroundBrush);
                     }),
                     QString());
        }
    }

    // Opening a fence restyles every line below; closing it restores them.
    void highlighterFollowsEdits()
    {
        Editor editor;
        editor.setPlainText(u"one\n# two\n# three"_s);
        QTextDocument *doc = editor.document();
        QCOMPARE(dimmed(editor, doc->lastBlock()), u"#"_s);

        QTextCursor cursor(doc);
        cursor.insertText(u"```\n"_s);
        QCOMPARE(dimmed(editor, doc->findBlockByNumber(2)), QString());
        QCOMPARE(dimmed(editor, doc->lastBlock()), QString());

        editor.undo();
        QCOMPARE(dimmed(editor, doc->lastBlock()), u"#"_s);

        // A line of === under text is a setext underline, not text.
        cursor.setPosition(3);
        cursor.insertText(u"\n==="_s);
        QCOMPARE(dimmed(editor, doc->findBlockByNumber(1)), u"==="_s);

        editor.setPlainText(u"10. Title\n    ====="_s);
        QCOMPARE(dimmed(editor, doc->lastBlock()), u"    ====="_s);
    }

    void backupLifecycle()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(u"notes.md"_s);
        {
            Backup backup(path);
            QVERIFY(!backup.exists());
            backup.write(u"changes"_s);
            Backup otherWindow(path);
            QVERIFY(!otherWindow.exists()); // held by a running window
            otherWindow.write(u"lost"_s);
        } // a crash leaves the backup without its lock
        {
            Backup backup(path);
            QVERIFY(backup.exists());
            QCOMPARE(backup.text(), u"changes"_s);
            QVERIFY(backup.time().isValid());
            backup.remove();
            QVERIFY(!backup.exists());
        }
        QVERIFY(!Backup(path).exists());
    }

    void backupUntitled()
    {
        QVERIFY(!Backup::takeUntitled());
        Backup(QString()).write(u"untitled"_s);
        auto backup = Backup::takeUntitled();
        QVERIFY(backup);
        QCOMPARE(backup->text(), u"untitled"_s);
        QVERIFY(!Backup::takeUntitled()); // taken
        backup->remove();
        backup.reset();
        QVERIFY(!Backup::takeUntitled());
    }

    // The window backs up unsaved changes and removes the backup on save.
    void windowBackups()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"file.md"_s);
        writeFile(path, "text\n");
        const auto backups = [] { return QDir(Backup::directory()).entryList({u"*.md"_s}, QDir::Files); };

        MainWindow window;
        window.openFromCommandLine(path);
        window.findChild<QTimer *>(u"backupTimer"_s)->setInterval(0);
        auto *editor = window.findChild<QPlainTextEdit *>();
        editor->insertPlainText(u"more "_s);
        QTRY_COMPARE(backups().size(), 1);
        QCOMPARE(Backup(path).exists(), false); // the window holds it

        editor->undo();
        QTRY_COMPARE(backups().size(), 0); // back to the saved text

        editor->insertPlainText(u"more "_s);
        QTRY_COMPARE(backups().size(), 1);
        for (QAction *action : window.menuBar()->findChildren<QAction *>()) {
            if (action->shortcut() == QKeySequence::Save)
                action->trigger();
        }
        QCOMPARE(backups().size(), 0);
    }

    void windowRecovery()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"file.md"_s);
        writeFile(path, "text\n");
        Backup(path).write(u"text\nrecovered\n"_s);

        MainWindow window;
        window.openFromCommandLine(path);
        auto *editor = window.findChild<QPlainTextEdit *>();
        QCOMPARE(editor->toPlainText(), u"text\n"_s);
        clickBanner(window, u"Restore"_s);
        QCOMPARE(editor->toPlainText(), u"text\nrecovered\n"_s);
        QVERIFY(editor->document()->isModified());
        editor->undo();
        QCOMPARE(editor->toPlainText(), u"text\n"_s);

        // A backup equal to the file is not offered.
        Backup(path).remove();
        MainWindow other;
        Backup(path).write(u"text\n"_s);
        other.openFromCommandLine(path);
        QVERIFY(other.findChild<Banner *>()->isHidden());
        QVERIFY(!Backup(path).exists());

        // Deleting the backup.
        Backup(path).write(u"other\n"_s);
        MainWindow third;
        third.openFromCommandLine(path);
        clickBanner(third, u"Delete"_s);
        QCOMPARE(third.findChild<QPlainTextEdit *>()->toPlainText(), u"text\n"_s);
        QVERIFY(!Backup(path).exists());
    }

    void untitledRecovery()
    {
        Backup(QString()).write(u"lost text"_s);
        MainWindow window;
        window.recoverUntitled();
        clickBanner(window, u"Restore"_s);
        QCOMPARE(window.findChild<QPlainTextEdit *>()->toPlainText(), u"lost text"_s);
        window.findChild<QPlainTextEdit *>()->document()->setModified(false); // removes the backup
        QVERIFY(!Backup::takeUntitled());
    }

    void fileChangedOnDisk()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"file.md"_s);
        writeFile(path, "one\n");

        MainWindow window;
        window.openFromCommandLine(path);
        auto *banner = window.findChild<Banner *>();
        auto *editor = window.findChild<QPlainTextEdit *>();

        // Our own save and a touch without changes do not count.
        editor->insertPlainText(u"zero "_s);
        for (QAction *action : window.menuBar()->findChildren<QAction *>()) {
            if (action->shortcut() == QKeySequence::Save)
                action->trigger();
        }
        writeFile(path, "zero one\n");
        QTest::qWait(500);
        QVERIFY(banner->isHidden());

        writeFile(path, "two\n");
        QTRY_VERIFY(!banner->isHidden());
        clickBanner(window, u"Reload"_s);
        QCOMPARE(editor->toPlainText(), u"two\n"_s);
        QVERIFY(!editor->document()->isModified());
        editor->undo();
        QCOMPARE(editor->toPlainText(), u"zero one\n"_s);

        // Replaced by a rename, as many editors save.
        writeFile(dir.filePath(u"new.md"_s), "three\n");
        QFile::remove(path);
        QFile::rename(dir.filePath(u"new.md"_s), path);
        QTRY_VERIFY(!banner->isHidden());
        QCOMPARE(banner->text(), u"The file has changed on disk."_s);
        clickBanner(window, u"Ignore"_s);
        QTest::qWait(500);
        QVERIFY(banner->isHidden());

        QFile::remove(path);
        QTRY_VERIFY(!banner->isHidden());
        QVERIFY(banner->text().contains(u"deleted"_s));
    }

    void newFileFromCommandLine()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("notes.md"));
        MainWindow window;
        window.openFromCommandLine(path);
        QVERIFY(window.windowTitle().startsWith(QLatin1String("notes.md")));
        QVERIFY(!QFile::exists(path)); // created on the first save, not before
    }
};

QTEST_MAIN(Tests)
#include "tests.moc"

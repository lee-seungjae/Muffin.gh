#include "io/DocumentAssets.h"
#include <QDir>
#include <QImage>
#include "document/DocumentSession.h"
#include "io/FileController.h"
#include "../UnansweredDialogGuard.h"

#include <QApplication>
#include <QAbstractButton>
#include <QMessageBox>
#include <QTimer>
#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>

#include <cstdlib>

using namespace muffin;

namespace {

void require(bool condition, const QString& message) {
  if (!condition) {
    qCritical().noquote() << message;
    std::exit(1);
  }
}

void writeBytes(const QString& path, const QByteArray& bytes) {
  QFile file(path);
  require(file.open(QIODevice::WriteOnly), QStringLiteral("Could not create fixture"));
  require(file.write(bytes) == bytes.size(), QStringLiteral("Could not write fixture"));
}

QByteArray readBytes(const QString& path) {
  QFile file(path);
  require(file.open(QIODevice::ReadOnly), QStringLiteral("Could not read fixture"));
  return file.readAll();
}

void testUnusedImages() {
  QTemporaryDir temp;
  const QDir dir(temp.path());
  require(temp.isValid() && dir.mkpath("My Note.assets/sub") && dir.mkdir("Other.assets"), "Asset cleanup fixture");
  const auto doc = dir.filePath("My Note.md");
  const auto assets = QDir(dir.filePath("My Note.assets"));
  const auto first = QStringLiteral("![first](My%20Note.assets/한글%20사진.png)\n\n");
  const auto second = QStringLiteral("![second](<./My Note.assets/한글 사진.png>)\n\n");
  const auto rest = QStringLiteral("<img src=\"My%20Note.assets/zoom.png\" width=\"40\">\n\n"
                                   "![ref][photo]\n\n[photo]: My%20Note.assets/sub/ref.png\n\n"
                                   "[download](My%20Note.assets/link.png?size=2#view)\n");
  writeBytes(doc, (first + second + rest).toUtf8());
  QImage pixel(2, 2, QImage::Format_RGB32);
  pixel.fill(Qt::blue);
  for (const auto& name : QStringList{"한글 사진.png", "zoom.png", "sub/ref.png", "link.png", "sub/orphan.PNG"})
    require(pixel.save(assets.filePath(name), "PNG"), "Save image fixture");
  require(pixel.save(dir.filePath("Other.assets/orphan.png"), "PNG"), "Other note image");
  require(pixel.save(dir.filePath("orphan.png"), "PNG"), "Unrelated sibling image");
  writeBytes(assets.filePath("notes.txt"), "notes");
  writeBytes(assets.filePath("fake.png"), "not an image");
  const QStringList onlyOrphan{assets.filePath("sub/orphan.PNG")};
  require(DocumentAssets::unusedImages(doc, first + second + rest) == onlyOrphan, "Keep every referenced image");
  require(DocumentAssets::unusedImages(doc, second + rest) == onlyOrphan, "One remaining reference is enough");
  const auto removed = DocumentAssets::unusedImages(doc, rest);
  require(removed.size() == 2 && removed.contains(assets.filePath("한글 사진.png")) &&
              removed.contains(onlyOrphan.first()), "Last reference removed");
  require(DocumentAssets::unusedImages(doc, {}).size() == 5, "Empty note only cleans its own real images");
  require(assets.exists("sub/orphan.PNG"), "Planning must not move files");
}

void testDocumentAssets() {
  QTemporaryDir temp;
  const QDir dir(temp.path());
  require(temp.isValid() && dir.mkpath("README.assets/sub") && dir.mkdir("archive"), "Asset fixture");
  const auto original = dir.filePath("README.md");
  const auto copy = dir.filePath("archive/New note.md");
  const auto image = dir.filePath("README.assets/sub/image.png");
  const auto copied = dir.filePath("archive/New note.assets/sub/image.png");
  const auto text = QStringLiteral("![alt](README.assets/sub/image.png \"title\")\n\n"
                                   "<img src=\"README.assets/sub/image.png\" width=\"60\">\n\n"
                                   "`![](README.assets/code.png)`\n\n"
                                   "~~~md\n![](README.assets/example.png)\n~~~\n\n"
                                   "![](https://example.org/README.assets/sub/image.png)\n");
  writeBytes(original, text.toUtf8());
  writeBytes(image, "pixels");
  QString error;
  {
    DocumentAssets assets(original, copy);
    const auto after = assets.rewrite(text);
    require(after.count("New%20note.assets/sub/image.png") == 2 && after.contains("README.assets/code.png") &&
                after.contains("README.assets/example.png") && after.contains("https://example.org/README.assets/") &&
                after.contains("alt]") && after.contains("title") && after.contains("width="),
            QStringLiteral("Rewrite only local image destinations: ") + after);
    require(assets.prepare(true, &error), error);
    require(readBytes(image) == readBytes(copied), "Save As copies nested images");
  }
  require(!QFile::exists(copied) && QFile::exists(image), "Failed save rolls back only the copy");
  {
    DocumentAssets assets(original, copy);
    require(assets.prepare(true, &error), error);
    assets.commit();
  }
  DocumentAssets collision(original, copy);
  require(!collision.prepare(false, &error) && !collision.prepare(true, &error) &&
              readBytes(copied) == "pixels" && readBytes(image) == "pixels",
          "Do not merge with an existing folder");
  const auto renamed = dir.filePath("Guide.md");
  DocumentAssets rename(original, renamed);
  require(rename.prepare(false, &error), error);
  require(!QFile::exists(image) && dir.exists("Guide.assets/sub/image.png"), "Rename companion directory");
  require(rename.rollback() && QFile::exists(image), "Restore companion directory after failed rename");
  DocumentAssets move(original, dir.filePath("archive/README.md"));
  require(move.rewrite(text) == text && move.prepare(false, &error), "Moving preserves relative links");
  move.commit();
  require(dir.exists("archive/README.assets/sub/image.png") && !dir.exists("README.assets"), "Move entire folder");
}

void waitForParse(DocumentSession& session) {
  QElapsedTimer timer;
  timer.start();
  while (session.isAsyncParseInProgress() && timer.elapsed() < 5000) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    QThread::msleep(5);
  }
  require(!session.isAsyncParseInProgress(), QStringLiteral("Async parse timed out"));
}

void answerSavePrompt(QMessageBox::StandardButton choice) {
  QTimer::singleShot(0, [choice] {
    auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    require(box && box->button(choice), QStringLiteral("Expected save/discard prompt"));
    box->button(choice)->click();
  });
}

void testGithubScripts(const QString& path) {
  FileController controller;
  DocumentSession session;
  const QByteArray suffix = "\n\n~~strike~~ ==literal== `H~2~O x^2^`\n\n~~~\nx^2^\n~~~";
  const QByteArray source = "한글 H~2~O x^2^" + suffix;
  writeBytes(path, source);
  require(controller.open(session, nullptr, path), "Open script fixture");
  waitForParse(session);
  require(controller.save(session, nullptr) == SaveOutcome::Saved && readBytes(path) == source,
          "Disabled shorthand stays literal");
  auto options = session.parseOptions();
  options.enableSubscript = options.enableSuperscript = true;
  session.setParseOptions(options);
  waitForParse(session);
  const QByteArray expected = "한글 H<sub>2</sub>O x<sup>2</sup>" + suffix;
  for (int i = 0; i < 2; ++i) {
    require(controller.save(session, nullptr) == SaveOutcome::Saved && readBytes(path) == expected,
            "Save script HTML once without changing strikeout or code");
    require(session.markdownText().toString().toUtf8() == expected, "Editor and file agree on HTML tags");
  }
}

void testBlankParagraphs(const QString& path) {
  FileController controller;
  for (const int count : {1, 2, 3, 10}) {
    const QByteArray tail = "나\n\n~~~\n코드\n\n&nbsp;\n\n\n\n끝\n~~~\n\n본문&nbsp;텍스트";
    const QByteArray original = "가" + QByteArray("\n\n").repeated(count) + tail;
    const QByteArray disk = "가\n\n" + QByteArray("&nbsp;\n\n").repeated(count - 1) + tail;
    writeBytes(path, original);
    for (int pass = 0; pass < 2; ++pass) {
      DocumentSession session;
      require(controller.open(session, nullptr, path), QStringLiteral("Open blank fixture failed"));
      waitForParse(session);
      require(session.markdownText().toString().toUtf8() == original, QStringLiteral("Blank paragraph reload"));
      require(controller.save(session, nullptr) == SaveOutcome::Saved && readBytes(path) == disk,
              QStringLiteral("Blank paragraph save failed: ") + QString::fromUtf8(readBytes(path)));
      if (pass == 1 && count == 2) {
        session.applyTextEdit(3, 0, QStringLiteral("중간"));
        require(controller.save(session, nullptr) == SaveOutcome::Saved && readBytes(path) == "가\n\n중간\n\n" + tail,
                QStringLiteral("Typing into an empty paragraph must remove its marker"));
      }
    }
  }
}

void testGitHubBreakPreservation(const QString& path) {
  const QByteArray original = "badge1\r\nbadge2\r\n\r\nA  \r\nB<br>C\r\n\r\nend";
  writeBytes(path, original);
  DocumentSession session;
  FileController controller;
  require(controller.open(session, nullptr, path), QStringLiteral("Open break fixture failed"));
  waitForParse(session);
  require(controller.save(session, nullptr) == SaveOutcome::Saved && readBytes(path) == original,
          QStringLiteral("Saving must preserve hard and soft breaks"));
  require(session.applyTextEdit(session.markdownText().size(), 0, QStringLiteral("!")) != TextEditResult::Rejected,
          QStringLiteral("Edit failed"));
  require(controller.save(session, nullptr) == SaveOutcome::Saved && readBytes(path) == original + "!",
          QStringLiteral("Editing a different paragraph must preserve existing breaks"));
}

void testReopenDirtyFile(const QString& path, QMessageBox::StandardButton choice, bool autoSave) {
  writeBytes(path, QByteArrayLiteral("original"));
  DocumentSession session;
  FileController controller;
  require(controller.open(session, nullptr, path), QStringLiteral("Initial open failed"));
  waitForParse(session);
  session.setMarkdownText(QStringLiteral("edited"), true);
  QSettings().setValue(QStringLiteral("files/autoSaveOnSwitch"), autoSave);
  if (!autoSave) {
    answerSavePrompt(choice);
  }
  const bool opened = controller.open(session, nullptr, path);
  if (choice == QMessageBox::Cancel && !autoSave) {
    require(!opened, QStringLiteral("Cancel must abort reopen"));
    require(session.document().isModified(), QStringLiteral("Cancel must retain dirty state"));
    require(session.markdownText().toString() == QStringLiteral("edited"), QStringLiteral("Cancel lost edits"));
  } else {
    require(opened, QStringLiteral("Reopen failed"));
    waitForParse(session);
    const QString expected =
        autoSave || choice == QMessageBox::Save ? QStringLiteral("edited") : QStringLiteral("original");
    require(session.markdownText().toString() == expected, QStringLiteral("Reopen installed stale pre-save text"));
    require(!session.document().isModified(), QStringLiteral("Reopened content should be clean"));
    require(readBytes(path) == expected.toUtf8(), QStringLiteral("Disk and clean buffer must agree"));
  }
  QSettings().setValue(QStringLiteral("files/autoSaveOnSwitch"), false);
}

void testExistingLfFileIgnoresNewFileDefault(const QString& path) {
  writeBytes(path, QByteArrayLiteral("alpha\nbeta"));
  DocumentSession session;
  FileController controller;
  require(controller.open(session, nullptr, path), QStringLiteral("Could not open LF file"));
  waitForParse(session);
  require(session.fileFormat().lineEnding == TextLineEnding::Lf, QStringLiteral("LF was not detected"));
  session.setMarkdownText(QStringLiteral("alpha\nchanged"), true);
  require(controller.save(session, nullptr) == SaveOutcome::Saved, QStringLiteral("Could not save LF file"));
  const QByteArray saved = readBytes(path);
  require(!saved.contains("\r\n"), QStringLiteral("Existing LF file was converted to CRLF"));
  require(!saved.endsWith('\n'), QStringLiteral("Existing no-newline file gained a trailing newline"));
}

void testDoubleDollarMathSaveRoundTrip(const QString& path) {
  const QString original = QStringLiteral("\u516c\u5f0f $$\\frac{a}{b}$$ and $x$.\r\n\r\n$$x+y$$");
  writeBytes(path, original.toUtf8());
  DocumentSession session;
  FileController controller;
  require(controller.open(session, nullptr, path), QStringLiteral("Could not open double-dollar formulas"));
  waitForParse(session);
  const qsizetype offset = session.markdownText().toString().indexOf(QStringLiteral("{a}")) + 2;
  require(session.applyTextEdit(offset, 0, QStringLiteral("+1")) != muffin::TextEditResult::Rejected,
          QStringLiteral("Could not edit double-dollar math"));
  require(controller.save(session, nullptr) == SaveOutcome::Saved,
          QStringLiteral("Could not save double-dollar formulas"));
  QString expected = original;
  expected.replace(QStringLiteral("{a}"), QStringLiteral("{a+1}"));
  require(readBytes(path) == expected.toUtf8(),
          QStringLiteral("Saving must preserve double dollars, CRLF and final line format"));
  require(controller.open(session, nullptr, path), QStringLiteral("Could not reopen double-dollar formulas"));
  waitForParse(session);
  expected.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
  require(session.markdownText().toString() == expected,
          QStringLiteral("Reopening must preserve edited formula source"));
}

void testLegacyEncodingRoundTrips(const QString& path) {
  writeBytes(path, QByteArray("caf\xe9\r\nfin", 9));
  DocumentSession session;
  FileController controller;
  require(controller.open(session, nullptr, path), QStringLiteral("Could not open legacy file"));
  waitForParse(session);
  const QString decoded = session.markdownText().toString();
  const QString encoding = session.fileFormat().encodingName;
  require(decoded.startsWith(QStringLiteral("caf\u00e9")),
          QStringLiteral("Legacy text was not decoded: encoding=%1, utf8=%2")
              .arg(encoding, QString::fromLatin1(decoded.toUtf8().toHex())));
  require(encoding.compare(QStringLiteral("windows-1252"), Qt::CaseInsensitive) == 0,
          QStringLiteral("Legacy file was classified as %1 instead of windows-1252").arg(encoding));
  session.setMarkdownText(QStringLiteral("caf\u00e9\nfin"), true);
  require(controller.save(session, nullptr) == SaveOutcome::Saved, QStringLiteral("Could not save legacy file"));
  const QByteArray saved = readBytes(path);
  require(saved.contains(QByteArray("\xe9", 1)), QStringLiteral("Legacy encoding was not preserved"));
  require(!saved.contains(QByteArray::fromHex("c3a9")), QStringLiteral("Legacy file was silently converted to UTF-8"));
  require(saved.contains("\r\n"), QStringLiteral("CRLF was not preserved"));
}

void testWindows1252PunctuationRoundTrips(const QString& path) {
  QByteArray raw("say ", 4);
  raw.append(QByteArray::fromHex("93"));
  raw.append("hello");
  raw.append(QByteArray::fromHex("94"));
  writeBytes(path, raw);

  DocumentSession session;
  FileController controller;
  require(controller.open(session, nullptr, path), QStringLiteral("Could not open Windows-1252 file"));
  waitForParse(session);
  require(session.markdownText().toString() == QStringLiteral("say \u201chello\u201d"),
          QStringLiteral("Windows-1252 punctuation was not decoded deterministically"));
  require(controller.reopenWithEncoding(session, nullptr, QStringLiteral("windows-1252")),
          QStringLiteral("Could not reopen Windows-1252 file explicitly"));
  waitForParse(session);
  require(session.markdownText().toString() == QStringLiteral("say \u201chello\u201d"),
          QStringLiteral("Explicit Windows-1252 decoding was not deterministic"));
  session.setMarkdownText(session.markdownText().toString(), true);
  require(controller.save(session, nullptr) == SaveOutcome::Saved, QStringLiteral("Could not save Windows-1252 file"));
  require(readBytes(path) == raw, QStringLiteral("Windows-1252 punctuation did not round-trip"));
}

// The five bytes undefined in Windows-1252 (0x81/0x8D/0x8F/0x90/0x9D) must not break the
// open/save cycle: explicit reopen decodes them to their C1 best-fit characters (ICU),
// and saving writes the original bytes back. Regression: encodeWindows1252 lacked the C1
// entries, so such a file could be opened but never saved ("cannot be encoded" deadlock).
void testWindows1252UndefinedBytesRoundTrip(const QString& path) {
  QByteArray raw("x", 1);
  raw.append(QByteArray::fromHex("818d8f909d"));
  raw.append("y", 1);
  writeBytes(path, raw);

  DocumentSession session;
  FileController controller;
  require(controller.open(session, nullptr, path),
          QStringLiteral("Could not open file with undefined Windows-1252 bytes"));
  waitForParse(session);
  require(controller.reopenWithEncoding(session, nullptr, QStringLiteral("windows-1252")),
          QStringLiteral("Explicit Windows-1252 reopen must accept the undefined bytes"));
  waitForParse(session);
  require(session.markdownText().toString() == QStringLiteral("x\u0081\u008d\u008f\u0090\u009dy"),
          QStringLiteral("Undefined Windows-1252 bytes must decode to their C1 best-fit characters"));
  session.setMarkdownText(session.markdownText().toString(), true);
  require(controller.save(session, nullptr) == SaveOutcome::Saved,
          QStringLiteral("Undefined Windows-1252 bytes must save back instead of deadlocking"));
  require(readBytes(path) == raw, QStringLiteral("Undefined Windows-1252 bytes did not round-trip"));
}

} // namespace

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  // A save the system refuses for a moment ends in a box from FileController.
  muffin::test::failOnUnansweredDialog();
  QCoreApplication::setOrganizationName(QStringLiteral("MuffinTests"));
  QCoreApplication::setApplicationName(QStringLiteral("FileControllerFormatTest"));
  QSettings().clear();
  QSettings().setValue(QStringLiteral("editor/defaultLineBreak"), 1);
  QSettings().setValue(QStringLiteral("editor/trailingNewline"), true);

  QTemporaryDir dir;
  require(dir.isValid(), QStringLiteral("Temp dir invalid"));
  testReopenDirtyFile(dir.filePath(QStringLiteral("reopen.md")), QMessageBox::Save, false);
  testReopenDirtyFile(dir.filePath(QStringLiteral("reopen.md")), QMessageBox::Discard, false);
  testReopenDirtyFile(dir.filePath(QStringLiteral("reopen.md")), QMessageBox::Cancel, false);
  testReopenDirtyFile(dir.filePath(QStringLiteral("reopen.md")), QMessageBox::Save, true);
  testGithubScripts(dir.filePath("scripts.md"));
  testDocumentAssets();
  testUnusedImages();
  testBlankParagraphs(dir.filePath(QStringLiteral("blank.md")));
  testGitHubBreakPreservation(dir.filePath(QStringLiteral("github.md")));
  testExistingLfFileIgnoresNewFileDefault(dir.filePath(QStringLiteral("lf.md")));
  testDoubleDollarMathSaveRoundTrip(dir.filePath(QStringLiteral("double-dollar.md")));
  testLegacyEncodingRoundTrips(dir.filePath(QStringLiteral("legacy.md")));
  testWindows1252PunctuationRoundTrips(dir.filePath(QStringLiteral("windows1252.md")));
  testWindows1252UndefinedBytesRoundTrip(dir.filePath(QStringLiteral("windows1252-c1.md")));
  return 0;
}

#include "image/ImageInsertionPolicy.h"
#include "document/DocumentSession.h"
#include "document/ImageSyntaxOps.h"
#include "io/ImageFileOps.h"
#include "io/ApplicationPaths.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSettings>
#include <QString>
#include <QTemporaryDir>
#include <QUuid>

#include <cstdlib>

// Exercises ImageInsertionPolicy::resolveHref through the copy + path-formatting
// paths using real temp files (no GUI parent needed — only the Upload path drives
// a modal progress dialog, and that is left to manual verification). Follows the
// project test convention (no QTest).

namespace {

void require(bool condition, const QString& message) {
  if (!condition) {
    qCritical().noquote() << message;
    std::exit(1);
  }
}

// Make a 1x1 PNG inside `dir` named `name` and return its absolute path.
QString makeImage(const QDir& dir, const QString& name) {
  QImage img(1, 1, QImage::Format_RGB32);
  img.fill(Qt::black);
  const QString path = dir.filePath(name);
  require(img.save(path, "PNG"), QStringLiteral("could not write test image %1").arg(path));
  return path;
}

muffin::ImageInsertResult resolve(const muffin::ImageInsertRequest& req) {
  QSettings settings;
  return muffin::ImageInsertionPolicy::resolveHref(req, settings, nullptr);
}

void testCopyToAssets() {
  QTemporaryDir dir;
  require(dir.isValid(), QStringLiteral("temp dir"));
  const QDir docDir(dir.path());
  const QString img = makeImage(docDir, "pic.png");
  const QString docPath = docDir.filePath("note.md");

  QSettings().setValue(QStringLiteral("image/insertAction"), static_cast<int>(muffin::ImageInsertAction::CopyToAssets));

  muffin::ImageInsertRequest req;
  req.sourcePath = img;
  req.documentPath = docPath;
  const auto res = resolve(req);
  require(res.ok, QStringLiteral("CopyToAssets should succeed"));
  require(res.href == QStringLiteral("assets/pic.png"),
          QStringLiteral("CopyToAssets href should be 'assets/pic.png', got '%1'").arg(res.href));
  require(QFile::exists(docDir.filePath("assets/pic.png")),
          QStringLiteral("the image should have been copied into ./assets"));
}

void testCopyToFilenameAssets() {
  QTemporaryDir dir;
  const QDir docDir(dir.path());
  const QString img = makeImage(docDir, "shot.png");
  const QString docPath = docDir.filePath("My Note.md"); // completeBaseName == "My Note"

  QSettings().setValue(QStringLiteral("image/insertAction"),
                       static_cast<int>(muffin::ImageInsertAction::CopyToFilenameAssets));

  muffin::ImageInsertRequest req;
  req.sourcePath = img;
  req.documentPath = docPath;
  const auto res = resolve(req);
  require(res.ok, QStringLiteral("CopyToFilenameAssets should succeed"));
  // $(filename) expands to the document's complete base name.
  require(res.href == QStringLiteral("My Note.assets/shot.png"),
          QStringLiteral("CopyToFilenameAssets href should expand $(filename), got '%1'").arg(res.href));
  require(QFile::exists(docDir.filePath("My Note.assets/shot.png")),
          QStringLiteral("the image should have been copied into ./<filename>.assets"));
}

void testNonePreferRelative() {
  QTemporaryDir dir;
  const QDir docDir(dir.path());
  const QString img = makeImage(docDir, "inline.png");
  const QString docPath = docDir.filePath("doc.md");

  QSettings().setValue(QStringLiteral("image/insertAction"), static_cast<int>(muffin::ImageInsertAction::None));
  QSettings().remove(QStringLiteral("image/preferRelativePath"));

  muffin::ImageInsertRequest req;
  req.sourcePath = img;
  req.documentPath = docDir.filePath("docs/doc.md");
  const auto sibling = resolve(req);
  require(sibling.ok && sibling.href == "../inline.png", "Prefer relative references by default");
  req.documentPath = docPath;
  const auto res = resolve(req);
  require(res.ok && res.href == QStringLiteral("inline.png"),
          QStringLiteral("None+preferRelativePath should produce a bare relative href, got '%1'").arg(res.href));
}

void testAddLeadingSlash() {
  QTemporaryDir dir;
  const QDir docDir(dir.path());
  const QString img = makeImage(docDir, "lead.png");
  const QString docPath = docDir.filePath("doc.md");

  QSettings().setValue(QStringLiteral("image/insertAction"), static_cast<int>(muffin::ImageInsertAction::CopyToAssets));
  QSettings().setValue(QStringLiteral("image/addLeadingSlash"), true);

  muffin::ImageInsertRequest req;
  req.sourcePath = img;
  req.documentPath = docPath;
  const auto res = resolve(req);
  require(res.ok && res.href == QStringLiteral("./assets/lead.png"),
          QStringLiteral("addLeadingSlash should prefix the relative href with ./, got '%1'").arg(res.href));
}

void testEscapeImageUrl() {
  QTemporaryDir dir;
  const QDir docDir(dir.path());
  // Filename with a space exercises URL escaping.
  const QString img = makeImage(docDir, "with space.png");
  const QString docPath = docDir.filePath("doc.md");

  QSettings().setValue(QStringLiteral("image/insertAction"), static_cast<int>(muffin::ImageInsertAction::CopyToAssets));
  QSettings().setValue(QStringLiteral("image/escapeImageUrl"), true);

  muffin::ImageInsertRequest req;
  req.sourcePath = img;
  req.documentPath = docPath;
  const auto res = resolve(req);
  require(res.ok && res.href.contains(QStringLiteral("%20")),
          QStringLiteral("escapeImageUrl should encode the space, got '%1'").arg(res.href));
}

void testSpacedImageParsesWithoutEscapePreference() {
  QTemporaryDir dir;
  const QDir docDir(dir.path());
  const QString img = makeImage(docDir, "my image (1).png");
  const QString docPath = docDir.filePath("doc.md");
  QSettings().setValue(QStringLiteral("image/insertAction"), static_cast<int>(muffin::ImageInsertAction::None));
  QSettings().setValue(QStringLiteral("image/escapeImageUrl"), false);
  muffin::ImageInsertRequest req;
  req.sourcePath = img;
  req.documentPath = docPath;
  const auto res = resolve(req);
  muffin::DocumentSession session;
  session.setMarkdownText(muffin::image_syntax::markdownImage(QStringLiteral("literal ](alt)"), res.href), false);
  const auto refs = muffin::ImageFileOps::collectImageRefs(session.document());
  require(res.ok && refs.size() == 1,
          QStringLiteral("Insertion must produce a real image without URL-escape preference"));
  require(muffin::ImageFileOps::resolveImagePath(refs.first().href, dir.path()) == img,
          QStringLiteral("Inserted image must resolve to the chosen file"));
}

void testYamlDirectiveWithoutSettingDoesNotForceUpload() {
  QTemporaryDir dir;
  const QDir docDir(dir.path());
  const QString img = makeImage(docDir, "y.png");
  const QString docPath = docDir.filePath("doc.md");

  // allowYamlUpload OFF even though the frontmatter asks for upload → the
  // dropdown action (CopyToAssets) must win.
  QSettings().setValue(QStringLiteral("image/insertAction"), static_cast<int>(muffin::ImageInsertAction::CopyToAssets));
  QSettings().setValue(QStringLiteral("image/allowYamlUpload"), false);

  muffin::ImageInsertRequest req;
  req.sourcePath = img;
  req.documentPath = docPath;
  req.documentText = QStringLiteral("---\nmuffin-image-upload: true\n---\nbody");
  const auto res = resolve(req);
  require(res.ok && res.href == QStringLiteral("assets/y.png"),
          QStringLiteral("Without allowYamlUpload the directive must be ignored, got '%1'").arg(res.href));
}

void testPastedImages() {
  QTemporaryDir tmp;
  require(tmp.isValid(), QStringLiteral("temp dir"));
  QDir dir(tmp.path());
  require(dir.mkdir(QStringLiteral("한글 문서")) && dir.cd(QStringLiteral("한글 문서")),
          QStringLiteral("document directory"));

  muffin::ImageInsertRequest req;
  req.pastedImage = QImage(3, 2, QImage::Format_ARGB32);
  req.pastedImage.fill(Qt::blue);
  require(!resolve(req).ok, QStringLiteral("Untitled documents must first choose a save location"));

  QSettings settings;
  settings.setValue("image/insertAction", static_cast<int>(muffin::ImageInsertAction::Upload));
  settings.setValue("image/allowYamlUpload", true);
  settings.setValue("image/addLeadingSlash", true);
  req.documentText = QStringLiteral("---\nmuffin-image-upload: true\n---\n");
  req.documentPath = dir.filePath(QStringLiteral("노트.md"));
  const auto first = resolve(req);
  const auto second = resolve(req);
  for (const auto& image : {first, second}) {
    require(image.ok && !image.uploaded, QStringLiteral("Bitmap paste should stay local: ") + image.error);
    require(image.href.startsWith(QStringLiteral("노트.assets/")) && image.href.endsWith(".png") &&
                !QUuid::fromString(QFileInfo(image.href).completeBaseName()).isNull(),
            QStringLiteral("Expected a document-specific PNG reference: ") + image.href);
    const QImage saved(dir.filePath(image.href));
    require(saved.size() == req.pastedImage.size() && saved.pixelColor(0, 0) == QColor(Qt::blue),
            QStringLiteral("PNG must preserve the captured pixels"));
  }
  require(first.href != second.href && dir.entryList(QDir::Files).isEmpty(),
          QStringLiteral("Multiple pastes need distinct files and no duplicate next to the document"));

  req.documentPath = dir.filePath("README.md");
  const auto readme = resolve(req);
  require(readme.ok && readme.href.startsWith("README.assets/") && QFile::exists(dir.filePath(readme.href)) &&
              !dir.exists("assets"),
          QStringLiteral("README.md should have its own README.assets folder"));

  req.documentPath = tmp.filePath("blocked.md");
  QFile blocker(tmp.filePath("blocked.assets"));
  require(blocker.open(QIODevice::WriteOnly), QStringLiteral("Create blocked asset path"));
  blocker.close();
  const auto blocked = resolve(req);
  require(!blocked.ok && blocked.href.isEmpty() && !blocked.error.isEmpty(), QStringLiteral("Failed paste must not link"));
}

} // namespace

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  QCoreApplication::setOrganizationName(QStringLiteral("Muffin"));
  QCoreApplication::setApplicationName(QStringLiteral("MuffinTests"));

  // Start each case from a clean image-settings baseline.
  const QStringList imageKeys = {
      QStringLiteral("image/insertAction"),    QStringLiteral("image/customFolder"),
      QStringLiteral("image/uploadCommand"),   QStringLiteral("image/uploadService"),
      QStringLiteral("image/applyToLocal"),    QStringLiteral("image/applyToNetwork"),
      QStringLiteral("image/allowYamlUpload"), QStringLiteral("image/preferRelativePath"),
      QStringLiteral("image/addLeadingSlash"), QStringLiteral("image/escapeImageUrl"),
  };

  testCopyToAssets();
  for (const QString& k : imageKeys) {
    QSettings().remove(k);
  }
  testCopyToFilenameAssets();
  for (const QString& k : imageKeys) {
    QSettings().remove(k);
  }
  testNonePreferRelative();
  for (const QString& k : imageKeys) {
    QSettings().remove(k);
  }
  testAddLeadingSlash();
  for (const QString& k : imageKeys) {
    QSettings().remove(k);
  }
  testEscapeImageUrl();
  for (const QString& k : imageKeys) {
    QSettings().remove(k);
  }
  testSpacedImageParsesWithoutEscapePreference();
  for (const QString& k : imageKeys) {
    QSettings().remove(k);
  }
  testYamlDirectiveWithoutSettingDoesNotForceUpload();
  for (const QString& k : imageKeys) {
    QSettings().remove(k);
  }
  testPastedImages();
  for (const QString& k : imageKeys) {
    QSettings().remove(k);
  }
  QTemporaryDir portable;
  require(portable.isValid(), QStringLiteral("portable image fixture"));
  QFile marker(portable.filePath("Muffin.portable"));
  require(marker.open(QIODevice::WriteOnly), QStringLiteral("portable image marker"));
  marker.close();
  QString error;
  require(muffin::ApplicationPaths::initialize(portable.filePath("Muffin.exe"), &error), error);
  testPastedImages();
  return 0;
}

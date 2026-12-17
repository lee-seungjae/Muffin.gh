#include "io/DocumentAssets.h"
#include "app/NoteLinks.h"
#include "io/FilePathOps.h"
#include "document/ImageSyntaxOps.h"
#include "editor/ResourceUrl.h"
#include "parser/CmarkGfmParser.h"
#include <QDebug>
#include <QMimeDatabase>
#include <QMimeType>
#include <QSet>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace muffin {

namespace {

QString pathKey(const QString& path) {
  return QDir::cleanPath(QDir::fromNativeSeparators(path)).normalized(QString::NormalizationForm_C).toCaseFolded();
}

bool ordinaryFolder(const QFileInfo& info) {
  return info.isDir() && !info.isSymLink() && !info.isJunction();
}

// Use the saved snapshot, never the possibly stale live editor parse.
bool collectReferences(const QString& path, const QString& text, QSet<QString>& referenced) {
  CmarkGfmParser parser;
  const auto parsed = parser.parseDocument(text, {});
  if (!parsed.root || !parsed.diagnostics.isEmpty())
    return false;

  const auto keep = [&](const QString& href) {
    if (href.isEmpty())
      return;
    const auto url = resolvedUrlForDocumentResource(href, path);
    if (url.isLocalFile()) {
      const auto local = url.toLocalFile();
      referenced.insert(pathKey(local));
      // A local alias may point to an image under the companion folder.
      if (!local.startsWith("//")) {
        const auto canonical = QFileInfo(local).canonicalFilePath();
        if (!canonical.isEmpty())
          referenced.insert(pathKey(canonical));
      }
    }
  };
  const auto inlines = [&](auto&& self, const QVector<InlineNode>& nodes) -> void {
    for (const auto& node : nodes) {
      if (node.type() == InlineType::Image || node.type() == InlineType::Link)
        keep(node.href());
      self(self, node.children());
    }
  };
  const auto blocks = [&](auto&& self, const MarkdownNode& node) -> void {
    const auto definition = node.definition();
    if (definition.kind == DefinitionBlock::Kind::Link)
      keep(definition.destination);
    inlines(inlines, node.inlines());
    for (const auto& child : node.children())
      self(self, *child);
  };
  blocks(blocks, *parsed.root);

  // Resizing in Muffin can turn a Markdown image into a standalone HTML block.
  QStringView remaining(text);
  while (!remaining.isEmpty()) {
    const auto tag = image_syntax::findImgTag(remaining);
    if (!tag.found)
      break;
    keep(image_syntax::parse(remaining.mid(tag.start, tag.end - tag.start).toString()).src);
    remaining = remaining.mid(tag.end);
  }
  return true;
}

} // namespace

QStringList DocumentAssets::unusedImages(const QString& path, const QString& savedText) {
  const QFileInfo doc(path);
  if (!doc.isFile() || doc.isSymLink() || doc.completeBaseName().isEmpty() ||
      (!NoteLinks::isMarkdownPath(path) && doc.suffix().toLower() != u"txt"))
    return {};
  const auto folder = doc.absoluteDir().filePath(doc.completeBaseName() + ".assets");
  if (!ordinaryFolder(QFileInfo(folder)))
    return {};

  QSet<QString> referenced;
  if (!collectReferences(path, savedText, referenced))
    return {};

  // Keep literal local paths in custom syntax (front matter, srcset, wiki links,
  // partially edited links during autosave) even if not recognized by cmark.
  QString literal = QUrl::fromPercentEncoding(savedText.toUtf8());
  literal.replace('\\', '/');
  literal.replace("&amp;", "&");
  literal = literal.normalized(QString::NormalizationForm_C).toCaseFolded();
  QMimeDatabase mime;
  QStringList unused;
  QStringList pending{folder};
  while (!pending.isEmpty()) {
    const QDir dir(pending.takeLast());
    if (!ordinaryFolder(QFileInfo(dir.absolutePath())))
      continue;
    const auto entries = dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const auto& entry : entries) {
      if (entry.isSymLink() || entry.isJunction())
        continue;
      const auto file = entry.absoluteFilePath();
      if (entry.isDir()) {
        pending.append(file);
        continue;
      }
      if (!entry.isFile() || referenced.contains(pathKey(file)) ||
          referenced.contains(pathKey(entry.canonicalFilePath())) ||
          literal.contains(pathKey(doc.absoluteDir().relativeFilePath(file))))
        continue;
      // Require both an image extension and image content. Never discard notes
      // or other files that happen to be stored in the same directory.
      if (mime.mimeTypeForFile(file, QMimeDatabase::MatchExtension).name().startsWith("image/") &&
          mime.mimeTypeForFile(file, QMimeDatabase::MatchContent).name().startsWith("image/"))
        unused.append(file);
    }
  }
  return unused;
}

void DocumentAssets::trashUnusedImages(const QString& path, const QString& savedText) {
  const auto unused = unusedImages(path, savedText);
  const QFileInfo doc(path);
  const auto folder = doc.absoluteDir().filePath(doc.completeBaseName() + ".assets");
  for (const auto& file : unused) {
    const QFileInfo root(folder), image(file);
    if (!ordinaryFolder(root) || !image.isFile() || image.isSymLink() || image.isJunction() ||
        !FilePathOps::isSameOrDescendant(image.canonicalFilePath(), root.canonicalFilePath()))
      continue;
    // The OS may not provide a trash service. Never fall back to removal.
    if (!FilePathOps::moveToTrash(file, nullptr))
      qWarning() << "Could not move unused image to trash:" << file;
  }
}

DocumentAssets::DocumentAssets(const QString& oldPath, const QString& newPath)
    : oldPath_(oldPath), newPath_(newPath) {
  const QFileInfo from(oldPath), to(newPath);
  if (oldPath.isEmpty() || oldPath == newPath || !from.isFile() || from.isSymLink() ||
      (!NoteLinks::isMarkdownPath(oldPath) && from.suffix().toLower() != u"txt") ||
      from.completeBaseName().isEmpty())
    return;
  const auto src = from.absoluteDir().filePath(from.completeBaseName() + ".assets");
  const auto dest = to.absoluteDir().filePath(to.completeBaseName() + ".assets");
  if (src != dest && QFileInfo(src).isDir()) {
    source_ = src;
    target_ = dest;
  }
}

DocumentAssets::~DocumentAssets() {
  rollback();
}

bool DocumentAssets::copyTree(const QString& src, const QString& dest, QString* error) {
  if (!QDir(src).isReadable() || !QDir().mkdir(dest)) {
    *error = QStringLiteral("Cannot copy assets: %1").arg(dest);
    return false;
  }
  folders_.prepend(dest);
  const auto entries = QDir(src).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
  for (const auto& entry : entries) {
    const auto path = entry.absoluteFilePath();
    const auto output = QDir(dest).filePath(entry.fileName());
    if (entry.isSymLink() || entry.isJunction() || (!entry.isDir() && !entry.isFile())) {
      *error = QStringLiteral("Cannot copy linked or special file: %1").arg(path);
      return false;
    }
    if (entry.isDir()) {
      if (!copyTree(path, output, error))
        return false;
    } else {
      if (!QFile::copy(path, output)) {
        *error = QStringLiteral("Cannot copy image: %1").arg(path);
        return false;
      }
      files_.append(output);
    }
  }
  return true;
}

bool DocumentAssets::validate(bool copy, QString* error) const {
  if (!active())
    return true;
  const QFileInfo src(source_), dest(target_);
  const bool caseOnly = !copy && source_.compare(target_, Qt::CaseInsensitive) == 0 &&
                        src.canonicalFilePath() == dest.canonicalFilePath();
  if (!src.isDir() || src.isSymLink() || src.isJunction() || dest.isSymLink() || dest.isJunction() ||
      (dest.exists() && !caseOnly) || QFileInfo(newPath_).completeBaseName().isEmpty() ||
      FilePathOps::isSameOrDescendant(dest.absoluteDir().canonicalPath(), src.canonicalFilePath())) {
    *error = QStringLiteral("Cannot transfer assets. Check for an existing or linked folder: %1").arg(target_);
    return false;
  }
  return true;
}

bool DocumentAssets::prepare(bool copy, QString* error) {
  if (!active())
    return true;
  if (!validate(copy, error))
    return false;
  if (copy)
    return copyTree(source_, target_, error);
  moved_ = FilePathOps::renamePath(source_, target_, error);
  return moved_;
}

void DocumentAssets::commit() {
  moved_ = false;
  files_.clear();
  folders_.clear();
}

bool DocumentAssets::rollback() {
  bool ok = !moved_ || FilePathOps::renamePath(target_, source_, nullptr);
  for (const auto& file : files_)
    ok &= QFile::remove(file);
  for (const auto& folder : folders_)
    ok &= QDir().rmdir(folder);
  commit();
  return ok;
}

QString DocumentAssets::rewrite(const QString& text) const {
  if (!active())
    return text;
  return NoteLinks::rewrite(text, oldPath_, oldPath_, newPath_, nullptr, source_, target_);
}

}

#include "io/DocumentAssets.h"
#include "app/NoteLinks.h"
#include "io/FilePathOps.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace muffin {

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

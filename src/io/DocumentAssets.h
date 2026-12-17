#pragma once

#include "Export.h"
#include <QStringList>

namespace muffin {

// A companion folder belongs to the document's basename, not its extension.
// Until commit(), a failed document operation can unwind the folder operation.
class MUFFIN_UI_EXPORT DocumentAssets final {
public:
  DocumentAssets(const QString& oldPath, const QString& newPath);
  ~DocumentAssets();
  Q_DISABLE_COPY(DocumentAssets)

  static QStringList unusedImages(const QString& path, const QString& savedText);
  static void trashUnusedImages(const QString& path, const QString& savedText);

  bool active() const { return !source_.isEmpty(); }
  bool validate(bool copy, QString* error) const;
  bool prepare(bool copy, QString* error);
  void commit();
  bool rollback();
  QString rewrite(const QString& text) const;
  QString source() const { return source_; }

private:
  bool copyTree(const QString& src, const QString& dest, QString* error);
  QString oldPath_, newPath_, source_, target_;
  QStringList files_, folders_;
  bool moved_ = false;
};

}

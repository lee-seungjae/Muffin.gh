#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>

namespace muffin::image_syntax {

/// Recognized image syntax forms for a single image source snippet.
enum class Syntax { None, Markdown, Html };

/// Parsed view of a single image source snippet — the exact text spanned by one
/// image token in the markdown source (what EditorController::imageSourceRangeAtCursor
/// returns). Pure data; no document/editor dependency.
struct Image {
  Syntax syntax = Syntax::None;
  QString alt;            // alt text (markdown label or <img alt="...">)
  QString src;            // destination URL
  QString title;          // markdown title ("..."), if present
  QStringList otherAttrs; // HTML attribute names other than src/alt (Html only)
};

/// Parse a single image source snippet into a structured view. Returns a syntax
/// of None for anything that is not a recognizable markdown or HTML image.
Image parse(const QString& source);

struct SourceLocation {
  bool found = false;
  qsizetype start = 0;
  qsizetype end = 0;
};

// Locate and replace only the image destination while preserving the rest of
// the Markdown image or HTML <img> syntax (alt text, title, style, attributes).
SourceLocation findSource(QStringView source);
QString replaceSource(const QString& source, const QString& replacement);

// Construct a Markdown image with a literal alt label and a URL-safe destination.
QString markdownImage(const QString& alt, const QString& href, const QString& title = QString());

/// GitHub-compatible HTML width, with legacy CSS zoom accepted on read.
int zoomPercent(const QString& source, qreal naturalWidth = 0);
qreal zoomFactor(const QString& source, qreal naturalWidth = 0, qreal containerWidth = 0);

/// Write a pixel width relative to the original image. Reset removes sizing.
QString setZoom(const QString& source, int percent, qreal naturalWidth = 0);

/// Convert an `<img ...>` tag to standard markdown `![alt](src)`. Returns the input
/// unchanged for markdown sources or non-images.
QString toMarkdown(const QString& source);

/// Convert a markdown image `![alt](src)` to an HTML `<img src="..." alt="...">` tag.
/// Returns the input unchanged for HTML sources or non-images.
QString toHtml(const QString& source);

/// Location of the first `<img ...>` tag within `source`. Used to resolve the source range of a
/// standalone HTML-block image (cmark parses a line-leading `<img>` as an HtmlBlock, not inline, so
/// it has no inline projection to inspect). `start`/`end` are offsets within `source`; `found` is
/// false when no tag is present.
struct ImgTagLocation {
  bool found = false;
  qsizetype start = 0;
  qsizetype end = 0;
};
ImgTagLocation findImgTag(QStringView source);

} // namespace muffin::image_syntax

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "MarkdownDocument.h"

// Wraps a Markdown document into lines the chat pane can draw and scroll
// without measuring text again. The caller supplies the measuring function so
// this stays independent of the renderer.
namespace markdown {

struct Word {
  std::string text;
  RunStyle style = RunStyle::Regular;
  uint16_t width = 0;  // pixels, filled in by layout()
};

struct Line {
  std::vector<Word> words;
  uint16_t indent = 0;
  uint8_t blockHeight = 0;  // 1 for headings, 2 for code, 0 for body text
  // The first line of a block gets extra space above it, except at the top.
  bool startsBlock = false;
  bool rule = false;
};

struct Layout {
  std::vector<Line> lines;
  uint16_t lineHeight = 0;
  bool truncated = false;
};

constexpr size_t MAX_LINES = 1500;

// `measure` returns the pixel width of a run of text in the given style.
using Measure = uint16_t (*)(void* context, const char* text, size_t length, RunStyle style);

struct LayoutOptions {
  int maxWidth = 400;
  uint16_t lineHeight = 20;
  uint8_t headingExtraHeight = 0;
};

bool layout(const Document& document, const LayoutOptions& options, Measure measure, void* context, Layout& out);

}  // namespace markdown

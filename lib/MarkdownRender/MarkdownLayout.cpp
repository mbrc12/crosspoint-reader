#include "MarkdownLayout.h"

#include <cstring>

namespace markdown {
namespace {
constexpr uint16_t LIST_INDENT = 14;
constexpr uint8_t HEADING_HEIGHT = 1;
constexpr uint8_t CODE_HEIGHT = 2;

class Wrapper {
 public:
  Wrapper(const LayoutOptions& options, const Measure measure, void* const context, Layout& out)
      : options(options), measure(measure), context(context), out(out) {}

  void addBlock(const Block& block) {
    switch (block.kind) {
      case BlockKind::Rule:
        startLine(true);
        line().rule = true;
        finishLine();
        return;
      case BlockKind::Code:
        addCode(block);
        return;
      default:
        addWrapped(block);
        return;
    }
  }

 private:
  Line& line() { return out.lines.back(); }
  bool overflowed() const { return out.lines.size() >= MAX_LINES; }

  void startLine(const bool startsBlock) {
    out.lines.push_back(Line{});
    line().startsBlock = startsBlock;
  }

  void finishLine() {
    // A trailing empty line would leave a blank row when a block ends on a
    // break.
    if (out.lines.back().words.empty() && !out.lines.back().rule) out.lines.pop_back();
  }

  // Words carry the space that separates them, so drawing can place them side
  // by side without measuring the gap again.
  void appendWord(const std::string& text, const RunStyle style, const uint16_t indent) {
    if (out.lines.empty()) startLine(false);
    const bool leadingSpace = !line().words.empty();
    const std::string token = leadingSpace ? " " + text : text;
    const auto width = measure(context, token.c_str(), token.size(), style);

    if (leadingSpace && indent + usedWidth() + width > options.maxWidth) {
      finishLine();
      if (overflowed()) {
        out.truncated = true;
        return;
      }
      startLine(false);
      const auto bare = measure(context, text.c_str(), text.size(), style);
      if (line().indent == 0) line().indent = indent;
      line().words.push_back(Word{text, style, bare});
      return;
    }
    if (line().indent == 0) line().indent = indent;
    line().words.push_back(Word{token, style, width});
  }

  int usedWidth() {
    if (out.lines.empty()) return 0;
    int total = 0;
    for (const auto& word : line().words) total += word.width;
    return total;
  }

  // Splits a run on whitespace so each word can move to the next line, keeping
  // the run's style. Runs from the model are short, so the copy is cheap.
  // The first line of every block is flagged; the view skips the extra space on
  // the very first line because there is nothing above it.
  void addWrapped(const Block& block) {
    const uint16_t indent = block.depth > 0 ? LIST_INDENT : 0;
    const uint8_t height =
        block.kind == BlockKind::Heading1 || block.kind == BlockKind::Heading2 || block.kind == BlockKind::Heading3
            ? HEADING_HEIGHT
            : 0;
    startLine(true);
    line().blockHeight = height;
    line().indent = indent;
    if (block.kind == BlockKind::Bullet) appendWord("-", RunStyle::Regular, indent);
    if (!block.marker.empty()) appendWord(block.marker, RunStyle::Regular, indent);

    for (const auto& run : block.runs) {
      size_t start = 0;
      while (start < run.text.size()) {
        while (start < run.text.size() && run.text[start] == ' ') start++;
        if (start >= run.text.size()) break;
        size_t end = run.text.find_first_of(" \n", start);
        const bool hardBreak = end != std::string::npos && run.text[end] == '\n';
        if (end == std::string::npos) end = run.text.size();
        RunStyle style = run.style;
        if (height == HEADING_HEIGHT) {
          style = style == RunStyle::Italic || style == RunStyle::BoldItalic ? RunStyle::BoldItalic : RunStyle::Bold;
        }
        appendWord(run.text.substr(start, end - start), style, indent);
        if (hardBreak) {
          finishLine();
          if (overflowed()) {
            out.truncated = true;
            return;
          }
          startLine(false);
          line().indent = indent;
        }
        start = end;
      }
    }
    finishLine();
  }

  // Code keeps its own line breaks; it is clipped rather than reflowed, because
  // indentation is the meaning.
  void addCode(const Block& block) {
    std::string pending;
    const auto flush = [&](std::string& text) {
      if (text.empty()) return;
      startLine(true);
      line().blockHeight = CODE_HEIGHT;
      appendWord(text, RunStyle::Code, 0);
      finishLine();
      text.clear();
    };
    for (const auto& run : block.runs) {
      for (const char c : run.text) {
        if (c == '\n') {
          flush(pending);
          if (overflowed()) {
            out.truncated = true;
            return;
          }
        } else {
          pending.push_back(c);
        }
      }
    }
    flush(pending);
  }

  const LayoutOptions& options;
  const Measure measure;
  void* context;
  Layout& out;
};
}  // namespace

bool layout(const Document& document, const LayoutOptions& options, const Measure measure, void* const context,
            Layout& out) {
  out.lines.clear();
  out.truncated = false;
  out.lineHeight = options.lineHeight;
  if (measure == nullptr) return false;

  Wrapper wrapper(options, measure, context, out);
  for (const auto& block : document.blocks) {
    if (out.lines.size() >= MAX_LINES) {
      out.truncated = true;
      break;
    }
    wrapper.addBlock(block);
  }
  return true;
}

}  // namespace markdown

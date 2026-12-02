#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// A reply rendered as styled blocks. md4c parses; this holds only what the chat
// pane draws, so the drawing code never touches the parser.
namespace markdown {

enum class BlockKind : uint8_t { Paragraph, Heading1, Heading2, Heading3, Bullet, Numbered, Code, Rule };
enum class RunStyle : uint8_t { Regular = 0, Bold = 1, Italic = 2, BoldItalic = 3, Code = 4 };

struct Run {
  std::string text;
  RunStyle style = RunStyle::Regular;
};

struct Block {
  BlockKind kind = BlockKind::Paragraph;
  // Nesting depth for lists and quotes: 0 for a top-level paragraph.
  uint8_t depth = 0;
  // List marker for Numbered blocks ("1.", "2."), empty otherwise.
  std::string marker;
  std::vector<Run> runs;
};

// A reply is capped so a runaway model cannot exhaust RAM: the parser stops
// appending once the byte budget is spent and marks the result truncated.
struct Document {
  std::vector<Block> blocks;
  bool truncated = false;
};

constexpr size_t MAX_BLOCK_BYTES = 12 * 1024;
constexpr size_t MAX_BLOCKS = 320;

// Parses CommonMark (the subset the prompt asks for; everything else still
// parses without error). Returns false only when md4c could not be created.
bool parse(const char* text, size_t length, Document& document);

// Plain-text fallback for callers that cannot draw styles: concatenates runs
// with newlines between blocks.
std::string toPlainText(const Document& document);

}  // namespace markdown

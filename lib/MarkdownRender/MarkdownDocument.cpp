#include "MarkdownDocument.h"

#include <Logging.h>
#include <md4c.h>

#include <cstdio>
#include <cstring>

namespace markdown {
namespace {
constexpr int MAX_LIST_DEPTH = 4;

struct ListState {
  bool ordered = false;
  unsigned next = 1;
};

struct Builder {
  Document* document = nullptr;
  Block* block = nullptr;
  Run* run = nullptr;
  size_t bytes = 0;
  bool bold = false;
  bool italic = false;
  bool code = false;
  ListState lists[MAX_LIST_DEPTH];
  int listDepth = 0;
  // A loose list item is reported as <li> then <p>. The paragraph continues the
  // item's text, so it must not open a block of its own or the marker would sit
  // alone on the previous line.
  bool insideItem = false;
  bool itemParagraph = false;
};

RunStyle currentStyle(const Builder& builder) {
  if (builder.code) return RunStyle::Code;
  if (builder.bold && builder.italic) return RunStyle::BoldItalic;
  if (builder.bold) return RunStyle::Bold;
  if (builder.italic) return RunStyle::Italic;
  return RunStyle::Regular;
}

void appendText(Builder& builder, const char* text, const size_t length) {
  if (builder.document->truncated || length == 0 || builder.block == nullptr) return;
  if (builder.bytes + length > MAX_BLOCK_BYTES) {
    builder.document->truncated = true;
    return;
  }
  const RunStyle style = currentStyle(builder);
  if (builder.run == nullptr || builder.run->style != style) {
    builder.block->runs.push_back(Run{});
    builder.run = &builder.block->runs.back();
    builder.run->style = style;
  }
  builder.run->text.append(text, length);
  builder.bytes += length;
}

Block* openBlock(Builder& builder, const BlockKind kind) {
  if (builder.document->blocks.size() >= MAX_BLOCKS) {
    builder.document->truncated = true;
    builder.block = nullptr;
    builder.run = nullptr;
    return nullptr;
  }
  builder.document->blocks.push_back(Block{});
  Block* block = &builder.document->blocks.back();
  block->kind = kind;
  block->depth = static_cast<uint8_t>(builder.listDepth > 0 ? 1 : 0);
  builder.block = block;
  builder.run = nullptr;
  return block;
}

void closeBlock(Builder& builder) {
  // A block with no text is noise: it would draw an empty gap.
  if (builder.block != nullptr && builder.block->runs.empty() && builder.block->kind != BlockKind::Rule) {
    builder.document->blocks.pop_back();
  }
  builder.block = nullptr;
  builder.run = nullptr;
}

int onEnterBlock(const MD_BLOCKTYPE type, void* const detail, void* const userData) {
  auto& builder = *static_cast<Builder*>(userData);
  if (builder.document->truncated) return 1;
  switch (type) {
    case MD_BLOCK_H: {
      const auto level = static_cast<MD_BLOCK_H_DETAIL*>(detail)->level;
      openBlock(builder, level <= 1 ? BlockKind::Heading1 : level == 2 ? BlockKind::Heading2 : BlockKind::Heading3);
      break;
    }
    case MD_BLOCK_P:
      if (builder.insideItem && builder.block != nullptr) {
        builder.itemParagraph = true;
        break;
      }
      openBlock(builder, BlockKind::Paragraph);
      break;
    case MD_BLOCK_LI: {
      builder.insideItem = true;
      builder.itemParagraph = false;
      if (builder.listDepth > 0) {
        const ListState& list = builder.lists[builder.listDepth - 1];
        if (list.ordered) {
          Block* block = openBlock(builder, BlockKind::Numbered);
          if (block != nullptr) {
            char marker[8];
            snprintf(marker, sizeof(marker), "%u.", builder.lists[builder.listDepth - 1].next);
            block->marker = marker;
          }
          builder.lists[builder.listDepth - 1].next++;
        } else {
          openBlock(builder, BlockKind::Bullet);
        }
      } else {
        openBlock(builder, BlockKind::Bullet);
      }
      break;
    }
    case MD_BLOCK_CODE:
      openBlock(builder, BlockKind::Code);
      break;
    case MD_BLOCK_UL:
      if (builder.listDepth < MAX_LIST_DEPTH) {
        builder.lists[builder.listDepth] = ListState{false, 1};
        builder.listDepth++;
      }
      break;
    case MD_BLOCK_OL:
      if (builder.listDepth < MAX_LIST_DEPTH) {
        const auto start = static_cast<MD_BLOCK_OL_DETAIL*>(detail)->start;
        builder.lists[builder.listDepth] = ListState{true, start == 0 ? 1 : start};
        builder.listDepth++;
      }
      break;
    case MD_BLOCK_HR:
      openBlock(builder, BlockKind::Rule);
      break;
    default:
      break;
  }
  return 0;
}

int onLeaveBlock(const MD_BLOCKTYPE type, void*, void* const userData) {
  auto& builder = *static_cast<Builder*>(userData);
  switch (type) {
    case MD_BLOCK_UL:
    case MD_BLOCK_OL:
      if (builder.listDepth > 0) builder.listDepth--;
      break;
    case MD_BLOCK_LI:
      builder.insideItem = false;
      builder.itemParagraph = false;
      closeBlock(builder);
      break;
    case MD_BLOCK_P:
      if (builder.itemParagraph) {
        builder.itemParagraph = false;
        break;
      }
      closeBlock(builder);
      break;
    case MD_BLOCK_H:
    case MD_BLOCK_CODE:
    case MD_BLOCK_HR:
      closeBlock(builder);
      break;
    default:
      break;
  }
  return 0;
}

int onEnterSpan(const MD_SPANTYPE type, void*, void* const userData) {
  auto& builder = *static_cast<Builder*>(userData);
  if (type == MD_SPAN_STRONG) builder.bold = true;
  if (type == MD_SPAN_EM) builder.italic = true;
  if (type == MD_SPAN_CODE) builder.code = true;
  return 0;
}

int onLeaveSpan(const MD_SPANTYPE type, void*, void* const userData) {
  auto& builder = *static_cast<Builder*>(userData);
  if (type == MD_SPAN_STRONG) builder.bold = false;
  if (type == MD_SPAN_EM) builder.italic = false;
  if (type == MD_SPAN_CODE) builder.code = false;
  return 0;
}

int onText(const MD_TEXTTYPE type, const MD_CHAR* text, const MD_SIZE size, void* const userData) {
  auto& builder = *static_cast<Builder*>(userData);
  switch (type) {
    case MD_TEXT_NORMAL:
    case MD_TEXT_CODE:
    case MD_TEXT_LATEXMATH:
      appendText(builder, text, size);
      break;
    case MD_TEXT_SOFTBR:
      appendText(builder, " ", 1);
      break;
    case MD_TEXT_BR:
      appendText(builder, "\n", 1);
      break;
    case MD_TEXT_NULLCHAR:
      appendText(builder, "?", 1);
      break;
    default:
      // Link targets, image descriptions and inline HTML add nothing a
      // 480-pixel-wide reader can show, so they are dropped rather than
      // rendered as punctuation noise.
      break;
  }
  return 0;
}

void onDebug(const char* message, void*) { LOG_DBG("MD4C", "%s", message); }
}  // namespace

bool parse(const char* text, const size_t length, Document& document) {
  document.blocks.clear();
  document.truncated = false;
  if (text == nullptr || length == 0) return true;

  Builder builder;
  builder.document = &document;

  MD_PARSER parser = {};
  parser.abi_version = 0;
  // Tables and strikethrough are off: the prompt asks for a subset the reader
  // can draw, and every enabled extension costs flash.
  parser.flags = MD_FLAG_PERMISSIVEATXHEADERS | MD_FLAG_COLLAPSEWHITESPACE;
  parser.enter_block = onEnterBlock;
  parser.leave_block = onLeaveBlock;
  parser.enter_span = onEnterSpan;
  parser.leave_span = onLeaveSpan;
  parser.text = onText;
  parser.debug_log = onDebug;

  const int result = md_parse(text, static_cast<MD_SIZE>(length), &parser, &builder);
  if (result != 0 && !document.truncated) {
    LOG_ERR("MD4C", "Parse failed: %d", result);
    return false;
  }
  return true;
}

std::string toPlainText(const Document& document) {
  std::string out;
  for (const auto& block : document.blocks) {
    if (block.kind == BlockKind::Rule) {
      out.append("---\n");
      continue;
    }
    for (const auto& run : block.runs) out.append(run.text);
    out.push_back('\n');
  }
  return out;
}

}  // namespace markdown

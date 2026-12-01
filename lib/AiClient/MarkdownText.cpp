#include "MarkdownText.h"

#include <cstring>

namespace {
bool isSpace(const char c) { return c == ' ' || c == '\t'; }

bool isHorizontalRule(const std::string& line) {
  size_t count = 0;
  for (const char c : line) {
    if (c == '-' || c == '*' || c == '_') {
      ++count;
    } else if (!isSpace(c)) {
      return false;
    }
  }
  return count >= 3;
}

// Removes inline emphasis markers and rewrites links to "label" only. A marker
// set is only removed when it has a partner later in the line, so a lone
// asterisk in prose survives.
std::string stripInline(const std::string& line) {
  std::string out;
  out.reserve(line.size());
  for (size_t i = 0; i < line.size();) {
    const char c = line[i];
    if (c == '`') {
      ++i;
      continue;
    }
    if ((c == '*' || c == '_') ) {
      if (i + 1 < line.size() && line[i + 1] == c) {
        i += 2;  // ** or __
      } else {
        ++i;
      }
      continue;
    }
    if (c == '[') {
      const size_t close = line.find(']', i);
      if (close != std::string::npos && close + 1 < line.size() && line[close + 1] == '(') {
        const size_t end = line.find(')', close + 2);
        if (end != std::string::npos) {
          out.append(line, i + 1, close - i - 1);
          i = end + 1;
          continue;
        }
      }
    }
    out.push_back(c);
    ++i;
  }
  return out;
}

void appendLine(std::string& out, const std::string& line, const size_t maxBytes) {
  if (out.size() + line.size() + 1 > maxBytes) return;
  out += line;
  out.push_back('\n');
}

void appendBlankLine(std::string& out, const size_t maxBytes) {
  // One blank line separates blocks; repeated ones add nothing on a page.
  if (out.empty() || out.size() + 1 > maxBytes) return;
  if (out.size() >= 2 && out[out.size() - 2] == '\n') return;
  out.push_back('\n');
}
}  // namespace

std::string markdownToPlainText(const char* markdown, const size_t length, const size_t maxBytes) {
  std::string out;
  if (markdown == nullptr || maxBytes == 0) return out;
  out.reserve(length < maxBytes ? length : maxBytes);

  bool inFence = false;
  size_t position = 0;
  while (position < length) {
    size_t end = position;
    while (end < length && markdown[end] != '\n') ++end;
    std::string line(markdown + position, end - position);
    position = end < length ? end + 1 : end;

    if (line.compare(0, 3, "```") == 0) {
      inFence = !inFence;
      appendBlankLine(out, maxBytes);
      continue;
    }
    if (inFence) {
      appendLine(out, line, maxBytes);
      continue;
    }

    while (!line.empty() && (line.back() == ' ' || line.back() == '\r')) line.pop_back();
    if (line.empty()) {
      appendBlankLine(out, maxBytes);
      continue;
    }
    if (isHorizontalRule(line)) {
      appendBlankLine(out, maxBytes);
      continue;
    }

    size_t indent = 0;
    while (indent < line.size() && isSpace(line[indent])) ++indent;

    // Heading: the line stands alone as a paragraph.
    size_t hashes = indent;
    while (hashes < line.size() && line[hashes] == '#') ++hashes;
    if (hashes > indent && hashes <= indent + 6 && (hashes == line.size() || isSpace(line[hashes]))) {
      while (hashes < line.size() && isSpace(line[hashes])) ++hashes;
      appendBlankLine(out, maxBytes);
      appendLine(out, stripInline(line.substr(hashes)), maxBytes);
      appendBlankLine(out, maxBytes);
      continue;
    }

    size_t start = indent;
    if (line[start] == '>') {
      ++start;
      while (start < line.size() && isSpace(line[start])) ++start;
    }
    std::string prefix;
    if (start + 1 < line.size() && (line[start] == '-' || line[start] == '*' || line[start] == '+') &&
        isSpace(line[start + 1])) {
      prefix = "\xe2\x80\xa2 ";  // U+2022 bullet
      start += 2;
    }
    appendLine(out, prefix + stripInline(line.substr(start)), maxBytes);
  }
  while (!out.empty() && out.back() == '\n') out.pop_back();
  return out;
}

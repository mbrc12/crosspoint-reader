#pragma once

#include <cstddef>
#include <string>

// Converts the Markdown an assistant tends to emit into plain text the reader's
// text area can paginate: headings become their own paragraphs, list items get
// a bullet, code fences keep their line breaks, and inline emphasis markers are
// removed. Output is capped at maxBytes so a long answer cannot exhaust the heap.
std::string markdownToPlainText(const char* markdown, size_t length, size_t maxBytes);

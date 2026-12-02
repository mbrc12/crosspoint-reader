#pragma once

#include <cstdint>
#include <string>

class Epub;

// Builds and opens a book's AI digest. The digest is written once, on the first
// open, next to the other per-book caches, and then only read.
namespace ai {

// True when both digest files exist and their header agrees with the book.
bool hasBookDigest(const Epub& epub);

// Builds the digest when it is missing or stale. Returns false on any failure;
// the reader must continue without AI support rather than fail the open.
bool buildBookDigest(Epub& epub);

// Absolute path of the digest index inside the book's cache directory.
std::string digestPath(const Epub& epub);

}  // namespace ai

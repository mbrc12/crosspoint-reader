#pragma once

#include <cstdint>
#include <string>

#include "activities/CatalogActivity.h"

// Debug view: sends one fixed prompt to the saved model and shows the streamed
// answer as pages of text.
class AiPromptActivity final : public CatalogActivity {
 public:
  AiPromptActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  void onEnter() override;
  void onExit() override;

 private:
  static constexpr size_t MAX_RAW = 6144;
  static constexpr size_t MAX_TEXT = 6144;
  static constexpr char SESSION_ID[] = "crosspoint-debug";
  static constexpr char PROMPT[] = "What is the plot of Alice in Wonderland, in brief?";

  std::string raw;
  std::string text;
  std::string pageText;
  bool streaming = false;
  bool followTail = false;
  bool cancelRequested = false;
  unsigned long lastPaint = 0;
  uint32_t pageCount = 1;
  uint32_t page = 0;

  static bool pollCancel(void* context);
  static bool appendDelta(void* context, const char* text, size_t length);
  int listCount() const override { return 0; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int) override {}
  void startBrowse() override;
  bool hasSearch() const override { return false; }
  void performSearch(const std::string&) override {}
  void downloadFinished(bool) override {}
  bool handleButtons() override;
  void drawFooter() override;
  void refreshText();
  // Rebuilds pageText for `page`; returns the page count for the current text.
  uint32_t paginate(UiScreen& screen);
};

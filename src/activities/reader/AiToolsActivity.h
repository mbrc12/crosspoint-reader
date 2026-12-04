#pragma once

#include "activities/UiListActivity.h"

// Entry point for the book's AI features: open the chat, or pick a passage to
// explain. Returns the chosen action as MenuResult.
class AiToolsActivity final : public UiListActivity {
 public:
  enum class Action : int { Chat = 0, Explain = 1 };

  AiToolsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

 private:
  static constexpr int ROW_COUNT = 2;

  int listCount() const override { return ROW_COUNT; }
  const char* headerTitle() const override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override;
};

#pragma once

#include "activities/UiListActivity.h"
#include "network/AiConfiguration.h"

// Entry screen for AI configuration: open the web UI, pick a provider, and run
// a streamed debug prompt against the saved model.
class AiConfigActivity final : public UiListActivity {
 public:
  AiConfigActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;

 private:
  AiConfiguration configuration;
  bool loadFailed = false;

  void refresh();
  int listCount() const override { return 3; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override;
};

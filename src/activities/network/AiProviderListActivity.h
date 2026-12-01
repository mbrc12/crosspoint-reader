#pragma once

#include "activities/UiListActivity.h"
#include "network/AiConfiguration.h"
#include "network/AiProviderInfo.h"

// Providers the user can pick a model from. Unconfigured providers stay listed
// so the reason they cannot be used is visible, and selecting one directs the
// user to the web configuration page.
class AiProviderListActivity final : public UiListActivity {
 public:
  AiProviderListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;

 private:
  AiConfiguration configuration;
  int listCount() const override { return static_cast<int>(AI_PROVIDER_COUNT); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override;
  void onBackButton() override;
};

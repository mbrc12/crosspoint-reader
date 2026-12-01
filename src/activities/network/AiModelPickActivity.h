#pragma once

#include <memory>

#include "activities/CatalogActivity.h"
#include "network/AiConfiguration.h"

// Lists the models a provider offers and saves the chosen one. Selection is
// reported by finishing without a cancellation result.
class AiModelPickActivity final : public CatalogActivity {
 public:
  AiModelPickActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, AiProvider provider);
  void onEnter() override;
  void onExit() override;

 private:
  static constexpr size_t MAX_MODELS = 128;
  static constexpr size_t ID_BYTES = 129;
  static constexpr size_t LABEL_BYTES = 129;

  const AiProvider provider;
  std::unique_ptr<char[]> ids;
  std::unique_ptr<char[]> labels;
  size_t count = 0;
  bool truncated = false;
  bool cancelRequested = false;

  static bool pollCancel(void* context);
  static bool collectModel(void* context, const char* id, const char* label);
  static void provideRow(void* context, uint16_t index, freeink::ui::ListItem& item);
  int listCount() const override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void startBrowse() override;
  bool hasSearch() const override { return false; }
  void performSearch(const std::string&) override {}
  void downloadFinished(bool) override {}
};

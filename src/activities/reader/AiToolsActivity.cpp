#include "AiToolsActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include "components/CatalogScreens.h"
#include "components/UiAppHelpers.h"

namespace fui = freeink::ui;

AiToolsActivity::AiToolsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("AiTools", renderer, mappedInput) {}

const char* AiToolsActivity::headerTitle() const { return tr(STR_AI_TOOLS); }

void AiToolsActivity::buildScreen(UiScreen& screen) {
  catalogScreenHeader(screen, renderer, headerTitle());
  static fui::ListItem items[ROW_COUNT];
  const StrId labels[ROW_COUNT] = {StrId::STR_AI_CHAT, StrId::STR_AI_EXPLAIN};
  for (int i = 0; i < ROW_COUNT; ++i) {
    items[i] = fui::ListItem{};
    items[i].label = I18N.get(labels[i]);
    items[i].actionValue = static_cast<int16_t>(i);
  }
  fui::ListProps props;
  props.items = items;
  props.count = ROW_COUNT;
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  syncListViewport(screen, props);
  screen.list(props);
}

void AiToolsActivity::activateIndex(const int index) {
  if (index < 0 || index >= ROW_COUNT) return;
  app.clearTapFlash();
  setResult(MenuResult{index});
  finish();
}

void AiToolsActivity::onBackButton() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}

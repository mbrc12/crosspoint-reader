#include "AiProviderListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include "AiModelPickActivity.h"
#include "activities/ActivityManager.h"
#include "components/CatalogScreens.h"
#include "components/UiAppHelpers.h"

namespace fui = freeink::ui;

AiProviderListActivity::AiProviderListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("AiProviders", renderer, mappedInput) {}

void AiProviderListActivity::onEnter() {
  UiListActivity::onEnter();
  AiConfigurationStore::load(configuration);
}

const char* AiProviderListActivity::headerTitle() const { return tr(STR_AI_CHOOSE_PROVIDER); }

void AiProviderListActivity::buildScreen(UiScreen& screen) {
  catalogScreenHeader(screen, renderer, headerTitle());
  static fui::ListItem items[AI_PROVIDER_COUNT];
  for (size_t i = 0; i < AI_PROVIDER_COUNT; ++i) {
    const auto& entry = AI_PROVIDERS[i];
    fui::ListItem& item = items[i];
    item = fui::ListItem{};
    item.label = entry.name;
    // The reason a provider cannot be used, and where to fix it, belong on the
    // row itself: the device has no way to enter a key.
    item.subtitle = aiProviderConfigured(configuration, entry.provider) ? nullptr : tr(STR_AI_NOT_CONFIGURED_HINT);
    item.actionValue = static_cast<int16_t>(i);
    item.enabled = true;
  }
  fui::ListProps props;
  props.items = items;
  props.count = static_cast<uint16_t>(AI_PROVIDER_COUNT);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.maxLines = 1;
  syncListViewport(screen, props);
  screen.list(props);
}

void AiProviderListActivity::activateIndex(const int index) {
  app.clearTapFlash();
  if (index < 0 || index >= static_cast<int>(AI_PROVIDER_COUNT)) return;
  const AiProvider provider = AI_PROVIDERS[index].provider;
  if (!aiProviderConfigured(configuration, provider)) {
    // Nothing to do on the device: the row subtitle already says where a key
    // is entered, and this keeps an unconfigured provider from opening an
    // empty model list.
    requestUpdate();
    return;
  }
  auto activity = makeUniqueNoThrow<AiModelPickActivity>(renderer, mappedInput, provider);
  if (!activity) {
    LOG_ERR("AI", "OOM: model picker");
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult& result) {
    if (result.isCancelled) {
      requestUpdate();
      return;
    }
    finish();
  });
}

void AiProviderListActivity::onBackButton() { finish(); }

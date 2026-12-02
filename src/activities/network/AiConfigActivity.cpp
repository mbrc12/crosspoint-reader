#include "AiConfigActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include "AiModelPickActivity.h"
#include "AiPromptActivity.h"
#include "AiProviderListActivity.h"
#include "activities/ActivityManager.h"
#include "components/CatalogScreens.h"
#include "components/UiAppHelpers.h"
#include "network/AiProviderInfo.h"

namespace fui = freeink::ui;

namespace {
constexpr int ROW_CONFIGURE = 0;
constexpr int ROW_CHOOSE = 1;
constexpr int ROW_DEBUG = 2;
}  // namespace

AiConfigActivity::AiConfigActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("AiConfig", renderer, mappedInput) {}

void AiConfigActivity::onEnter() {
  UiListActivity::onEnter();
  nav.selected = ROW_CHOOSE;
  refresh();
}

void AiConfigActivity::refresh() {
  loadFailed = !AiConfigurationStore::load(configuration);
  if (loadFailed) LOG_ERR("AI", "Could not load AI configuration");
  requestUpdate();
}

const char* AiConfigActivity::headerTitle() const { return tr(STR_AI_CONFIGURATION); }

void AiConfigActivity::buildScreen(UiScreen& screen) {
  catalogScreenHeader(screen, renderer, headerTitle());

  // The saved model is the state this screen exists to show, so it is the
  // subtitle of the row that changes it.
  static char modelLine[96];
  if (loadFailed) {
    snprintf(modelLine, sizeof(modelLine), "%s", tr(STR_AI_CONFIG_UNAVAILABLE));
  } else if (configuration.provider == AiProvider::None) {
    snprintf(modelLine, sizeof(modelLine), "%s", tr(STR_AI_NO_PROVIDER));
  } else if (configuration.model[0] == '\0') {
    snprintf(modelLine, sizeof(modelLine), "%s", tr(STR_AI_NO_MODEL));
  } else {
    snprintf(modelLine, sizeof(modelLine), "%s: %s", aiProviderName(configuration.provider), configuration.model);
  }

  static fui::ListItem items[3];
  items[0] = fui::ListItem{};
  items[0].label = tr(STR_AI_CONFIGURE_MODELS);
  items[0].actionValue = ROW_CONFIGURE;
  items[1] = fui::ListItem{};
  items[1].label = tr(STR_AI_CHOOSE_MODEL);
  items[1].subtitle = modelLine;
  items[1].actionValue = ROW_CHOOSE;
  items[2] = fui::ListItem{};
  items[2].label = tr(STR_AI_DEBUG_STREAM);
  items[2].subtitle = configuration.model[0] ? configuration.model : tr(STR_AI_NO_MODEL);
  items[2].actionValue = ROW_DEBUG;

  fui::ListProps props;
  props.items = items;
  props.count = 3;
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.maxLines = 1;
  syncListViewport(screen, props);
  screen.list(props);
}

void AiConfigActivity::activateIndex(const int index) {
  app.clearTapFlash();
  switch (index) {
    case ROW_CONFIGURE:
      activityManager.goToFileTransfer();
      break;
    case ROW_CHOOSE: {
      auto activity = makeUniqueNoThrow<AiProviderListActivity>(renderer, mappedInput);
      if (!activity) {
        LOG_ERR("AI", "OOM: provider list");
        return;
      }
      startActivityForResult(std::move(activity), [this](const ActivityResult&) { refresh(); });
      break;
    }
    case ROW_DEBUG: {
      if (loadFailed || configuration.provider == AiProvider::None || configuration.model[0] == '\0') return;
      auto activity = makeUniqueNoThrow<AiPromptActivity>(renderer, mappedInput);
      if (!activity) {
        LOG_ERR("AI", "OOM: prompt activity");
        return;
      }
      startActivityForResult(std::move(activity), [](const ActivityResult&) {});
      break;
    }
    default:
      break;
  }
}

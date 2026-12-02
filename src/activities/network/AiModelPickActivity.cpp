#include "AiModelPickActivity.h"

#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <HalMemory.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <cstring>

#include "network/AiModelClient.h"
#include "network/AiProviderInfo.h"

namespace fui = freeink::ui;

AiModelPickActivity::AiModelPickActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                         const AiProvider provider)
    : CatalogActivity("AiModelPick", renderer, mappedInput), provider(provider) {}

void AiModelPickActivity::onEnter() {
  CatalogActivity::onEnter();
  state = State::CHECK_WIFI;
  statusMessage = tr(STR_CHECKING_WIFI);
  checkAndConnectWifi();
}

void AiModelPickActivity::onExit() {
  ids.reset();
  labels.reset();
  CatalogActivity::onExit();
}

bool AiModelPickActivity::pollCancel(void* context) {
  auto& self = *static_cast<AiModelPickActivity*>(context);
  if (!self.cancelRequested) {
    self.mappedInput.update(true);
    self.cancelRequested =
        self.mappedInput.wasReleased(MappedInputManager::Button::Back) || self.mappedInput.wasHomeGesture();
  }
  return self.cancelRequested;
}

bool AiModelPickActivity::collectModel(void* context, const char* id, const char* label) {
  auto& self = *static_cast<AiModelPickActivity*>(context);
  if (self.count == MAX_MODELS) {
    self.truncated = true;
    return true;
  }
  char* idSlot = self.ids.get() + self.count * ID_BYTES;
  char* labelSlot = self.labels.get() + self.count * LABEL_BYTES;
  std::strncpy(idSlot, id, ID_BYTES - 1);
  idSlot[ID_BYTES - 1] = '\0';
  std::strncpy(labelSlot, label, LABEL_BYTES - 1);
  labelSlot[LABEL_BYTES - 1] = '\0';
  ++self.count;
  return true;
}

void AiModelPickActivity::provideRow(void* context, const uint16_t index, fui::ListItem& item) {
  auto& self = *static_cast<AiModelPickActivity*>(context);
  if (index == self.count && self.truncated) {
    item.label = tr(STR_AI_MODELS_TRUNCATED);
    return;
  }
  if (index >= self.count || !self.labels || !self.ids) return;
  item.label = self.labels.get() + index * LABEL_BYTES;
  item.actionValue = static_cast<int16_t>(index);
}

int AiModelPickActivity::listCount() const {
  return state == State::BROWSING ? static_cast<int>(count + (truncated ? 1 : 0)) : 0;
}

void AiModelPickActivity::buildScreen(UiScreen& screen) {
  screenHeader(screen, aiProviderName(provider));
  if (buildStatusScreen(screen)) return;
  if (count == 0) {
    screen.centeredText(tr(STR_NO_ENTRIES), screen.theme().bodyText);
    return;
  }
  fui::ListProps props;
  props.rowProvider = provideRow;
  props.rowProviderCtx = this;
  props.count = static_cast<uint16_t>(listCount());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  syncListViewport(screen, props);
  screen.list(props);
}

void AiModelPickActivity::activateIndex(const int index) {
  app.clearTapFlash();
  if (index < 0 || index >= static_cast<int>(count) || !ids) return;
  auto configuration = makeUniqueNoThrow<AiConfiguration>();
  if (!configuration || !AiConfigurationStore::load(*configuration)) return;
  configuration->provider = provider;
  snprintf(configuration->model, sizeof(configuration->model), "%s", ids.get() + index * ID_BYTES);
  if (!AiConfigurationStore::save(*configuration)) {
    LOG_ERR("AI", "Could not save selected model");
    return;
  }
  LOG_INF("AI", "Selected model %s for %s", configuration->model, aiProviderName(provider));
  ActivityResult result;
  result.isCancelled = false;
  setResult(std::move(result));
  finish();
}

void AiModelPickActivity::startBrowse() {
  beginLoading();
  cancelRequested = false;
  if (auto* cache = renderer.getFontCacheManager()) {
    RenderLock lock;
    cache->releaseSdFontCaches();
  }
  auto configuration = makeUniqueNoThrow<AiConfiguration>();
  if (!configuration || !AiConfigurationStore::load(*configuration) || configuration->provider != provider) {
    fail(StrId::STR_SET_CREDENTIALS_FIRST);
    return;
  }
  auto newIds = makeUniqueNoThrow<char[]>(MAX_MODELS * ID_BYTES);
  auto newLabels = makeUniqueNoThrow<char[]>(MAX_MODELS * LABEL_BYTES);
  if (!newIds || !newLabels) {
    LOG_ERR("AI", "OOM allocating model list");
    fail(StrId::STR_MEMORY_ERROR);
    return;
  }
  ids = std::move(newIds);
  labels = std::move(newLabels);
  count = 0;
  truncated = false;
  const auto heap = HalMemory::getInternalHeap();
  if (heap.freeBytes < HttpDownloader::MIN_TLS_FREE_HEAP + 20000 ||
      heap.largestBlockBytes < HttpDownloader::MIN_TLS_MAX_ALLOC) {
    ids.reset();
    labels.reset();
    fail(StrId::STR_MEMORY_ERROR);
    return;
  }
  int status = 0;
  const auto result = AiModelClient::list(*configuration, collectModel, this, pollCancel, this, status);
  LOG_INF("AI", "Model list result=%d status=%d count=%u", static_cast<int>(result), status,
          static_cast<unsigned>(count));
  if (result == AiModelClient::Result::Cancelled) {
    onGoHome(HomeMenuItem::SETTINGS_MENU);
    return;
  }
  if (result != AiModelClient::Result::Ok) {
    ids.reset();
    labels.reset();
    count = 0;
    fail(result == AiModelClient::Result::NotConfigured ? StrId::STR_SET_CREDENTIALS_FIRST : StrId::STR_AI_LOAD_FAILED);
    return;
  }
  if (truncated) LOG_INF("AI", "Model list limited to %u entries", static_cast<unsigned>(MAX_MODELS));
  if (count == 0) {
    fail(StrId::STR_NO_ENTRIES);
    return;
  }
  {
    RenderLock lock;
    state = State::BROWSING;
  }
  requestUpdate();
}

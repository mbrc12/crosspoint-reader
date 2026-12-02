#include "AiPromptActivity.h"

#include <AiConfiguration.h>
#include <AiProtocol.h>
#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <HalMemory.h>
#include <I18n.h>
#include <Logging.h>
#include <MarkdownText.h>
#include <Memory.h>

#include <algorithm>
#include <vector>

#include "components/CatalogScreens.h"
#include "components/UITheme.h"
#include "network/AiChatClient.h"
#include "network/AiProviderInfo.h"

namespace fui = freeink::ui;

namespace {
// Repaint while text arrives. Full e-ink refreshes take about a second, so a
// faster cadence would slow the transfer without showing more.
constexpr unsigned long STREAM_PAINT_MS = 2000;
}  // namespace

AiPromptActivity::AiPromptActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : CatalogActivity("AiPrompt", renderer, mappedInput) {}

void AiPromptActivity::onEnter() {
  CatalogActivity::onEnter();
  state = State::CHECK_WIFI;
  statusMessage = tr(STR_CHECKING_WIFI);
  checkAndConnectWifi();
}

void AiPromptActivity::onExit() {
  std::string().swap(raw);
  std::string().swap(text);
  std::string().swap(pageText);
  CatalogActivity::onExit();
}

bool AiPromptActivity::pollCancel(void* context) {
  auto& self = *static_cast<AiPromptActivity*>(context);
  if (!self.cancelRequested) {
    self.mappedInput.update(true);
    self.cancelRequested =
        self.mappedInput.wasReleased(MappedInputManager::Button::Back) || self.mappedInput.wasHomeGesture();
  }
  return self.cancelRequested;
}

bool AiPromptActivity::appendDelta(void* context, const char* delta, const size_t length) {
  auto& self = *static_cast<AiPromptActivity*>(context);
  if (self.raw.size() + length > MAX_RAW) return false;
  self.raw.append(delta, length);
  if (self.text.empty()) {
    // Nothing on screen yet: paint the first chunk at once so the answer is
    // visibly arriving rather than appearing complete at the end.
    self.refreshText();
    self.followTail = true;
    self.lastPaint = millis();
    LOG_INF("AI", "Stream paint at %u bytes", static_cast<unsigned>(self.raw.size()));
    self.requestUpdate(true);
    return true;
  }
  if (millis() - self.lastPaint >= STREAM_PAINT_MS) {
    self.lastPaint = millis();
    self.refreshText();
    self.followTail = true;
    LOG_INF("AI", "Stream paint at %u bytes", static_cast<unsigned>(self.raw.size()));
    self.requestUpdate(true);
  }
  return true;
}

void AiPromptActivity::refreshText() { text = markdownToPlainText(raw.data(), raw.size(), MAX_TEXT); }

uint32_t AiPromptActivity::paginate(UiScreen& screen) {
  const fui::Rect band = screen.contentRect();
  const int16_t lineHeight = std::max<int16_t>(1, screen.target().lineHeight(screen.theme().bodyText.font));
  const uint32_t perPage = static_cast<uint32_t>(std::max<int16_t>(1, band.height / lineHeight));

  struct Line {
    uint32_t start;
    uint16_t length;
  };
  std::vector<Line> lines;
  lines.reserve(perPage * 2 + 4);
  const fui::TextStyle style = screen.theme().bodyText;
  fui::textAreaWalk(screen.target(), band.width, text.c_str(), style,
                    [&lines](uint32_t, const fui::TextAreaLine& line) { lines.push_back(Line{line.start, line.len}); });
  const uint32_t pages = lines.empty() ? 1 : (static_cast<uint32_t>(lines.size()) + perPage - 1) / perPage;
  static uint32_t loggedLines = UINT32_MAX;
  static uint32_t loggedPerPage = UINT32_MAX;
  if (loggedLines != lines.size() || loggedPerPage != perPage) {
    loggedLines = static_cast<uint32_t>(lines.size());
    loggedPerPage = perPage;
    LOG_INF("AI", "Layout lines=%u perPage=%u pages=%u width=%d height=%d", loggedLines, static_cast<unsigned>(perPage),
            static_cast<unsigned>(pages), band.width, band.height);
  }
  if (followTail) page = pages - 1;
  if (page >= pages) page = pages - 1;

  // The page is re-emitted line by line: each walked line already fits the
  // width, so rendering them as hard lines reproduces the layout exactly and a
  // page can never be clipped by a stale scroll offset.
  pageText.clear();
  const uint32_t first = page * perPage;
  const uint32_t last = std::min<uint32_t>(first + perPage, static_cast<uint32_t>(lines.size()));
  for (uint32_t i = first; i < last; ++i) {
    pageText.append(text, lines[i].start, lines[i].length);
    pageText.push_back('\n');
  }
  return pages;
}

bool AiPromptActivity::handleButtons() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    onBackButton();
    return true;
  }
  if (state != State::BROWSING) return false;
  const bool next = mappedInput.wasReleased(MappedInputManager::Button::Down) ||
                    mappedInput.wasReleased(MappedInputManager::Button::Right);
  const bool previous = mappedInput.wasReleased(MappedInputManager::Button::Up) ||
                        mappedInput.wasReleased(MappedInputManager::Button::Left);
  if (next && page + 1 < pageCount) {
    followTail = false;
    ++page;
    requestUpdate();
    return true;
  }
  if (previous && page > 0) {
    followTail = false;
    --page;
    requestUpdate();
    return true;
  }
  return next || previous;
}

void AiPromptActivity::buildScreen(UiScreen& screen) {
  catalogScreenHeader(screen, renderer, tr(STR_AI_DEBUG_PROMPT));
  if (buildStatusScreen(screen)) return;
  if (text.empty()) {
    screen.centeredText(raw.empty() ? tr(STR_AI_NO_ANSWER) : tr(STR_AI_SENDING), screen.theme().bodyText);
    return;
  }
  pageCount = paginate(screen);
  fui::TextAreaProps props;
  props.text = pageText.c_str();
  props.style = screen.theme().bodyText;
  props.showCaret = false;
  screen.textArea(props);
}

void AiPromptActivity::drawFooter() {
  char pageTextLabel[24];
  snprintf(pageTextLabel, sizeof(pageTextLabel), "%u/%u", static_cast<unsigned>(page + 1),
           static_cast<unsigned>(pageCount));
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, pageTextLabel, "");
}

void AiPromptActivity::startBrowse() {
  beginLoading();
  statusMessage = tr(STR_AI_SENDING);
  cancelRequested = false;
  followTail = true;
  page = 0;
  pageCount = 1;
  raw.clear();
  text.clear();
  pageText.clear();
  streaming = true;
  if (auto* cache = renderer.getFontCacheManager()) {
    RenderLock lock;
    cache->releaseSdFontCaches();
  }
  auto configuration = makeUniqueNoThrow<AiConfiguration>();
  if (!configuration || !AiConfigurationStore::load(*configuration)) {
    streaming = false;
    fail(StrId::STR_MEMORY_ERROR);
    return;
  }
  if (configuration->provider == AiProvider::None || configuration->model[0] == '\0') {
    streaming = false;
    fail(StrId::STR_AI_NO_MODEL);
    return;
  }
  const auto heap = HalMemory::getInternalHeap();
  if (heap.freeBytes < HttpDownloader::MIN_TLS_FREE_HEAP + 20000 ||
      heap.largestBlockBytes < HttpDownloader::MIN_TLS_MAX_ALLOC) {
    streaming = false;
    fail(StrId::STR_MEMORY_ERROR);
    return;
  }
  ai::Request request;
  request.messages.push_back(ai::Message{true, PROMPT});
  request.sessionId = SESSION_ID;
  int status = 0;
  const auto result = AiChatClient::converse(*configuration, request, appendDelta, this, AiChatClient::ToolHandler{},
                                             pollCancel, this, status);
  streaming = false;
  refreshText();
  LOG_INF("AI", "Prompt result=%d status=%d bytes=%u", static_cast<int>(result), status,
          static_cast<unsigned>(raw.size()));
  if (result == AiChatClient::Result::Cancelled) {
    onGoHome(HomeMenuItem::SETTINGS_MENU);
    return;
  }
  {
    RenderLock lock;
    state = result == AiChatClient::Result::Ok ? State::BROWSING : State::ERROR;
  }
  if (result != AiChatClient::Result::Ok) {
    errorMessage = std::string(tr(STR_AI_REQUEST_FAILED)) + " (" + std::to_string(status) + ")";
  } else {
    LOG_INF("AI", "Answer: %s", raw.c_str());
    // A finished answer is read from the start; the tail only mattered while
    // it was still arriving.
    followTail = false;
    page = 0;
  }
  requestUpdate(true);
}

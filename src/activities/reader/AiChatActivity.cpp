#include "AiChatActivity.h"

#include <AiPrompts.h>
#include <ChatTranscript.h>
#include <Epub.h>
#include <GfxRenderer.h>
#include <HalMemory.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <Utf8.h>
#include <WiFi.h>

#include <algorithm>
#include <climits>
#include <cstring>
#include <utility>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "activities/UiListActivity.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/CatalogScreens.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/AiChatClient.h"
#include "util/AiBookDigest.h"

namespace {
constexpr int ENTRY_BORDER = 1;
constexpr int ENTRY_INSET = 6;
constexpr int TAB_HEIGHT = 36;
constexpr int TAB_COUNT = 3;
constexpr int PRESET_COUNT = 4;
constexpr size_t MAX_STREAM_BYTES = 8192;
constexpr unsigned long STREAM_PAINT_MS = 2000;
constexpr int SCROLL_STEP = 3;

markdown::LayoutOptions layoutOptions(const GfxRenderer& renderer, const int width, const int fontId) {
  markdown::LayoutOptions options;
  options.maxWidth = width;
  options.lineHeight = static_cast<uint16_t>(renderer.getLineHeight(fontId) + 3);
  options.headingExtraHeight = 4;
  return options;
}

EpdFontFamily::Style toFont(const markdown::RunStyle style) {
  switch (style) {
    case markdown::RunStyle::Bold:
      return EpdFontFamily::BOLD;
    case markdown::RunStyle::Italic:
      return EpdFontFamily::ITALIC;
    case markdown::RunStyle::BoldItalic:
      return static_cast<EpdFontFamily::Style>(EpdFontFamily::BOLD | EpdFontFamily::ITALIC);
    default:
      return EpdFontFamily::REGULAR;
  }
}
class AiPresetActivity final : public UiListActivity {
 public:
  AiPresetActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : UiListActivity("AiPresets", renderer, mappedInput) {}

 private:
  int listCount() const override { return PRESET_COUNT; }
  const char* headerTitle() const override { return tr(STR_AI_PRESETS); }

  void buildScreen(UiScreen& screen) override {
    namespace fui = freeink::ui;
    catalogScreenHeader(screen, renderer, headerTitle());
    static fui::ListItem items[PRESET_COUNT];
    const StrId labels[PRESET_COUNT] = {StrId::STR_AI_RECAP, StrId::STR_AI_BRIEF_RECAP, StrId::STR_AI_CHARACTERS,
                                        StrId::STR_AI_THEME};
    for (int i = 0; i < PRESET_COUNT; ++i) {
      items[i] = fui::ListItem{};
      items[i].label = I18N.get(labels[i]);
      items[i].actionValue = static_cast<int16_t>(i);
    }
    fui::ListProps props;
    props.items = items;
    props.count = PRESET_COUNT;
    props.action = ACTION_ROW;
    props.inputMask = fui::InputTouch;
    syncListViewport(screen, props);
    screen.list(props);
  }

  void activateIndex(const int index) override {
    if (index < 0 || index >= PRESET_COUNT) return;
    app.clearTapFlash();
    setResult(MenuResult{index});
    finish();
  }

  void onBackButton() override {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
  }
};
}  // namespace

AiChatActivity::AiChatActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Epub& epub,
                               const uint16_t chapter, const uint32_t charOffset)
    : Activity("AiChat", renderer, mappedInput), epub(epub), chapter(chapter), charOffset(charOffset) {}

AiChatActivity::~AiChatActivity() = default;

std::string AiChatActivity::transcriptPath() const { return epub.getCachePath() + "/ai_chat.json"; }

void AiChatActivity::onEnter() {
  Activity::onEnter();
  chatFont = SETTINGS.getReaderFontId();
  ai::prompt::loadOverrides();
  loadTranscript();

  // Indexing happens here, not when the book is opened: this is where the
  // reader asked for AI, so the wait and any failure belong on this screen.
  if (!ai::hasBookDigest(epub)) {
    state = State::Indexing;
    requestUpdateAndWait();
    const bool indexed = ai::buildBookDigest(epub);
    state = State::Idle;
    if (!indexed) {
      state = State::Error;
      errorText = tr(STR_AI_INDEX_FAILED);
      LOG_ERR("AICHAT", "Indexing this book failed");
    }
    layoutDirty = true;
  }

  openDigest();
  layoutDirty = true;
  scrollLine = INT_MAX;
  requestUpdateAndWait();

  if (!explainPrompt.empty() && state != State::Error) {
    const std::string prompt = std::move(explainPrompt);
    explainPrompt.clear();
    ask(prompt.c_str());
  }
}

void AiChatActivity::onExit() {
  saveTranscript();
  std::string().swap(streamed);
  lines.clear();
  lines.shrink_to_fit();
  tools.reset();
  digest.reset();
  // close() asserts on a handle that was never opened, which is the normal case
  // for a book without a digest.
  if (indexFile.isOpen()) indexFile.close();
  if (textFile.isOpen()) textFile.close();
  Activity::onExit();
}

void AiChatActivity::loadTranscript() {
  messages.clear();
  transcriptLoadFailed = false;
  HalFile file;
  if (!Storage.openFileForRead("AICHAT", transcriptPath(), file)) return;
  const size_t size = file.size();
  if (size == 0 || size > aichat::MAX_FILE_BYTES) {
    file.close();
    transcriptLoadFailed = true;
    state = State::Error;
    errorText = tr(STR_AI_LOAD_CHAT_FAILED);
    return;
  }
  std::string json;
  json.resize(size);
  const int read = file.read(json.data(), static_cast<int>(size));
  file.close();
  if (read != static_cast<int>(size) || !aichat::parse(json.data(), json.size(), messages)) {
    transcriptLoadFailed = true;
    state = State::Error;
    errorText = tr(STR_AI_LOAD_CHAT_FAILED);
    LOG_ERR("AICHAT", "Cannot read the saved chat");
  }
}

bool AiChatActivity::saveTranscript() {
  if (transcriptLoadFailed) return false;
  const std::string json = aichat::serialize(messages);
  if (json.empty()) return false;
  const std::string path = transcriptPath();
  const std::string temporary = path + ".tmp";
  HalFile file;
  if (!Storage.openFileForWrite("AICHAT", temporary, file)) {
    LOG_ERR("AICHAT", "Cannot write the transcript");
    return false;
  }
  const size_t written = file.write(reinterpret_cast<const uint8_t*>(json.data()), json.size());
  file.close();
  if (written != json.size()) {
    // A partial file would be rejected on the next load, losing the whole chat.
    LOG_ERR("AICHAT", "Short transcript write: %u of %u", static_cast<unsigned>(written),
            static_cast<unsigned>(json.size()));
    Storage.remove(temporary.c_str());
    return false;
  }
  if (!Storage.replaceFile(temporary.c_str(), path.c_str())) {
    LOG_ERR("AICHAT", "Cannot replace the transcript");
    Storage.remove(temporary.c_str());
    return false;
  }
  return true;
}

// The digest keeps the model inside the part of the book the reader has
// reached, so it cannot describe events that have not happened yet.
void AiChatActivity::openDigest() {
  if (!ai::hasBookDigest(epub)) {
    // Opening a book with AI configured builds it, so reaching here means that
    // failed. Say so rather than answering with no book text at all.
    LOG_ERR("AICHAT", "This book has no AI digest");
    state = State::Error;
    errorText = tr(STR_AI_NO_DIGEST);
    return;
  }
  if (!Storage.openFileForRead("AICHAT", epub.getCachePath() + "/ai_index.bin", indexFile) ||
      !Storage.openFileForRead("AICHAT", epub.getCachePath() + "/ai_text.bin", textFile)) {
    LOG_ERR("AICHAT", "Cannot open the digest files");
    if (indexFile.isOpen()) indexFile.close();
    if (textFile.isOpen()) textFile.close();
    return;
  }
  auto opened = makeUniqueNoThrow<bookdigest::BookDigest>(indexFile, textFile);
  if (!opened || !opened->open()) {
    LOG_ERR("AICHAT", "Digest header rejected");
    if (indexFile.isOpen()) indexFile.close();
    if (textFile.isOpen()) textFile.close();
    state = State::Error;
    errorText = tr(STR_AI_NO_DIGEST);
    return;
  }
  digest = std::move(opened);
  // Batch multiple chapters and ranges in one tool call. With PSRAM, results can
  // be large; without it, the request still has to fit beside TLS.
  ai::ToolLimits limits;
  if (HalMemory::getPsramHeap().totalBytes > 0) {
    limits.maxRangesPerCall = 32;
    limits.maxResultBytes = 512 * 1024;
    limits.maxRangeChars = 16 * 1024;
  }
  tools = makeUniqueNoThrow<ai::ToolRunner>(*digest, ai::Boundary{chapter, charOffset}, limits);
}

int AiChatActivity::measureWidth(const char* text, const size_t length, const markdown::RunStyle style) const {
  // getTextWidth needs a NUL-terminated string; words are short, so a stack
  // buffer covers them and only an unusually long token reaches the heap.
  char buffer[64];
  if (length < sizeof(buffer)) {
    memcpy(buffer, text, length);
    buffer[length] = '\0';
    return renderer.getTextWidth(chatFont, buffer, toFont(style));
  }
  const std::string copy(text, strnlen(text, length));
  return renderer.getTextWidth(chatFont, copy.c_str(), toFont(style));
}

uint16_t AiChatActivity::measureTrampoline(void* context, const char* text, const size_t length,
                                           const markdown::RunStyle style) {
  return static_cast<uint16_t>(static_cast<AiChatActivity*>(context)->measureWidth(text, length, style));
}

// Lays out every saved message, newest last, and keeps only the tail that still
// fits the line budget: an old chat must not push the live answer off the pane.
void AiChatActivity::rebuildLines() {
  lines.clear();
  const int paneWidth = renderer.getScreenWidth() - 2 * (ENTRY_BORDER + ENTRY_INSET);
  const auto options = layoutOptions(renderer, std::max(80, paneWidth), chatFont);

  markdown::Document document;
  markdown::Layout layout;
  for (size_t i = 0; i < messages.size(); ++i) {
    const auto& message = messages[i];
    if (!markdown::parse(message.text.data(), message.text.size(), document)) continue;
    if (!markdown::layout(document, options, measureTrampoline, this, layout)) continue;
    for (auto& line : layout.lines) {
      lines.push_back(ChatLine{std::move(line), static_cast<uint16_t>(i), message.fromUser, false, false});
    }
  }
  if (lines.size() > MAX_LINES) lines.erase(lines.begin(), lines.end() - MAX_LINES);
  for (size_t i = 0; i < lines.size(); ++i) {
    lines[i].first = i == 0 || lines[i - 1].entry != lines[i].entry;
    lines[i].last = i + 1 == lines.size() || lines[i + 1].entry != lines[i].entry;
  }
}

// The answer being streamed is drawn below the saved transcript, rebuilt from
// the buffer each repaint because it grows.
void AiChatActivity::appendLiveLines() {
  if (streamed.empty()) return;
  const int paneWidth = renderer.getScreenWidth() - 2 * (ENTRY_BORDER + ENTRY_INSET);
  const auto options = layoutOptions(renderer, std::max(80, paneWidth), chatFont);
  markdown::Document document;
  markdown::Layout layout;
  if (!markdown::parse(streamed.data(), streamed.size(), document)) return;
  if (!markdown::layout(document, options, measureTrampoline, this, layout)) return;
  const auto entry = static_cast<uint16_t>(messages.size());
  const size_t start = lines.size();
  for (auto& line : layout.lines) {
    lines.push_back(ChatLine{std::move(line), entry, false, false, false});
  }
  for (size_t i = start; i < lines.size(); ++i) {
    lines[i].first = i == 0 || lines[i - 1].entry != lines[i].entry;
    lines[i].last = i + 1 == lines.size() || lines[i + 1].entry != lines[i].entry;
  }
}

bool AiChatActivity::appendDelta(void* context, const char* text, const size_t length) {
  auto& self = *static_cast<AiChatActivity*>(context);
  bool repaint = false;
  {
    RenderLock lock(self);
    if (length > MAX_STREAM_BYTES - self.streamed.size()) {
      self.answerLimitReached = true;
      return false;
    }
    const bool first = self.streamed.empty();
    self.streamed.append(text, length);
    self.toolStatus.clear();
    self.layoutDirty = true;
    const unsigned long now = millis();
    if (first || now - self.lastStreamPaint >= STREAM_PAINT_MS) {
      self.lastStreamPaint = now;
      repaint = true;
    }
  }
  if (repaint) self.requestUpdate(true);
  return true;
}

// The model cannot locate itself in the book from the chapter list alone, so the
// prompt states the reader's position and what is available around it.
std::string AiChatActivity::positionPrompt() const {
  char line[192];
  std::string prompt;
  if (digest) {
    bookdigest::ChapterInfo info;
    if (digest->chapter(chapter, info)) {
      snprintf(line, sizeof(line),
               "\n\nThe reader is at chapter %u of %u (0-based), titled \"%s\", and has read up to character %u of "
               "it. Chapters before this one are fully available; later chapters are not. Start from the reader's "
               "position and read earlier chapters only when the question needs them.",
               static_cast<unsigned>(chapter), static_cast<unsigned>(digest->chapterCount()), info.title.c_str(),
               static_cast<unsigned>(charOffset));
      prompt = line;
    }
  }
  if (prompt.empty()) {
    snprintf(line, sizeof(line), "\n\nThe reader is at chapter %u (0-based). Later chapters are not available.",
             static_cast<unsigned>(chapter));
    prompt = line;
  }
  if (!explainPassage.empty()) {
    prompt += ai::prompt::EXPLAIN_PASSAGE_PREFIX;
    prompt += explainPassage;
    prompt += ai::prompt::EXPLAIN_PASSAGE_SUFFIX;
  }
  return prompt;
}

bool AiChatActivity::runTools(void* context, const AiToolCalls& calls, std::vector<ai::ToolResult>& results) {
  auto& self = *static_cast<AiChatActivity*>(context);
  std::string status = tr(STR_AI_USING_TOOL);
  if (calls.count() > 0) {
    const auto& call = calls.call(0);
    if (strcmp(call.name, "list_chapters") == 0) {
      status = tr(STR_AI_LISTING_CHAPTERS);
    } else if (strcmp(call.name, "read_ranges") == 0) {
      status = tr(STR_AI_READING_BOOK);
      JsonDocument arguments;
      if (self.digest && deserializeJson(arguments, call.arguments) == DeserializationError::Ok &&
          arguments["ranges"][0]["chapter"].is<uint16_t>()) {
        // Count distinct chapters so a batch reads as one status, not N calls.
        uint16_t chapters[32];
        size_t chapterCount = 0;
        for (const JsonObject range : arguments["ranges"].as<JsonArray>()) {
          if (!range["chapter"].is<uint16_t>()) continue;
          const uint16_t value = range["chapter"].as<uint16_t>();
          bool seen = false;
          for (size_t i = 0; i < chapterCount; ++i) seen = seen || chapters[i] == value;
          if (!seen && chapterCount < std::size(chapters)) chapters[chapterCount++] = value;
        }
        if (chapterCount > 1) {
          char label[64];
          snprintf(label, sizeof(label), tr(STR_AI_READING_CHAPTERS), static_cast<unsigned>(chapterCount));
          status = label;
        } else {
          const uint16_t chapter = arguments["ranges"][0]["chapter"].as<uint16_t>();
          bookdigest::ChapterInfo info;
          // Do not reveal the title of a chapter beyond the reader's boundary.
          if (chapter <= self.chapter && self.digest->chapter(chapter, info) && !info.title.empty()) {
            const auto* start = reinterpret_cast<const unsigned char*>(info.title.c_str());
            const auto* end = start;
            for (unsigned i = 0; i < 10 && *end != '\0'; ++i) utf8NextCodepoint(&end);
            info.title.resize(static_cast<size_t>(end - start));
            char label[96];
            snprintf(label, sizeof(label), tr(STR_AI_READING_NAMED_CHAPTER), info.title.c_str());
            status = label;
          }
        }
      }
    }
  }
  {
    RenderLock lock(self);
    self.toolStatus = std::move(status);
    self.layoutDirty = true;
  }
  self.requestUpdateAndWait();
  std::vector<ai::ToolOutput> outputs;
  if (!self.tools || !self.tools->run(calls, outputs)) return false;
  results.reserve(outputs.size());
  for (size_t i = 0; i < outputs.size(); ++i) {
    const auto& call = calls.call(i);
    auto& output = outputs[i];
    ai::ToolResult result;
    result.callId = call.id;
    result.name = call.name;
    result.isError = strstr(output.data(), "\"error\"") != nullptr;
    if (output.psram) {
      result.psramContent = std::move(output.psram);
      result.psramSize = output.psramSize;
    } else {
      result.content = std::move(output.text);
    }
    results.push_back(std::move(result));
  }
  return true;
}

bool AiChatActivity::pollCancel(void* context) {
  auto& self = *static_cast<AiChatActivity*>(context);
  if (self.state != State::Streaming) return false;
  self.mappedInput.update(true);
  return self.mappedInput.wasReleased(MappedInputManager::Button::Back);
}

void AiChatActivity::ask(const char* query) {
  if (streaming() || query == nullptr || query[0] == '\0') return;
  if (!tools) {
    // Without a digest the model can only guess, which is worse than saying no.
    state = State::Error;
    errorText = tr(STR_AI_NO_DIGEST);
    requestUpdateAndWait();
    return;
  }
  AiConfiguration configuration;
  if (!AiConfigurationStore::load(configuration) || configuration.provider == AiProvider::None ||
      configuration.model[0] == '\0') {
    state = State::Error;
    errorText = tr(STR_AI_NOT_CONFIGURED_HINT);
    requestUpdateAndWait();
    return;
  }

  if (WiFi.status() != WL_CONNECTED || WiFi.localIP() == IPAddress(0, 0, 0, 0)) {
    pendingQuery = query;
    auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
    if (!wifi) {
      pendingQuery.clear();
      state = State::Error;
      errorText = tr(STR_MEMORY_ERROR);
      requestUpdate();
      return;
    }
    startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
      if (result.isCancelled || WiFi.status() != WL_CONNECTED || WiFi.localIP() == IPAddress(0, 0, 0, 0)) {
        pendingQuery.clear();
        state = State::Error;
        errorText = tr(STR_WIFI_CONN_FAILED);
        requestUpdate();
        return;
      }
      std::string query = std::move(pendingQuery);
      pendingQuery.clear();
      ask(query.c_str());
    });
    return;
  }

  ai::Request request;
  request.system = std::string(ai::prompt::systemPrompt()) + positionPrompt();
  request.sessionId = "crosspoint-reader";
  {
    RenderLock lock(*this);
    messages.push_back(aichat::Message{true, query});
    aichat::trim(messages);
    request.messages.reserve(messages.size());
    for (const auto& message : messages) {
      request.messages.push_back(ai::Message{message.fromUser, message.text});
    }
    streamed.clear();
    toolStatus.clear();
    errorText.clear();
    lastStreamPaint = 0;
    answerLimitReached = false;
    layoutDirty = true;
    state = State::Streaming;
  }
  requestUpdateAndWait();

  AiChatClient::ToolHandler handler;
  if (tools) {
    handler.run = runTools;
    handler.context = this;
  }

  int status = 0;
  const auto result =
      AiChatClient::converse(configuration, request, appendDelta, this, handler, pollCancel, this, status);

  {
    RenderLock lock(*this);
    state = State::Idle;
    if (result != AiChatClient::Result::Ok) {
      state = State::Error;
      if (answerLimitReached) {
        errorText = tr(STR_AI_ANSWER_LIMIT);
      } else if (result == AiChatClient::Result::Cancelled) {
        errorText = tr(STR_CANCELLED);
      } else {
        if (result == AiChatClient::Result::HttpError) {
          errorText = std::string(tr(STR_AI_CHAT_HTTP_ERROR)) + " (" + std::to_string(status) + ")";
        } else if (result == AiChatClient::Result::ToolRoundsExceeded) {
          errorText = tr(STR_AI_CHAT_TOOL_LIMIT);
        } else if (result == AiChatClient::Result::InvalidResponse) {
          errorText = tr(STR_AI_CHAT_INVALID_RESPONSE);
        } else if (result == AiChatClient::Result::OutOfMemory) {
          errorText = tr(STR_MEMORY_ERROR);
        } else {
          errorText = tr(STR_AI_CHAT_FAILED);
        }
      }
      LOG_ERR("AICHAT", "Turn failed: result %d, HTTP %d", static_cast<int>(result), status);
    }
    if (result == AiChatClient::Result::Ok && !streamed.empty()) {
      messages.push_back(aichat::Message{false, streamed});
      streamed.clear();
    }
    // Keep failed partial text on screen, but do not save it as a complete answer.
    aichat::trim(messages);
    layoutDirty = true;
    scrollLine = INT_MAX;
  }
  if (!saveTranscript()) {
    RenderLock lock(*this);
    state = State::Error;
    errorText = tr(STR_AI_SAVE_FAILED);
  }
  requestUpdateAndWait();
}

bool AiChatActivity::scrollBy(const int lines) {
  // `lineCount` comes from the render pass; the loop task must not touch the
  // line vector, which the render task rewrites.
  const int limit = std::max(0, lineCount - 1);
  const int next = std::clamp(scrollLine + lines, 0, limit);
  if (next == scrollLine) return false;
  scrollLine = next;
  return true;
}

bool AiChatActivity::handleTabTap(const int x, const int y) {
  const int barTop = renderer.getScreenHeight() - TAB_HEIGHT - UITheme::getInstance().getMetrics().buttonHintsHeight;
  if (y < barTop || y >= barTop + TAB_HEIGHT) return false;
  const int cellWidth = renderer.getScreenWidth() / TAB_COUNT;
  const int index = std::clamp(x / cellWidth, 0, TAB_COUNT - 1);
  const auto tapped = static_cast<Tab>(index);
  if (tapped != tab) {
    tab = tapped;
    return true;
  }
  switch (tab) {
    case Tab::Clear:
      clearAll();
      return true;
    case Tab::Preset:
      openPresets();
      return true;
    case Tab::Custom:
      openCustomPrompt();
      return true;
  }
  return false;
}

void AiChatActivity::openPresets() {
  auto activity = makeUniqueNoThrow<AiPresetActivity>(renderer, mappedInput);
  if (!activity) {
    LOG_ERR("AICHAT", "OOM: preset menu");
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult& result) {
    if (result.isCancelled) return;
    const auto* choice = std::get_if<MenuResult>(&result.data);
    if (!choice) return;
    switch (choice->action) {
      case 0:
        ask(ai::prompt::recapPrompt());
        break;
      case 1:
        ask(ai::prompt::briefRecapPrompt());
        break;
      case 2:
        ask(ai::prompt::charactersPrompt());
        break;
      case 3:
        ask(ai::prompt::themePrompt());
        break;
    }
  });
}

void AiChatActivity::openCustomPrompt() {
  auto keyboard =
      makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_AI_ASK), "", 400, InputType::Text);
  if (!keyboard) {
    LOG_ERR("AICHAT", "OOM: prompt keyboard");
    return;
  }
  startActivityForResult(std::move(keyboard), [this](const ActivityResult& result) {
    if (result.isCancelled) {
      requestUpdate();
      return;
    }
    const std::string& prompt = std::get<KeyboardResult>(result.data).text;
    if (!prompt.empty()) ask(prompt.c_str());
  });
}

void AiChatActivity::clearAll() {
  {
    RenderLock lock(*this);
    messages.clear();
    transcriptLoadFailed = false;
    streamed.clear();
    toolStatus.clear();
    errorText.clear();
    lines.clear();
    scrollLine = 0;
    layoutDirty = true;
  }
  if (!saveTranscript()) {
    RenderLock lock(*this);
    state = State::Error;
    errorText = tr(STR_AI_SAVE_FAILED);
  }
  requestUpdateAndWait();
}

// Returns true when the screen has to be repainted.
bool AiChatActivity::handleInput() {
  if (mappedInput.hasTouch()) {
    int tapX = 0;
    int tapY = 0;
    if (mappedInput.wasScreenTapped(tapX, tapY) && handleTabTap(tapX, tapY)) return true;
    const auto swipe = mappedInput.wasSwipe();
    if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
      return scrollBy(swipe == MappedInputManager::SwipeDir::Up ? SCROLL_STEP : -SCROLL_STEP);
    }
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (streaming()) return false;  // the request polls Back to cancel itself
    finish();
    return false;
  }
  if (streaming()) return false;

  bool changed = false;
  if (mappedInput.wasReleased(MappedInputManager::Button::Left)) {
    tab = static_cast<Tab>((static_cast<uint8_t>(tab) + TAB_COUNT - 1) % TAB_COUNT);
    changed = true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    tab = static_cast<Tab>((static_cast<uint8_t>(tab) + 1) % TAB_COUNT);
    changed = true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Up)) changed |= scrollBy(-SCROLL_STEP);
  if (mappedInput.wasReleased(MappedInputManager::Button::Down)) changed |= scrollBy(SCROLL_STEP);
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    changed = true;
    switch (tab) {
      case Tab::Clear:
        clearAll();
        break;
      case Tab::Preset:
        openPresets();
        break;
      case Tab::Custom:
        openCustomPrompt();
        break;
    }
  }
  return changed;
}

void AiChatActivity::loop() {
  if (handleInput()) requestUpdate();
}

void AiChatActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  renderer.clearScreen();
  const int width = renderer.getScreenWidth();

  const char* status = state == State::Indexing ? tr(STR_AI_INDEXING)
                       : streaming()            ? (toolStatus.empty() ? tr(STR_AI_SENDING) : toolStatus.c_str())
                                                : nullptr;
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, width, metrics.headerHeight}, tr(STR_AI_CHAT), status);
  drawPane();
  drawTabs();

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), streaming() ? "" : tr(STR_AI_SEND), "<", ">");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}

void AiChatActivity::drawPane() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int width = renderer.getScreenWidth();
  const int top = metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing;
  const int bottom = renderer.getScreenHeight() - TAB_HEIGHT - metrics.buttonHintsHeight - metrics.verticalSpacing;
  const int lineHeight = renderer.getLineHeight(chatFont) + 3;

  // Laying out the transcript means parsing every saved message, so it happens
  // only when the content changed. A repaint for a tab highlight reuses the last
  // layout.
  if (layoutDirty) {
    rebuildLines();
    appendLiveLines();
    lineCount = static_cast<int>(lines.size());
    layoutDirty = false;
  }
  const int visible = std::max(1, (bottom - top) / lineHeight);
  // While an answer arrives the pane stays at the bottom, so text is not written
  // below the fold; once the reader scrolls, their position is left alone.
  const int maxScroll = std::max(0, static_cast<int>(lines.size()) - visible);
  if (streaming()) {
    scrollLine = maxScroll;
  } else {
    scrollLine = std::clamp(scrollLine, 0, maxScroll);
  }

  if (lines.empty()) {
    const char* message = state == State::Indexing ? tr(STR_AI_INDEXING)
                          : state == State::Error  ? errorText.c_str()
                                                   : tr(STR_AI_CHAT_EMPTY);
    const int y = top + (bottom - top) / 2;
    UITheme::drawCenteredText(renderer, Rect{0, y, width, lineHeight}, chatFont, y, message);
  }

  int y = top;
  for (size_t i = static_cast<size_t>(std::max(0, scrollLine)); i < lines.size(); ++i) {
    const auto& chatLine = lines[i];
    if (y > bottom) break;
    if (chatLine.fromUser && y + lineHeight <= bottom) {
      renderer.fillRectDither(0, y, width, lineHeight, Color::LightGray);
    }
    const int left = ENTRY_BORDER;
    int x = left + ENTRY_INSET + chatLine.line.indent;
    for (const auto& word : chatLine.line.words) {
      // A word that would end past the edge is dropped rather than drawn at a
      // position the renderer refuses.
      if (x + word.width > width - left) break;
      if (y >= top) renderer.drawText(chatFont, x, y, word.text.c_str(), true, toFont(word.style));
      x += word.width;
    }
    y += lineHeight;
    if (chatLine.last && y < bottom) {
      renderer.fillRect(0, y, width, ENTRY_BORDER, true);
      y += ENTRY_BORDER;
    }
  }

  if (state == State::Error && !errorText.empty()) {
    renderer.drawText(chatFont, 8, bottom - renderer.getLineHeight(chatFont), errorText.c_str());
  }
}

void AiChatActivity::drawTabs() {
  const int width = renderer.getScreenWidth();
  const int barTop = renderer.getScreenHeight() - TAB_HEIGHT - UITheme::getInstance().getMetrics().buttonHintsHeight;
  const int cellWidth = width / TAB_COUNT;
  // tr() expands to StrId::<argument>, so the ids stay in a table read by
  // I18N.get() rather than passed through the macro.
  const StrId labels[TAB_COUNT] = {StrId::STR_AI_CLEAR, StrId::STR_AI_PRESET, StrId::STR_CUSTOM};
  renderer.drawLine(0, barTop, width - 1, barTop, true);
  for (int i = 0; i < TAB_COUNT; ++i) {
    const int left = i * cellWidth;
    const bool active = static_cast<uint8_t>(tab) == i;
    if (active) renderer.fillRect(left, barTop + 1, cellWidth, TAB_HEIGHT - 1, true);
    const char* label = I18N.get(labels[i]);
    const int textWidth = renderer.getTextWidth(UI_10_FONT_ID, label);
    renderer.drawText(UI_10_FONT_ID, left + (cellWidth - textWidth) / 2,
                      barTop + (TAB_HEIGHT - renderer.getLineHeight(UI_10_FONT_ID)) / 2, label, !active);
  }
}

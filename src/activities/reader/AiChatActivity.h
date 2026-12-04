#pragma once

#include <AiConfiguration.h>
#include <AiProtocol.h>
#include <AiToolRunner.h>
#include <BookDigest.h>
#include <ChatTranscript.h>
#include <HalStorage.h>
#include <MarkdownDocument.h>
#include <MarkdownLayout.h>

#include <memory>
#include <string>
#include <vector>

#include "activities/Activity.h"

class Epub;

// The book chat: a scrollable pane of user and assistant entries over one saved
// transcript, with a preset bar (Clear, Preset, Custom). Answers are
// laid out as Markdown once complete; the live answer streams into the pane.
class AiChatActivity final : public Activity {
 public:
  AiChatActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Epub& epub, uint16_t chapter,
                 uint32_t charOffset);
  // Sends `prompt` as the first question once the transcript is open, with
  // `passage` given to the model as the text under discussion.
  void setExplainRequest(std::string prompt, std::string passage) {
    explainPrompt = std::move(prompt);
    explainPassage = std::move(passage);
  }
  ~AiChatActivity() override;

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return streaming() || state == State::Indexing; }

 private:
  enum class State : uint8_t { Idle, Indexing, Streaming, Error };
  enum class Tab : uint8_t { Clear, Preset, Custom };

  // One drawn line, tagged with the entry it belongs to so the border box can
  // be drawn per entry rather than per line.
  struct ChatLine {
    markdown::Line line;
    uint16_t entry = 0;
    bool fromUser = false;
    bool first = false;
    bool last = false;
  };

  static constexpr size_t MAX_LINES = 900;

  Epub& epub;
  const uint16_t chapter;
  const uint32_t charOffset;

  std::vector<aichat::Message> messages;
  std::vector<ChatLine> lines;
  std::string streamed;
  std::string toolStatus;
  std::string pendingQuery;
  std::string explainPrompt;
  std::string explainPassage;
  std::string errorText;
  State state = State::Idle;
  Tab tab = Tab::Preset;
  int scrollLine = 0;
  int chatFont = 0;
  // Line count from the last render pass; the loop task reads only this.
  int lineCount = 0;
  unsigned long lastStreamPaint = 0;
  bool answerLimitReached = false;
  bool transcriptLoadFailed = false;

  HalFile indexFile;
  HalFile textFile;
  std::unique_ptr<bookdigest::BookDigest> digest;
  std::unique_ptr<ai::ToolRunner> tools;

  bool streaming() const { return state == State::Streaming; }
  // Set whenever the transcript or the live answer changes; the line layout is
  // rebuilt only then.
  bool layoutDirty = true;
  std::string transcriptPath() const;
  void loadTranscript();
  bool saveTranscript();
  void openDigest();
  std::string positionPrompt() const;
  void rebuildLines();
  void appendLiveLines();
  void ask(const char* query);
  void openCustomPrompt();
  void openPresets();
  void clearAll();
  bool handleInput();
  bool scrollBy(int lines);
  bool handleTabTap(int x, int y);
  void drawPane();
  void drawTabs();
  int measureWidth(const char* text, size_t length, markdown::RunStyle style) const;
  static uint16_t measureTrampoline(void* context, const char* text, size_t length, markdown::RunStyle style);
  static bool appendDelta(void* context, const char* text, size_t length);
  static bool runTools(void* context, const AiToolCalls& calls, std::vector<ai::ToolResult>& results);
  static bool pollCancel(void* context);
};

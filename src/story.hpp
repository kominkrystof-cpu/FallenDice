#pragma once

#include <map>
#include <string>
#include <vector>

namespace fd {

// ---------------------------------------------------------------------------
// Flags
//
// Flags are small integers so a single map covers booleans (0 / 1), counters
// ("trust_innkeeper" +1) and equality checks.
// ---------------------------------------------------------------------------

using FlagMap = std::map<std::string, int>;

int flagValue(const FlagMap& flags, const std::string& name);

// A condition such as {"flag": "has_lantern"} or {"flag": "trust", ">=": 2}.
struct Condition {
    enum class Kind { Flag, Not, All, Any };
    enum class Compare {
        Truthy,
        GreaterEqual,
        Greater,
        LessEqual,
        Less,
        Equal,
        NotEqual,
    };

    Kind kind = Kind::Flag;
    std::string flag;
    Compare compare = Compare::Truthy;
    int value = 0;
    std::vector<Condition> children;
};

bool conditionMet(const Condition& condition, const FlagMap& flags);
std::string describeCondition(const Condition& condition);

// One flag mutation. Relative changes come from strings such as "+1".
struct FlagOp {
    std::string flag;
    int value = 0;
    bool relative = false;
};

void applyFlagOps(const std::vector<FlagOp>& ops, FlagMap& flags);

// ---------------------------------------------------------------------------
// Story data
// ---------------------------------------------------------------------------

struct StoryLine {
    std::string speaker;
    std::string text;
};

struct StoryChoice {
    std::string text;
    // Fully-qualified "chapter:scene", or empty when the choice ends the story.
    std::string target;
    bool hasRequirement = false;
    Condition requirement;
    std::vector<FlagOp> setFlags;
    std::string journal;
};

struct StoryScene {
    std::string key; // "chapter:scene" (chapter id is empty for inline stories)
    std::string id;
    std::string chapterId;
    std::string sourceFile; // chapter file, for diagnostics
    std::string background;
    std::string grassMask;
    bool hasMusic = false;
    std::string music;
    float musicVolume = 0.45f;
    float musicFadeSeconds = 0.8f;
    std::vector<StoryLine> lines;
    std::vector<StoryChoice> choices;
    std::vector<FlagOp> onEnterSet;
    std::string onEnterJournal;
    // Fully-qualified target for scenes without choices; empty ends the story.
    std::string target;
};

struct StoryChapter {
    std::string id;
    std::string file;
    std::string title;
};

class Story {
public:
    // Loads a story JSON (with chapters or inline scenes) and validates it.
    // Problems are appended to messages(): errors mean the story is unusable,
    // warnings are recoverable. Missing images are reported but not fatal.
    bool load(const std::string& path);

    const std::vector<std::string>& messages() const { return messages_; }
    bool hasErrors() const { return errors_ > 0; }
    int errorCount() const { return errors_; }
    int warningCount() const { return warnings_; }

    const StoryScene* find(const std::string& key) const;
    const StoryScene* startScene() const;
    const std::vector<StoryScene>& scenes() const { return scenes_; }
    const std::vector<StoryChapter>& chapters() const { return chapters_; }

    int chapterIndex(const std::string& chapterId) const;
    int speakerPitch(const std::string& speaker) const;

private:
    void addMessage(bool error, const std::string& text);

    std::vector<StoryScene> scenes_;
    std::vector<StoryChapter> chapters_;
    std::map<std::string, int> speakers_;
    std::vector<std::string> messages_;
    std::string startKey_;
    int errors_ = 0;
    int warnings_ = 0;
};

} // namespace fd

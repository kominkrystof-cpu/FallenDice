#include "story.hpp"

#include "json.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>

namespace fd {
namespace {

using json = nlohmann::json;

struct Diagnostics {
    std::vector<std::string> errors;
    std::vector<std::string> warnings;

    void error(std::string text) { errors.push_back(std::move(text)); }
    void warn(std::string text) { warnings.push_back(std::move(text)); }
};

bool fileExists(const std::string& path) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return false;
    }
    std::fclose(file);
    return true;
}

bool readFile(const std::string& path, std::string& text) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return false;
    }
    char buffer[8192];
    text.clear();
    std::size_t read = 0;
    while ((read = std::fread(buffer, 1, sizeof(buffer), file)) > 0) {
        text.append(buffer, read);
    }
    std::fclose(file);
    return true;
}

std::string directoryOf(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
}

std::string resolveSibling(const std::string& directory, const std::string& path) {
    if (path.empty() || !directory.empty()) {
        return directory + path;
    }
    return path;
}

std::string qualifyTarget(const std::string& target,
                          const std::string& chapterId) {
    if (target.empty() || target.find(':') != std::string::npos ||
        chapterId.empty()) {
        return target;
    }
    return chapterId + ":" + target;
}

bool parseFlagValue(const json& value, FlagOp& op, const std::string& where,
                    Diagnostics& diag) {
    if (value.is_boolean()) {
        op.value = value.get<bool>() ? 1 : 0;
        op.relative = false;
        return true;
    }
    if (value.is_number_integer()) {
        op.value = value.get<int>();
        op.relative = false;
        return true;
    }
    if (value.is_string()) {
        const std::string text = value.get<std::string>();
        if (text.size() > 1 && (text[0] == '+' || text[0] == '-')) {
            try {
                op.value = std::stoi(text);
                op.relative = true;
                return true;
            } catch (const std::exception&) {
                // Fall through to the error below.
            }
        }
        diag.error(where + ": flag value '" + text +
                   "' must be a number, boolean, or \"+/-n\"");
        return false;
    }
    diag.error(where + ": flag value must be a number, boolean, or \"+/-n\"");
    return false;
}

std::vector<FlagOp> parseFlagOps(const json& value, const std::string& where,
                                 Diagnostics& diag) {
    std::vector<FlagOp> ops;
    if (value.is_null()) {
        return ops;
    }
    if (!value.is_object()) {
        diag.error(where + ": expected an object of flag names to values");
        return ops;
    }
    for (auto it = value.begin(); it != value.end(); ++it) {
        FlagOp op;
        op.flag = it.key();
        if (op.flag.empty()) {
            diag.error(where + ": flag name must not be empty");
            continue;
        }
        if (parseFlagValue(it.value(), op, where + " -> " + op.flag, diag)) {
            ops.push_back(op);
        }
    }
    return ops;
}

Condition parseCondition(const json& value, const std::string& where,
                         Diagnostics& diag) {
    Condition condition;
    if (!value.is_object()) {
        diag.error(where + ": a condition must be an object");
        return condition;
    }

    if (value.contains("not")) {
        condition.kind = Condition::Kind::Not;
        condition.children.push_back(
            parseCondition(value["not"], where + ".not", diag));
        return condition;
    }

    struct Group {
        const char* key;
        Condition::Kind kind;
    };
    for (const Group& group : {Group{"all", Condition::Kind::All},
                               Group{"any", Condition::Kind::Any}}) {
        const char* key = group.key;
        if (!value.contains(key)) {
            continue;
        }
        condition.kind = group.kind;
        const json& list = value[key];
        if (!list.is_array() || list.empty()) {
            diag.error(where + "." + key + ": expected a non-empty array");
            return condition;
        }
        for (std::size_t index = 0; index < list.size(); ++index) {
            condition.children.push_back(parseCondition(
                list[index],
                where + "." + key + "[" + std::to_string(index) + "]", diag));
        }
        return condition;
    }

    if (!value.contains("flag") || !value["flag"].is_string()) {
        diag.error(where + ": expected \"flag\", \"not\", \"all\", or \"any\"");
        return condition;
    }

    condition.kind = Condition::Kind::Flag;
    condition.flag = value["flag"].get<std::string>();

    struct Comparator {
        const char* key;
        Condition::Compare compare;
    };
    const Comparator comparators[] = {
        {">=", Condition::Compare::GreaterEqual},
        {">", Condition::Compare::Greater},
        {"<=", Condition::Compare::LessEqual},
        {"<", Condition::Compare::Less},
        {"==", Condition::Compare::Equal},
        {"!=", Condition::Compare::NotEqual},
    };
    for (const Comparator& entry : comparators) {
        if (!value.contains(entry.key)) {
            continue;
        }
        condition.compare = entry.compare;
        const json& compared = value[entry.key];
        if (compared.is_boolean()) {
            condition.value = compared.get<bool>() ? 1 : 0;
        } else if (compared.is_number_integer()) {
            condition.value = compared.get<int>();
        } else {
            diag.error(where + ": \"" + entry.key +
                       "\" needs a number or boolean");
        }
        return condition;
    }

    condition.compare = Condition::Compare::Truthy;
    return condition;
}

StoryLine parseLine(const json& value, const std::string& where,
                    Diagnostics& diag) {
    StoryLine line;
    if (value.is_string()) {
        line.text = value.get<std::string>();
        return line;
    }
    if (!value.is_object()) {
        diag.error(where + ": a line must be an object or a string");
        return line;
    }
    if (value.contains("speaker") && value["speaker"].is_string()) {
        line.speaker = value["speaker"].get<std::string>();
    }
    if (value.contains("text") && value["text"].is_string()) {
        line.text = value["text"].get<std::string>();
    } else {
        diag.error(where + ": missing \"text\"");
    }
    return line;
}

StoryScene parseScene(const std::string& key, const json& value,
                      const std::string& chapterId, const std::string& file,
                      Diagnostics& diag) {
    StoryScene scene;
    scene.key = key;
    scene.chapterId = chapterId;
    scene.id = chapterId.empty()
                   ? key
                   : key.substr(chapterId.size() + 1);
    scene.sourceFile = file;

    const std::string where = file + ": scene '" + key + "'";
    if (!value.is_object()) {
        diag.error(where + ": a scene must be an object");
        return scene;
    }

    if (value.contains("background") && value["background"].is_string()) {
        scene.background = value["background"].get<std::string>();
    }
    if (value.contains("grass_mask") && value["grass_mask"].is_string()) {
        scene.grassMask = value["grass_mask"].get<std::string>();
    }
    if (value.contains("music")) {
        if (value["music"].is_string()) {
            scene.hasMusic = true;
            scene.music = value["music"].get<std::string>();
        } else {
            diag.error(where + ".music: expected a file path or \"stop\"");
        }
    }
    if (value.contains("music_volume")) {
        if (value["music_volume"].is_number()) {
            scene.musicVolume = std::clamp(
                static_cast<float>(value["music_volume"].get<double>()), 0.0f,
                1.0f);
        } else {
            diag.error(where + ".music_volume: expected a number from 0 to 1");
        }
    }
    if (value.contains("music_fade")) {
        if (value["music_fade"].is_number()) {
            scene.musicFadeSeconds = std::max(
                0.0f, static_cast<float>(value["music_fade"].get<double>()));
        } else {
            diag.error(where + ".music_fade: expected a number of seconds");
        }
    }

    if (value.contains("lines")) {
        if (!value["lines"].is_array()) {
            diag.error(where + ".lines: expected an array");
        } else {
            const json& lines = value["lines"];
            for (std::size_t index = 0; index < lines.size(); ++index) {
                scene.lines.push_back(parseLine(
                    lines[index],
                    where + ".lines[" + std::to_string(index) + "]", diag));
            }
        }
    }

    if (value.contains("choices")) {
        if (!value["choices"].is_array()) {
            diag.error(where + ".choices: expected an array");
        } else {
            const json& choices = value["choices"];
            for (std::size_t index = 0; index < choices.size(); ++index) {
                const json& entry = choices[index];
                const std::string choiceWhere =
                    where + ".choices[" + std::to_string(index) + "]";
                StoryChoice choice;
                if (!entry.is_object()) {
                    diag.error(choiceWhere + ": a choice must be an object");
                    continue;
                }
                if (entry.contains("text") && entry["text"].is_string()) {
                    choice.text = entry["text"].get<std::string>();
                } else {
                    diag.error(choiceWhere + ": missing \"text\"");
                }
                if (entry.contains("goto") && entry["goto"].is_string()) {
                    choice.target =
                        qualifyTarget(entry["goto"].get<std::string>(),
                                      scene.chapterId);
                } else {
                    diag.error(choiceWhere + ": missing \"goto\"");
                }
                if (entry.contains("requires")) {
                    choice.hasRequirement = true;
                    choice.requirement = parseCondition(
                        entry["requires"], choiceWhere + ".requires", diag);
                }
                if (entry.contains("set")) {
                    const auto ops = parseFlagOps(entry["set"], choiceWhere + ".set",
                                                  diag);
                    choice.setFlags.insert(choice.setFlags.end(), ops.begin(),
                                           ops.end());
                }
                if (entry.contains("journal") && entry["journal"].is_string()) {
                    choice.journal = entry["journal"].get<std::string>();
                }
                scene.choices.push_back(std::move(choice));
            }
        }
    }

    if (value.contains("on_enter")) {
        const json& onEnter = value["on_enter"];
        if (!onEnter.is_object()) {
            diag.error(where + ".on_enter: expected an object");
        } else {
            if (onEnter.contains("set")) {
                const auto ops =
                    parseFlagOps(onEnter["set"], where + ".on_enter.set", diag);
                scene.onEnterSet.insert(scene.onEnterSet.end(), ops.begin(),
                                        ops.end());
            }
            if (onEnter.contains("journal") && onEnter["journal"].is_string()) {
                scene.onEnterJournal = onEnter["journal"].get<std::string>();
            }
        }
    }

    if (value.contains("goto") && value["goto"].is_string()) {
        scene.target =
            qualifyTarget(value["goto"].get<std::string>(), scene.chapterId);
    }

    return scene;
}

void applyOps(const std::vector<FlagOp>& ops, FlagMap& flags) {
    for (const FlagOp& op : ops) {
        if (op.relative) {
            flags[op.flag] += op.value;
        } else {
            flags[op.flag] = op.value;
        }
    }
}

} // namespace

int flagValue(const FlagMap& flags, const std::string& name) {
    const auto it = flags.find(name);
    return it == flags.end() ? 0 : it->second;
}

bool conditionMet(const Condition& condition, const FlagMap& flags) {
    switch (condition.kind) {
    case Condition::Kind::Not:
        return !condition.children.empty() &&
               !conditionMet(condition.children.front(), flags);
    case Condition::Kind::All:
        for (const Condition& child : condition.children) {
            if (!conditionMet(child, flags)) {
                return false;
            }
        }
        return true;
    case Condition::Kind::Any:
        for (const Condition& child : condition.children) {
            if (conditionMet(child, flags)) {
                return true;
            }
        }
        return false;
    case Condition::Kind::Flag:
        break;
    }

    const int value = flagValue(flags, condition.flag);
    switch (condition.compare) {
    case Condition::Compare::Truthy:
        return value != 0;
    case Condition::Compare::GreaterEqual:
        return value >= condition.value;
    case Condition::Compare::Greater:
        return value > condition.value;
    case Condition::Compare::LessEqual:
        return value <= condition.value;
    case Condition::Compare::Less:
        return value < condition.value;
    case Condition::Compare::Equal:
        return value == condition.value;
    case Condition::Compare::NotEqual:
        return value != condition.value;
    }
    return false;
}

std::string describeCondition(const Condition& condition) {
    switch (condition.kind) {
    case Condition::Kind::Not: {
        const std::string inner = condition.children.empty()
                                      ? std::string("?")
                                      : describeCondition(condition.children.front());
        return "not(" + inner + ")";
    }
    case Condition::Kind::All:
    case Condition::Kind::Any: {
        const char* joiner =
            condition.kind == Condition::Kind::All ? " and " : " or ";
        std::string text =
            condition.kind == Condition::Kind::All ? "all(" : "any(";
        for (std::size_t index = 0; index < condition.children.size(); ++index) {
            if (index > 0) {
                text += joiner;
            }
            text += describeCondition(condition.children[index]);
        }
        return text + ")";
    }
    case Condition::Kind::Flag:
        break;
    }

    const char* op = "";
    switch (condition.compare) {
    case Condition::Compare::Truthy:
        return condition.flag;
    case Condition::Compare::GreaterEqual:
        op = ">=";
        break;
    case Condition::Compare::Greater:
        op = ">";
        break;
    case Condition::Compare::LessEqual:
        op = "<=";
        break;
    case Condition::Compare::Less:
        op = "<";
        break;
    case Condition::Compare::Equal:
        op = "==";
        break;
    case Condition::Compare::NotEqual:
        op = "!=";
        break;
    }
    return condition.flag + " " + op + " " + std::to_string(condition.value);
}

void applyFlagOps(const std::vector<FlagOp>& ops, FlagMap& flags) {
    applyOps(ops, flags);
}

bool Story::load(const std::string& path) {
    scenes_.clear();
    chapters_.clear();
    speakers_.clear();
    messages_.clear();
    startKey_.clear();
    errors_ = 0;
    warnings_ = 0;

    Diagnostics diag; // errors are flushed into messages_ at the end

    std::string text;
    if (!readFile(path, text)) {
        addMessage(true, path + ": cannot open story file");
        return false;
    }

    json root;
    try {
        root = json::parse(text);
    } catch (const std::exception& exception) {
        addMessage(true, path + ": invalid JSON: " + exception.what());
        return false;
    }

    if (!root.is_object()) {
        addMessage(true, path + ": expected a JSON object at the top level");
        return false;
    }

    if (root.contains("speakers") && root["speakers"].is_object()) {
        for (auto it = root["speakers"].begin(); it != root["speakers"].end();
             ++it) {
            int pitch = 200;
            if (it.value().is_number()) {
                pitch = static_cast<int>(it.value().get<double>());
            } else if (it.value().is_object() &&
                       it.value().contains("pitch") &&
                       it.value()["pitch"].is_number()) {
                pitch =
                    static_cast<int>(it.value()["pitch"].get<double>());
            } else {
                diag.warn("speakers." + it.key() +
                          ": expected a pitch number; using 200 Hz");
            }
            speakers_[it.key()] = pitch;
        }
    }

    const std::string directory = directoryOf(path);

    struct ChapterSource {
        std::string id;
        std::string file;
        std::string title;
        json scenes;
    };
    std::vector<ChapterSource> sources;

    if (root.contains("chapters")) {
        if (!root["chapters"].is_array()) {
            addMessage(true, path + ": \"chapters\" must be an array");
            return false;
        }
        const json& chapters = root["chapters"];
        for (std::size_t index = 0; index < chapters.size(); ++index) {
            const json& entry = chapters[index];
            const std::string where =
                path + ": chapters[" + std::to_string(index) + "]";
            if (!entry.is_object()) {
                diag.error(where + ": a chapter must be an object");
                continue;
            }

            ChapterSource source;
            if (entry.contains("id") && entry["id"].is_string()) {
                source.id = entry["id"].get<std::string>();
            }
            if (entry.contains("title") && entry["title"].is_string()) {
                source.title = entry["title"].get<std::string>();
            }
            if (entry.contains("scenes") && entry["scenes"].is_object()) {
                source.file = path;
                source.scenes = entry["scenes"];
            } else if (!entry.contains("file") || !entry["file"].is_string()) {
                diag.error(where + ": needs \"file\" or inline \"scenes\"");
                continue;
            } else {
                source.file = resolveSibling(directory,
                                             entry["file"].get<std::string>());
                std::string chapterText;
                if (!readFile(source.file, chapterText)) {
                    diag.error(where + ": cannot open chapter file '" +
                               source.file + "'");
                    continue;
                }
                try {
                    const json chapterJson = json::parse(chapterText);
                    if (!chapterJson.is_object() ||
                        !chapterJson.contains("scenes") ||
                        !chapterJson["scenes"].is_object()) {
                        diag.error(source.file +
                                   ": expected an object with \"scenes\"");
                        continue;
                    }
                    source.scenes = chapterJson["scenes"];
                    if (source.title.empty() && chapterJson.contains("title") &&
                        chapterJson["title"].is_string()) {
                        source.title = chapterJson["title"].get<std::string>();
                    }
                    if (chapterJson.contains("speakers") &&
                        chapterJson["speakers"].is_object()) {
                        // Chapter speakers extend/override the root table.
                        for (auto it = chapterJson["speakers"].begin();
                             it != chapterJson["speakers"].end(); ++it) {
                            if (it.value().is_number()) {
                                speakers_[it.key()] =
                                    static_cast<int>(it.value().get<double>());
                            }
                        }
                    }
                } catch (const std::exception& exception) {
                    diag.error(source.file + ": invalid JSON: " +
                               exception.what());
                    continue;
                }
            }

            if (source.id.empty()) {
                diag.error(where + ": missing \"id\"");
                continue;
            }
            sources.push_back(std::move(source));
        }
    } else if (root.contains("scenes") && root["scenes"].is_object()) {
        ChapterSource source;
        source.file = path;
        source.scenes = root["scenes"];
        sources.push_back(std::move(source));
    } else {
        addMessage(true, path + ": needs \"chapters\" or inline \"scenes\"");
        return false;
    }

    if (sources.empty()) {
        addMessage(true, path + ": no chapters could be loaded");
        return false;
    }

    for (const ChapterSource& source : sources) {
        StoryChapter chapter;
        chapter.id = source.id;
        chapter.file = source.file;
        chapter.title = source.title;
        chapters_.push_back(chapter);

        for (auto it = source.scenes.begin(); it != source.scenes.end(); ++it) {
            const std::string key =
                source.id.empty() ? it.key() : source.id + ":" + it.key();
            for (const StoryScene& existing : scenes_) {
                if (existing.key == key) {
                    diag.error(source.file + ": duplicate scene id '" + key +
                               "'");
                }
            }
            scenes_.push_back(parseScene(key, it.value(), source.id, source.file,
                                         diag));
        }
    }

    if (root.contains("start") && root["start"].is_string()) {
        std::string start = root["start"].get<std::string>();
        if (start.find(':') == std::string::npos) {
            const std::string& firstChapter = chapters_.front().id;
            bool found = false;
            for (const StoryScene& scene : scenes_) {
                if (scene.id == start &&
                    (firstChapter.empty() || scene.chapterId == firstChapter)) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                // Fall back to an unambiguous scene id in any chapter.
                const StoryScene* match = nullptr;
                int matches = 0;
                for (const StoryScene& scene : scenes_) {
                    if (scene.id == start) {
                        match = &scene;
                        ++matches;
                    }
                }
                if (matches == 1) {
                    start = match->key;
                }
            }
            start = qualifyTarget(start, firstChapter);
        }
        startKey_ = start;
    } else {
        diag.error(path + ": missing \"start\"");
        if (!scenes_.empty()) {
            startKey_ = scenes_.front().key;
        }
    }

    // Validation: targets, images, speakers.
    for (const StoryScene& scene : scenes_) {
        const std::string where =
            scene.sourceFile + ": scene '" + scene.key + "'";
        if (scene.background.empty()) {
            diag.warn(where + ": no \"background\"; the scene renders on black");
        } else if (!fileExists(scene.background)) {
            diag.error(where + ": background image '" + scene.background +
                       "' does not exist");
        }
        if (!scene.grassMask.empty() && !fileExists(scene.grassMask)) {
            diag.warn(where + ": grass_mask '" + scene.grassMask +
                      "' does not exist; using the generated mask");
        }
        if (scene.hasMusic && !scene.music.empty() && scene.music != "stop" &&
            !fileExists(scene.music)) {
            diag.warn(where + ": music '" + scene.music +
                      "' does not exist; the scene will be silent");
        }

        const auto checkTarget = [&](const std::string& target,
                                     const std::string& label) {
            if (target.empty()) {
                return;
            }
            if (find(target) == nullptr) {
                diag.error(where + ": " + label + " points to missing scene '" +
                           target + "'");
            }
        };
        checkTarget(scene.target, "goto");

        for (std::size_t index = 0; index < scene.choices.size(); ++index) {
            checkTarget(scene.choices[index].target,
                        "choices[" + std::to_string(index) + "].goto");
        }

        if (scene.lines.empty() && scene.choices.empty() &&
            scene.target.empty() && scene.onEnterJournal.empty()) {
            diag.warn(where + ": has no lines, choices, or goto");
        }

        for (const StoryLine& line : scene.lines) {
            if (!line.speaker.empty() && speakers_.find(line.speaker) ==
                                             speakers_.end()) {
                diag.warn(where + ": unknown speaker '" + line.speaker +
                          "'; using 200 Hz");
            }
        }
    }

    if (!startKey_.empty() && find(startKey_) == nullptr) {
        diag.error(path + ": \"start\" points to missing scene '" + startKey_ +
                   "'");
        startKey_ = scenes_.front().key;
    }

    for (const auto& message : diag.errors) {
        addMessage(true, message);
    }
    for (const auto& message : diag.warnings) {
        addMessage(false, message);
    }
    return !hasErrors();
}

const StoryScene* Story::find(const std::string& key) const {
    for (const StoryScene& scene : scenes_) {
        if (scene.key == key) {
            return &scene;
        }
    }
    return nullptr;
}

const StoryScene* Story::startScene() const {
    if (startKey_.empty()) {
        return nullptr;
    }
    return find(startKey_);
}

int Story::chapterIndex(const std::string& chapterId) const {
    for (std::size_t index = 0; index < chapters_.size(); ++index) {
        if (chapters_[index].id == chapterId) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

int Story::speakerPitch(const std::string& speaker) const {
    const auto it = speakers_.find(speaker);
    return it == speakers_.end() ? 200 : it->second;
}

void Story::addMessage(bool error, const std::string& text) {
    messages_.push_back((error ? "error: " : "warning: ") + text);
    if (error) {
        ++errors_;
    } else {
        ++warnings_;
    }
}

} // namespace fd

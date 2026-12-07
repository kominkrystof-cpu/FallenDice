#include "story_player.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <utility>

namespace fd {
namespace {

std::vector<std::string> wrapText(const std::string& text, int width) {
    std::vector<std::string> lines;
    if (width <= 0) {
        lines.push_back(text);
        return lines;
    }

    std::string line;
    std::size_t index = 0;
    while (index < text.size()) {
        while (index < text.size() && text[index] == ' ') {
            ++index;
        }
        const std::size_t start = index;
        while (index < text.size() && text[index] != ' ') {
            ++index;
        }
        std::string word = text.substr(start, index - start);
        if (word.empty()) {
            break;
        }
        while (static_cast<int>(word.size()) > width) {
            if (!line.empty()) {
                lines.push_back(line);
                line.clear();
            }
            lines.push_back(word.substr(0, static_cast<std::size_t>(width)));
            word.erase(0, static_cast<std::size_t>(width));
        }
        if (line.empty()) {
            line = std::move(word);
        } else if (static_cast<int>(line.size() + 1 + word.size()) <= width) {
            line += ' ';
            line += word;
        } else {
            lines.push_back(line);
            line = std::move(word);
        }
    }
    if (!line.empty() || lines.empty()) {
        lines.push_back(line);
    }
    return lines;
}

void drawCentered(CellGrid& grid, int y, const std::string& text, Color fg,
                  Color bg = Color{0, 0, 0, 255}) {
    const int x = (grid.width() - static_cast<int>(text.size())) / 2;
    grid.drawText(std::max(0, x), y, text, fg, bg);
}

void fillBox(CellGrid& grid, int left, int top, int width, int height, Color bg) {
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            grid.put(left + x, top + y, ' ', bg, bg);
        }
    }
}

void drawBoxBorder(CellGrid& grid, int left, int top, int width, int height,
                   Color fg, Color bg) {
    for (int x = 1; x < width - 1; ++x) {
        grid.put(left + x, top, '-', fg, bg);
        grid.put(left + x, top + height - 1, '-', fg, bg);
    }
    for (int y = 1; y < height - 1; ++y) {
        grid.put(left, top + y, '|', fg, bg);
        grid.put(left + width - 1, top + y, '|', fg, bg);
    }
    grid.put(left, top, '+', fg, bg);
    grid.put(left + width - 1, top, '+', fg, bg);
    grid.put(left, top + height - 1, '+', fg, bg);
    grid.put(left + width - 1, top + height - 1, '+', fg, bg);
}

// Multiplies every cell color by factor, keeping alpha. Used for the fade.
void applyFade(CellGrid& grid, float factor) {
    const float f = std::clamp(factor, 0.0f, 1.0f);
    if (f >= 1.0f) {
        return;
    }
    for (int y = 0; y < grid.height(); ++y) {
        for (int x = 0; x < grid.width(); ++x) {
            Cell& cell = grid.at(x, y);
            cell.fg.r = static_cast<std::uint8_t>(cell.fg.r * f);
            cell.fg.g = static_cast<std::uint8_t>(cell.fg.g * f);
            cell.fg.b = static_cast<std::uint8_t>(cell.fg.b * f);
            cell.bg.r = static_cast<std::uint8_t>(cell.bg.r * f);
            cell.bg.g = static_cast<std::uint8_t>(cell.bg.g * f);
            cell.bg.b = static_cast<std::uint8_t>(cell.bg.b * f);
        }
    }
}

} // namespace

bool StoryPlayer::load(const std::string& storyPath, const Options& options) {
    options_ = options;
    textBox_ = TextBox(options_.textBox);
    grass_.configure(options_.grass);

    if (!story_.load(storyPath)) {
        for (const std::string& message : story_.messages()) {
            std::fprintf(stderr, "story: %s\n", message.c_str());
        }
        return false;
    }
    for (const std::string& message : story_.messages()) {
        std::fprintf(stderr, "story: %s\n", message.c_str());
    }

    const StoryScene* start = story_.startScene();
    if (start == nullptr) {
        std::fprintf(stderr, "story: %s has no playable start scene\n",
                     storyPath.c_str());
        return false;
    }

    std::fprintf(stderr,
                 "story: %s loaded (%zu scenes, %zu chapters, start '%s')\n",
                 storyPath.c_str(), story_.scenes().size(),
                 story_.chapters().size(), start->key.c_str());

    pendingKey_ = start->key;
    pendingCard_ = true;
    fade_ = 0.0f;
    phase_ = Phase::FadeOut;
    return true;
}

void StoryPlayer::resize(int columns, int rows) {
    columns_ = std::max(0, columns);
    rows_ = std::max(0, rows);
    if (columns_ <= 0 || rows_ <= 0) {
        return;
    }
    rebuildBackground();
    grass_.resize(columns_, rows_);
}

void StoryPlayer::rebuildBackground() {
    if (columns_ <= 0 || rows_ <= 0) {
        background_ = CellGrid{};
        return;
    }
    background_ =
        imageToCells(backgroundImage_, columns_, rows_, options_.conversion);
}

void StoryPlayer::loadBackground(const std::string& path) {
    if (path == backgroundPath_) {
        return;
    }
    backgroundPath_ = path;
    backgroundImage_ = Image{};
    if (path.empty()) {
        return;
    }

    std::string error;
    if (!loadImage(path.c_str(), backgroundImage_, error)) {
        std::fprintf(stderr, "story: cannot load background '%s': %s\n",
                     path.c_str(), error.c_str());
        backgroundImage_ = Image{};
    }
}

void StoryPlayer::loadGrassMask(const std::string& path) {
    if (path == maskPath_) {
        return;
    }
    maskPath_ = path;
    if (path.empty()) {
        grass_.clearMask();
        return;
    }

    Image mask;
    std::string error;
    if (loadImage(path.c_str(), mask, error)) {
        grass_.setMask(mask);
        std::fprintf(stderr, "story: grass mask '%s' (%dx%d)\n", path.c_str(),
                     mask.width, mask.height);
    } else {
        std::fprintf(stderr,
                     "story: grass mask '%s' unavailable (%s); using the "
                     "generated mask\n",
                     path.c_str(), error.c_str());
        grass_.clearMask();
    }
}

void StoryPlayer::enterScene(const std::string& key, Audio& audio) {
    const StoryScene* scene = story_.find(key);
    if (scene == nullptr) {
        std::fprintf(stderr, "story: cannot enter missing scene '%s'\n",
                     key.c_str());
        ended_ = true;
        return;
    }

    currentKey_ = key;
    scene_ = scene;
    chapterIndex_ = story_.chapterIndex(scene->chapterId);

    applyFlagOps(scene->onEnterSet, flags_);
    if (!scene->onEnterJournal.empty()) {
        journal_.push_back(scene->onEnterJournal);
    }

    std::vector<DialogueLine> lines;
    lines.reserve(scene->lines.size());
    for (const StoryLine& line : scene->lines) {
        lines.push_back(DialogueLine{line.speaker, line.text,
                                     static_cast<float>(
                                         story_.speakerPitch(line.speaker))});
    }
    textBox_.setLines(std::move(lines));
    choicesShown_ = false;
    visibleChoices_.clear();

    loadBackground(scene->background);
    loadGrassMask(scene->grassMask);
    rebuildBackground();
    if (columns_ > 0 && rows_ > 0) {
        grass_.resize(columns_, rows_);
    }

    if (scene->hasMusic) {
        if (scene->music.empty() || scene->music == "stop") {
            audio.stopMusic(scene->musicFadeSeconds);
        } else {
            audio.playMusic(scene->music, scene->musicVolume,
                            scene->musicFadeSeconds, true);
        }
    }

    ended_ = false;
    std::fprintf(stderr, "story: scene '%s' (chapter '%s', %zu lines, %zu choices)\n",
                 key.c_str(), scene->chapterId.c_str(), scene->lines.size(),
                 scene->choices.size());
}

void StoryPlayer::requestScene(const std::string& key) {
    if (key.empty()) {
        ended_ = true;
        return;
    }
    pendingKey_ = key;
    const StoryScene* target = story_.find(key);
    const int targetChapter = target == nullptr
                                  ? -1
                                  : story_.chapterIndex(target->chapterId);
    pendingCard_ = targetChapter != chapterIndex_;
    phase_ = Phase::FadeOut;
    std::fprintf(stderr, "story: transition to '%s'%s\n", key.c_str(),
                 pendingCard_ ? " (new chapter)" : "");
}

void StoryPlayer::showChoices() {
    visibleChoices_.clear();
    std::vector<std::string> labels;
    for (std::size_t index = 0; index < scene_->choices.size(); ++index) {
        const StoryChoice& choice = scene_->choices[index];
        if (choice.hasRequirement && !conditionMet(choice.requirement, flags_)) {
            continue;
        }
        labels.push_back(choice.text);
        visibleChoices_.push_back(static_cast<int>(index));
    }

    if (labels.empty()) {
        std::fprintf(stderr,
                     "story: scene '%s' has no available choices; ending\n",
                     currentKey_.c_str());
        if (!scene_->target.empty()) {
            requestScene(scene_->target);
        } else {
            ended_ = true;
        }
        return;
    }

    textBox_.setChoices(std::move(labels));
    choicesShown_ = true;
}

void StoryPlayer::confirmChoice() {
    const int index = textBox_.choiceIndex();
    if (index < 0 || index >= static_cast<int>(visibleChoices_.size())) {
        return;
    }

    const StoryChoice& choice =
        scene_->choices[static_cast<std::size_t>(visibleChoices_[index])];
    applyFlagOps(choice.setFlags, flags_);
    if (!choice.journal.empty()) {
        journal_.push_back(choice.journal);
    }

    std::fprintf(stderr, "story: choice '%s'\n", choice.text.c_str());
    textBox_.clearChoices();
    choicesShown_ = false;
    requestScene(choice.target);
}

void StoryPlayer::update(const InputState& input, float dtSeconds,
                         Audio& audio) {
    if (input.escape) {
        if (journalOpen_) {
            journalOpen_ = false;
        } else {
            quitRequested_ = true;
        }
    }
    if (input.journalToggle) {
        journalOpen_ = !journalOpen_;
    }

    const float dt = std::max(0.0f, dtSeconds);
    const float fadeStep = dt / std::max(0.001f, options_.fadeSeconds);

    switch (phase_) {
    case Phase::FadeOut:
        fade_ -= fadeStep;
        if (fade_ <= 0.0f) {
            fade_ = 0.0f;
            enterScene(pendingKey_, audio);
            if (pendingCard_) {
                phase_ = Phase::TitleCard;
                phaseTimer_ = options_.titleCardSeconds;
                pendingCard_ = false;
            } else {
                phase_ = Phase::FadeIn;
            }
        }
        return;
    case Phase::TitleCard:
        phaseTimer_ -= dt;
        if (phaseTimer_ <= 0.0f || input.advance) {
            phase_ = Phase::FadeIn;
        }
        return;
    case Phase::FadeIn:
        fade_ += fadeStep;
        if (fade_ >= 1.0f) {
            fade_ = 1.0f;
            phase_ = Phase::Scene;
        }
        return;
    case Phase::Scene:
        break;
    }

    if (journalOpen_ || ended_ || scene_ == nullptr) {
        return;
    }

    textBox_.update(dt, columns_, rows_, audio);

    if (!choicesShown_ && textBox_.finished()) {
        if (!scene_->choices.empty()) {
            showChoices();
        } else if (!scene_->target.empty()) {
            requestScene(scene_->target);
        } else {
            ended_ = true;
            std::fprintf(stderr, "story: reached an ending in scene '%s'\n",
                         currentKey_.c_str());
        }
        return;
    }

    if (!choicesShown_) {
        if (input.advance) {
            textBox_.advance(columns_, rows_);
        }
        return;
    }

    if (input.up) {
        textBox_.moveChoice(-1);
    }
    if (input.down) {
        textBox_.moveChoice(1);
    }
    if (input.advance) {
        confirmChoice();
    }
}

void StoryPlayer::draw(CellGrid& grid) const {
    if (grid.empty()) {
        return;
    }

    if (phase_ == Phase::TitleCard) {
        drawTitleCard(grid);
        if (journalOpen_) {
            drawJournal(grid);
        }
        return;
    }

    grid = background_;
    grass_.draw(grid);

    if (phase_ == Phase::Scene || phase_ == Phase::FadeIn) {
        textBox_.draw(grid);
    }
    if (ended_) {
        drawEndCard(grid);
    }

    applyFade(grid, fade_);

    if (journalOpen_) {
        drawJournal(grid);
    }
}

void StoryPlayer::drawTitleCard(CellGrid& grid) const {
    grid.clear();

    const int centerY = std::max(1, grid.height() / 2 - 2);
    const int number = chapterIndex_ >= 0 ? chapterIndex_ + 1 : 1;
    std::string title;
    if (chapterIndex_ >= 0 &&
        static_cast<std::size_t>(chapterIndex_) < story_.chapters().size()) {
        title = story_.chapters()[static_cast<std::size_t>(chapterIndex_)].title;
    }
    if (title.empty()) {
        title = currentKey_;
    }

    const std::string heading = "C H A P T E R  " + std::to_string(number);
    drawCentered(grid, centerY, heading, Color{255, 205, 90, 255});

    const int ruleWidth = std::max(
        4, std::min(grid.width() - 4, static_cast<int>(title.size()) + 6));
    drawCentered(grid, centerY + 1, std::string(static_cast<std::size_t>(ruleWidth), '-'),
                 Color{70, 110, 120, 255});

    const auto titleLines = wrapText(title, std::max(8, grid.width() - 8));
    int row = centerY + 2;
    for (const std::string& line : titleLines) {
        drawCentered(grid, row, line, Color{205, 225, 235, 255});
        ++row;
    }

    if (grid.height() >= 4) {
        drawCentered(grid, grid.height() - 2, "SPACE to continue",
                     Color{110, 125, 145, 255});
    }
}

void StoryPlayer::drawJournal(CellGrid& grid) const {
    const int width = std::min(std::max(20, grid.width() - 6), 72);
    const int height = std::min(std::max(8, grid.height() - 4), 26);
    if (width < 12 || height < 5) {
        return;
    }

    const int left = (grid.width() - width) / 2;
    const int top = (grid.height() - height) / 2;
    const Color bg{8, 10, 16, 255};
    const Color border{170, 145, 90, 255};

    fillBox(grid, left, top, width, height, bg);
    drawBoxBorder(grid, left, top, width, height, border, bg);
    drawCentered(grid, top, "[ JOURNAL ]", Color{255, 215, 120, 255}, bg);

    const int innerWidth = width - 4;
    int row = top + 1;
    const int lastRow = top + height - 2;
    if (journal_.empty()) {
        grid.drawText(left + 2, row, "Nothing written down yet.",
                      Color{150, 155, 170, 255}, bg);
    } else {
        for (const std::string& entry : journal_) {
            const auto lines = wrapText("- " + entry, innerWidth);
            for (const std::string& line : lines) {
                if (row > lastRow) {
                    break;
                }
                grid.drawText(left + 2, row, line, Color{225, 225, 235, 255}, bg);
                ++row;
            }
            if (row > lastRow) {
                break;
            }
        }
    }

    if (top + height - 1 <= grid.height() - 1) {
        drawCentered(grid, top + height - 1, "J / ESC to close",
                     Color{140, 150, 165, 255}, bg);
    }
}

void StoryPlayer::drawEndCard(CellGrid& grid) const {
    const std::string heading = "T H E   E N D";
    const int y = std::max(1, grid.height() / 3);
    const int boxWidth =
        std::min(grid.width(), std::max(24, static_cast<int>(heading.size()) + 8));
    const int left = (grid.width() - boxWidth) / 2;
    const Color bg{0, 0, 0, 255};

    fillBox(grid, left, y - 1, boxWidth, 4, bg);
    drawCentered(grid, y, heading, Color{255, 205, 90, 255}, bg);
    drawCentered(grid, y + 1, "press ESC to quit", Color{150, 160, 175, 255},
                 bg);
}

} // namespace fd

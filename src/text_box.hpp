#pragma once

#include "CellGrid.hpp"
#include "audio.hpp"

#include <cstddef>
#include <random>
#include <string>
#include <vector>

namespace fd {

struct DialogueLine {
    std::string speaker;
    std::string text;
    float pitchHz = 200.0f;
};

struct TextBoxOptions {
    float charsPerSecond = 30.0f;
    float blipDurationMs = 25.0f;
    float blipAmplitude = 0.25f;
    float pitchJitter = 0.08f;
    int blipEveryNthChar = 1;
    Waveform waveform = Waveform::Square;

    int maxBoxWidth = 100;
    int minBoxHeight = 5;
    int sideMargin = 2;
    int bottomMargin = 1;

    Color borderColor{80, 200, 190, 255};
    Color boxColor{10, 10, 18, 255};
    Color textColor{235, 235, 240, 255};
    Color speakerColor{255, 210, 100, 255};

    // Choice list drawn inside the box below the current line.
    Color choiceColor{185, 195, 210, 255};
    Color choiceSelectedColor{255, 230, 140, 255};
};

class TextBox {
public:
    TextBox() = default;
    explicit TextBox(TextBoxOptions options);

    void setLines(std::vector<DialogueLine> lines);
    void reset();

    // Options shown under the current line, one per entry, with a ">" marker on
    // the selected one. The box grows to fit them.
    void setChoices(std::vector<std::string> choices);
    void clearChoices();
    void moveChoice(int delta);
    bool hasChoices() const { return !choices_.empty(); }
    int choiceIndex() const { return choiceIndex_; }
    int choiceCount() const { return static_cast<int>(choices_.size()); }

    void update(float dtSeconds, int gridWidth, int gridHeight, Audio& audio);
    void advance(int gridWidth, int gridHeight);
    void draw(CellGrid& grid) const;

    float blipDurationMs() const;
    bool revealing() const { return revealing_; }
    bool finished() const { return finished_; }
    std::size_t currentLine() const { return currentLine_; }

private:
    struct Layout {
        std::vector<std::string> wrappedLines;
        std::vector<std::vector<std::string>> choiceLines;
        std::string flatText;
        int boxWidth = 0;
        int boxHeight = 0;
        int left = 0;
        int top = 0;
        int innerWidth = 0;
    };

    Layout buildLayout(int gridWidth, int gridHeight) const;
    std::vector<std::string> wrapText(const std::string& text, int width) const;

    TextBoxOptions options_{};
    std::vector<DialogueLine> lines_;
    std::vector<std::string> choices_;
    int choiceIndex_ = 0;
    std::size_t currentLine_ = 0;
    float revealCount_ = 0.0f;
    std::size_t lastWhole_ = 0;
    int blipCharCounter_ = 0;
    bool revealing_ = true;
    bool finished_ = false;
    std::mt19937 rng_{0x5EED1234u};
};

} // namespace fd

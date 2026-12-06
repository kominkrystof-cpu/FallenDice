#include "text_box.hpp"

#include "audio.hpp"

#include <algorithm>
#include <utility>

namespace fd {
namespace {

constexpr int kMaxBlipsPerFrame = 3;

} // namespace

TextBox::TextBox(TextBoxOptions options) : options_(std::move(options)) {}

void TextBox::setLines(std::vector<DialogueLine> lines) {
    lines_ = std::move(lines);
    reset();
}

void TextBox::setChoices(std::vector<std::string> choices) {
    choices_ = std::move(choices);
    choiceIndex_ = 0;
}

void TextBox::clearChoices() {
    choices_.clear();
    choiceIndex_ = 0;
}

void TextBox::moveChoice(int delta) {
    if (choices_.empty()) {
        return;
    }
    const int count = static_cast<int>(choices_.size());
    choiceIndex_ = ((choiceIndex_ + delta) % count + count) % count;
}

void TextBox::reset() {
    choices_.clear();
    choiceIndex_ = 0;
    currentLine_ = 0;
    revealCount_ = 0.0f;
    lastWhole_ = 0;
    blipCharCounter_ = 0;
    revealing_ = !lines_.empty();
    finished_ = lines_.empty();
    rng_.seed(0x5EED1234u);
}

float TextBox::blipDurationMs() const {
    if (options_.charsPerSecond <= 0.0f) {
        return options_.blipDurationMs;
    }
    const float intervalMs = 1000.0f / options_.charsPerSecond;
    return std::min(options_.blipDurationMs, intervalMs * 0.8f);
}

std::vector<std::string> TextBox::wrapText(const std::string& text,
                                           int width) const {
    std::vector<std::string> lines;
    if (width <= 0) {
        lines.push_back(text);
        return lines;
    }

    std::string line;
    std::size_t index = 0;
    while (index < text.size()) {
        const char character = text[index];
        if (character == '\n') {
            lines.push_back(line);
            line.clear();
            ++index;
            continue;
        }

        if (character == ' ') {
            ++index;
            continue;
        }

        const std::size_t wordStart = index;
        while (index < text.size() && text[index] != ' ' &&
               text[index] != '\n') {
            ++index;
        }
        std::string word = text.substr(wordStart, index - wordStart);

        while (static_cast<int>(word.size()) > width) {
            if (!line.empty()) {
                lines.push_back(line);
                line.clear();
            }
            lines.push_back(word.substr(0, static_cast<std::size_t>(width)));
            word.erase(0, static_cast<std::size_t>(width));
        }

        if (word.empty()) {
            continue;
        }
        if (line.empty()) {
            line = std::move(word);
        } else if (static_cast<int>(line.size() + 1 + word.size()) <= width) {
            line.push_back(' ');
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

TextBox::Layout TextBox::buildLayout(int gridWidth, int gridHeight) const {
    Layout layout;
    const bool hasLine = !lines_.empty() && currentLine_ < lines_.size();
    if ((!hasLine && choices_.empty()) || gridWidth <= 0 || gridHeight <= 0) {
        return layout;
    }

    const int sideMargin = std::max(0, options_.sideMargin);
    int boxWidth = gridWidth - 2 * sideMargin;
    if (options_.maxBoxWidth > 0) {
        boxWidth = std::min(boxWidth, options_.maxBoxWidth);
    }
    boxWidth = std::min(boxWidth, gridWidth);
    if (boxWidth < 4) {
        return layout;
    }

    const int innerWidth = std::max(1, boxWidth - 4);
    int maxLines = 1;
    for (const DialogueLine& line : lines_) {
        const auto wrapped = wrapText(line.text, innerWidth);
        maxLines = std::max(maxLines, static_cast<int>(wrapped.size()));
    }

    // Choices sit one blank row below the current line's text.
    int choiceRows = 0;
    if (!choices_.empty()) {
        for (const std::string& choice : choices_) {
            choiceRows += static_cast<int>(
                wrapText(choice, std::max(1, innerWidth - 2)).size());
        }
        choiceRows += 1;
    }

    int boxHeight = std::max(maxLines + choiceRows + 2, options_.minBoxHeight);
    const int bottomMargin = std::max(0, options_.bottomMargin);
    int top = gridHeight - boxHeight - bottomMargin;
    if (top < 0) {
        top = 0;
    }
    if (top + boxHeight > gridHeight) {
        boxHeight = gridHeight - top;
    }
    if (boxHeight < 2) {
        return layout;
    }

    layout.boxWidth = boxWidth;
    layout.boxHeight = boxHeight;
    layout.innerWidth = innerWidth;
    layout.left = (gridWidth - boxWidth) / 2;
    layout.top = top;
    if (hasLine) {
        layout.wrappedLines = wrapText(lines_[currentLine_].text, innerWidth);
        for (const std::string& line : layout.wrappedLines) {
            layout.flatText += line;
        }
    }
    for (const std::string& choice : choices_) {
        layout.choiceLines.push_back(
            wrapText(choice, std::max(1, innerWidth - 2)));
    }
    return layout;
}

void TextBox::update(float dtSeconds, int gridWidth, int gridHeight,
                     Audio& audio) {
    if (lines_.empty() || finished_) {
        return;
    }

    const Layout layout = buildLayout(gridWidth, gridHeight);
    if (layout.flatText.empty()) {
        revealing_ = false;
        return;
    }
    if (!revealing_) {
        revealCount_ = static_cast<float>(layout.flatText.size());
        lastWhole_ = layout.flatText.size();
        return;
    }

    const float speed = std::max(0.0f, options_.charsPerSecond);
    revealCount_ = std::min(
        revealCount_ + speed * std::max(0.0f, dtSeconds),
        static_cast<float>(layout.flatText.size()));

    const std::size_t whole = static_cast<std::size_t>(revealCount_);
    if (lastWhole_ > whole) {
        lastWhole_ = whole;
    }

    if (whole > lastWhole_) {
        const DialogueLine& line = lines_[currentLine_];
        const float jitterAmount = std::max(0.0f, options_.pitchJitter);
        std::uniform_real_distribution<float> jitter(-jitterAmount,
                                                     jitterAmount);
        const int everyNth = std::max(1, options_.blipEveryNthChar);
        const float durationMs = blipDurationMs();
        int blips = 0;
        for (std::size_t index = lastWhole_; index < whole; ++index) {
            if (blips >= kMaxBlipsPerFrame) {
                break;
            }
            const char character = layout.flatText[index];
            if (character == ' ' || character == '.' || character == ',' ||
                character == '!' || character == '?' || character == ';' ||
                character == ':') {
                continue;
            }
            ++blipCharCounter_;
            if (blipCharCounter_ < everyNth) {
                continue;
            }
            blipCharCounter_ = 0;
            const float pitch = line.pitchHz * (1.0f + jitter(rng_));
            audio.playBlip(pitch, durationMs, options_.blipAmplitude,
                           options_.waveform);
            ++blips;
        }
        lastWhole_ = whole;
    }

    if (revealCount_ >= static_cast<float>(layout.flatText.size())) {
        revealing_ = false;
    }
}

void TextBox::advance(int gridWidth, int gridHeight) {
    if (lines_.empty()) {
        finished_ = true;
        return;
    }

    const Layout layout = buildLayout(gridWidth, gridHeight);
    const std::size_t flatSize = layout.flatText.size();
    if (revealCount_ < static_cast<float>(flatSize)) {
        revealCount_ = static_cast<float>(flatSize);
        lastWhole_ = flatSize;
        revealing_ = false;
        return;
    }

    if (currentLine_ + 1 < lines_.size()) {
        ++currentLine_;
        revealCount_ = 0.0f;
        lastWhole_ = 0;
        blipCharCounter_ = 0;
        revealing_ = true;
        finished_ = false;
    } else {
        finished_ = true;
    }
}

void TextBox::draw(CellGrid& grid) const {
    if ((lines_.empty() && choices_.empty()) || grid.empty()) {
        return;
    }

    const Layout layout = buildLayout(grid.width(), grid.height());
    if (layout.boxWidth < 4 || layout.boxHeight < 2) {
        return;
    }

    for (int y = 0; y < layout.boxHeight; ++y) {
        for (int x = 0; x < layout.boxWidth; ++x) {
            grid.put(layout.left + x, layout.top + y, ' ',
                     options_.borderColor, options_.boxColor);
        }
    }

    for (int x = 1; x < layout.boxWidth - 1; ++x) {
        grid.put(layout.left + x, layout.top, '-', options_.borderColor,
                 options_.boxColor);
        grid.put(layout.left + x, layout.top + layout.boxHeight - 1, '-',
                 options_.borderColor, options_.boxColor);
    }
    for (int y = 1; y < layout.boxHeight - 1; ++y) {
        grid.put(layout.left, layout.top + y, '|', options_.borderColor,
                 options_.boxColor);
        grid.put(layout.left + layout.boxWidth - 1, layout.top + y, '|',
                 options_.borderColor, options_.boxColor);
    }
    grid.put(layout.left, layout.top, '+', options_.borderColor,
             options_.boxColor);
    grid.put(layout.left + layout.boxWidth - 1, layout.top, '+',
             options_.borderColor, options_.boxColor);
    grid.put(layout.left, layout.top + layout.boxHeight - 1, '+',
             options_.borderColor, options_.boxColor);
    grid.put(layout.left + layout.boxWidth - 1,
             layout.top + layout.boxHeight - 1, '+', options_.borderColor,
             options_.boxColor);

    const bool hasLine = !lines_.empty() && currentLine_ < lines_.size();
    const DialogueLine& line =
        hasLine ? lines_[currentLine_] : DialogueLine{};
    if (!line.speaker.empty() && layout.boxWidth > 6) {
        std::string label = "[" + line.speaker + "]";
        const int maxLabelWidth = layout.boxWidth - 4;
        if (static_cast<int>(label.size()) > maxLabelWidth) {
            label.resize(static_cast<std::size_t>(maxLabelWidth));
        }
        grid.drawText(layout.left + 2, layout.top, label,
                      options_.speakerColor, options_.boxColor);
    }

    const std::size_t revealed =
        revealing_ ? std::min(static_cast<std::size_t>(revealCount_),
                              layout.flatText.size())
                   : layout.flatText.size();
    std::size_t remaining = revealed;
    int row = layout.top + 1;
    const int maxTextRows = layout.boxHeight - 2;
    for (int lineIndex = 0;
         lineIndex < static_cast<int>(layout.wrappedLines.size()) &&
         lineIndex < maxTextRows;
         ++lineIndex) {
        const std::string& wrapped = layout.wrappedLines[lineIndex];
        const std::size_t count = std::min(remaining, wrapped.size());
        for (std::size_t index = 0; index < count; ++index) {
            grid.put(layout.left + 2 + static_cast<int>(index), row,
                     static_cast<unsigned char>(wrapped[index]),
                     options_.textColor, options_.boxColor);
        }
        remaining -= count;
        ++row;
        if (remaining == 0) {
            break;
        }
    }

    if (layout.choiceLines.empty()) {
        return;
    }

    const int bottomRow = layout.top + layout.boxHeight - 2;
    int choiceRow = layout.top + 1 +
                    static_cast<int>(layout.wrappedLines.size()) + 1;
    for (std::size_t choiceIndex = 0;
         choiceIndex < layout.choiceLines.size(); ++choiceIndex) {
        const bool selected = static_cast<int>(choiceIndex) == choiceIndex_;
        const Color color = selected ? options_.choiceSelectedColor
                                     : options_.choiceColor;
        const auto& wrapped = layout.choiceLines[choiceIndex];
        for (std::size_t rowIndex = 0; rowIndex < wrapped.size(); ++rowIndex) {
            if (choiceRow > bottomRow) {
                return;
            }
            if (rowIndex == 0) {
                grid.put(layout.left + 2, choiceRow, selected ? '>' : ' ',
                         color, options_.boxColor);
            }
            const int indent = 2 + (rowIndex == 0 ? 2 : 0);
            const std::string& rowText = wrapped[rowIndex];
            for (std::size_t index = 0; index < rowText.size(); ++index) {
                const int x = layout.left + indent + static_cast<int>(index);
                if (x >= layout.left + layout.boxWidth - 1) {
                    break;
                }
                grid.put(x, choiceRow,
                         static_cast<unsigned char>(rowText[index]), color,
                         options_.boxColor);
            }
            ++choiceRow;
        }
    }
}

} // namespace fd

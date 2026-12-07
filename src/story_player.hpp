#pragma once

#include "CellGrid.hpp"
#include "Renderer.hpp"
#include "audio.hpp"
#include "grass_layer.hpp"
#include "image_to_cells.hpp"
#include "story.hpp"
#include "text_box.hpp"

#include <string>
#include <vector>

namespace fd {

// Plays a loaded Story: typewriter lines, choices inside the text box, a
// journal overlay, chapter title cards and short fades between scenes.
// Writes only into CellGrid and owns no renderer state.
class StoryPlayer {
public:
    struct Options {
        TextBoxOptions textBox{};
        ImageToCellsOptions conversion{};
        GrassLayerOptions grass{};

        // Length of the fade to black and back when the scene changes.
        float fadeSeconds = 0.30f;

        // How long a chapter title card stays up (SPACE skips it).
        float titleCardSeconds = 2.2f;
    };

    // Loads and validates the story. Validation messages go to stderr.
    // Returns false when the story has errors and cannot be played.
    bool load(const std::string& storyPath, const Options& options);

    // Grid size changed: re-convert the background and rebuild the grass.
    void resize(int columns, int rows);

    // Advances one frame. Handles keys, choices, fades and the journal.
    void update(const InputState& input, float dtSeconds, Audio& audio);

    // Composes background, grass, text box, overlays, then the fade.
    void draw(CellGrid& grid) const;

    bool quitRequested() const { return quitRequested_; }
    bool storyEnded() const { return ended_; }
    bool journalOpen() const { return journalOpen_; }
    const Story& story() const { return story_; }
    const std::string& currentSceneKey() const { return currentKey_; }
    const FlagMap& flags() const { return flags_; }
    const std::vector<std::string>& journal() const { return journal_; }

private:
    enum class Phase { Scene, FadeOut, TitleCard, FadeIn };

    void requestScene(const std::string& key);
    void enterScene(const std::string& key, Audio& audio);
    void loadBackground(const std::string& path);
    void loadGrassMask(const std::string& path);
    void rebuildBackground();
    void showChoices();
    void confirmChoice();
    void drawTitleCard(CellGrid& grid) const;
    void drawJournal(CellGrid& grid) const;
    void drawEndCard(CellGrid& grid) const;

    Story story_{};
    Options options_{};
    TextBox textBox_{};
    GrassLayer grass_{};

    Image backgroundImage_{};
    std::string backgroundPath_;
    CellGrid background_{};
    int columns_ = 0;
    int rows_ = 0;

    std::string maskPath_;

    Phase phase_ = Phase::TitleCard;
    float phaseTimer_ = 0.0f;
    float fade_ = 1.0f;
    std::string pendingKey_;
    bool pendingCard_ = false;

    std::string currentKey_;
    const StoryScene* scene_ = nullptr;
    int chapterIndex_ = -1;

    FlagMap flags_{};
    std::vector<std::string> journal_{};

    bool choicesShown_ = false;
    std::vector<int> visibleChoices_;

    bool journalOpen_ = false;
    bool ended_ = false;
    bool quitRequested_ = false;
};

} // namespace fd

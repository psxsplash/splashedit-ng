// Help > About SplashEdit: a modal with the version, the authors and the
// licence, links to the community (Discord, documentation, website), and the
// Supporters (ui/about_supporters.hh) with a way to join their tier. Each
// supporter's cell is named about/supporter/<name>, the line under them
// about/join-line, for scripted checks.
#pragma once

#include <imgui.h>

namespace ui {

struct AboutPage {
    bool open = false;           // set to open the page next frame
    bool shown = false;          // the page is up; document shortcuts wait
    bool licencesOpen = false;   // set to open the third-party licences window next frame
    bool licencesShown = false;  // that window is up
};

// Draws the page while it is open, centred in a window `size` big. Its width
// follows the window's, so the Supporters take 2 to 4 columns.
void aboutModal(AboutPage& page, ImVec2 size);

}  // namespace ui

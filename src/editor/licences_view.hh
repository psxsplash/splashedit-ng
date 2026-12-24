// Help > Third-Party Licences (also the Licences button of About): a modal with one
// collapsing header per dependency (editor/licences.hh): its name, its URL and its
// licence text, verbatim, in a scrolling child. Named for scripted checks:
// licences/<name> is a header, licences/<name>/text the text under it,
// licences/close the button.
#pragma once

#include <imgui.h>

#include "editor/about_view.hh"

namespace ui {

// Draws the window while it is open (page.licencesOpen asks for it), centred in a
// window `size` big.
void licencesModal(AboutPage& page, ImVec2 size);

}  // namespace ui

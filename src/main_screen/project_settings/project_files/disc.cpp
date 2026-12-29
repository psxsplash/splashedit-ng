#include "main_screen/project_settings/project_files/project_files.h"

namespace mainscreen {

// A file the picker returned, as disc.json keeps it: relative to the project
// when inside it, absolute (generic separators) otherwise.
static std::string discPath(const std::filesystem::path& root, const std::string& picked) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path abs = fs::weakly_canonical(fs::path(std::u8string(picked.begin(), picked.end())), ec);
    const fs::path base = fs::weakly_canonical(root, ec);
    const fs::path rel = abs.lexically_relative(base);
    const std::u8string u = (!rel.empty() && *rel.begin() != "..") ? rel.generic_u8string() : abs.generic_u8string();
    return std::string(u.begin(), u.end());
}

void discSettingsSection(ProjectSettings& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& y = cx.y;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& row = cx.row;
    auto& caption = cx.caption;
    {
        namespace fs = std::filesystem;
        const fs::path root = doc.projectRoot();
        static fs::path cachedRoot;
        static splash::DiscSettings ds;
        static std::string licenceError;
        static double readAt = -1;
        const double now = ImGui::GetTime();
        auto resolve = [&] {
            licenceError.clear();
            if (!root.empty()) splash::resolveLicence(ds.licence, root, licenceError);
        };
        // Read again now and then, so an edit made outside (or a licence
        // file that appears or changes) shows up.
        if (root != cachedRoot || now - readAt > 1.0) {
            cachedRoot = root;
            readAt = now;
            ds = editor::loadDiscSettings(root);
            resolve();
        }
        auto save = [&](splash::DiscSettings next) {
            // The banks are the Sound banks section's: keep what is on disk.
            next.banks = editor::loadDiscSettings(root).banks;
            if (editor::saveDiscSettings(root, next)) {
                ds = std::move(next);
                resolve();
            } else {
                notify(st, "Cannot write " + utf8(splash::projectSettingsFile(root, "disc.json")), true);
            }
            readAt = now;
        };
        {
            std::optional<std::string> picked;
            {
                std::lock_guard<std::mutex> lock(g_licenceMutex);
                picked.swap(g_licencePicked);
            }
            if (picked && !root.empty()) {
                // Inside the project it is kept relative, so the project can move.
                splash::DiscSettings next = ds;
                next.licence = discPath(root, *picked);
                save(std::move(next));
            }
        }
        const std::string licenceFile = [&] {
            const fs::path p(std::u8string(ds.licence.begin(), ds.licence.end()));
            return utf8(p.filename());
        }();

        const float stop = y;
        const bool sOpen = section("s_disc", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::hardDrive, color::textDim,
                                   "Disc", true, true, false);
        if (!sOpen) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;

        // Volume label: empty = what Export takes from the scene name.
        const std::string fallback = splash::discVolume("", doc.sceneStem());
        const ImRect vr = row("ldiscvolume", "Volume label",
                              "The disc's volume name: A-Z, 0-9 and _, at most 31. Empty, Export uses the scene name.");
        nameRect("disc.volume", vr);
        std::string typed;
        if (textField("discvolume", vr, ds.volume, &typed, fallback.c_str(), 31, volumeChar)) {
            splash::DiscSettings next = ds;
            next.volume = typed;  // volumeChar kept it to the volume name's characters
            save(std::move(next));
        }

        // Boot logo: off, Export writes the psxsplash build without it.
        {
            const ImRect br =
                row("ldisclogo", "Boot logo",
                    "On: the disc plays the psxsplash logo and jingle before your first scene. Off: Export puts the "
                    "psxsplash build without them on the disc, so the game starts straight in scene 0.");
            const ImRect sw(ImVec2(br.Min.x, br.GetCenter().y - 8), ImVec2(br.Min.x + 30, br.GetCenter().y + 8));
            nameRect("disc.bootlogo", sw);
            const char* state = ds.bootLogo ? "Logo and jingle before scene 0" : "Off: starts straight in scene 0";
            text(dl, ImVec2(sw.Max.x + space::sm, centerY(f.regular, type::caption, br.Min.y, br.Max.y)), f.regular,
                 type::caption, color::textFaint, state);
            if (toggle("disclogo", sw, ds.bootLogo) && !root.empty()) {
                splash::DiscSettings next = ds;
                next.bootLogo = !ds.bootLogo;
                save(std::move(next));
            }
            if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty())
                scriptLine("disclogo", std::string("disc logo: ") + (ds.bootLogo ? "on" : "off"));
        }

        // Read speed: single for burned discs.
        {
            const ImRect br =
                row("ldiscspeed", "Single speed",
                    "For burned discs. A console's laser can read a CD-R perfectly at single speed and "
                    "badly at double, where movies skip and scenes can fail to load. On: the whole disc "
                    "reads at single speed. Scenes load half as fast, and movies want encoding for single speed and "
                    "Movie.Play(name, {speed = 1}).");
            const ImRect sw(ImVec2(br.Min.x, br.GetCenter().y - 8), ImVec2(br.Min.x + 30, br.GetCenter().y + 8));
            nameRect("disc.singlespeed", sw);
            const char* state = ds.singleSpeed ? "Reads at single speed" : "Off: reads at double speed";
            text(dl, ImVec2(sw.Max.x + space::sm, centerY(f.regular, type::caption, br.Min.y, br.Max.y)), f.regular,
                 type::caption, color::textFaint, state);
            if (toggle("discspeed", sw, ds.singleSpeed) && !root.empty()) {
                splash::DiscSettings next = ds;
                next.singleSpeed = !ds.singleSpeed;
                save(std::move(next));
            }
            if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty())
                scriptLine("discspeed", std::string("disc speed: ") + (ds.singleSpeed ? "single" : "double"));
        }

        // Licence: none, the built-in psxsplash one, or a file.
        const int cur = ds.licence == "none" ? 0 : ds.licence.empty() || ds.licence == "psxsplash" ? 1 : 2;
        const std::string shown = cur == 0 ? "None" : cur == 1 ? "psxsplash" : licenceFile;
        const ImRect lr =
            row("ldisclicence", "Licence",
                "The licence data in the disc's first 16 sectors. A retail console's BIOS checks it before booting; "
                "emulators and modded consoles do not need it. In pcsx-redux, the Japanese BIOSes and the "
                "European PSone's (4.4E, 4.5E) stop at the Sony screen for any logo but Sony's, the psxsplash "
                "one included; not measured on a console.");
        nameRect("disc.licence", lr);
        const int pick = dropdownMenu("disc.licence", lr, nullptr, shown.c_str(),
                                      {"None", "psxsplash", "Choose file...", "Build..."}, cur);
        // The builder: rows under the licence's lines, drawn only while open.
        static bool buildOpen = false;
        static std::string buildTop, buildBottom, buildTmdName, buildTmdError;
        static std::vector<uint8_t> buildTmd;  // the picked file, or the current licence's logo
        static splash::LicenceRegion buildRegion = splash::LicenceRegion::Japan;
        // A picked model: converted (splash::modelToLicenceTmd) at buildLogoSize percent.
        static fs::path buildModel;
        static int buildLogoSize = 100, buildConvertedSize = 100;
        static std::string buildConverted;  // "<name> converted: ..." for the status line
        auto convertModel = [&] {
            buildConvertedSize = buildLogoSize;
            splash::LicenceTmdOptions opt;
            opt.size = float(buildLogoSize) / 100;
            splash::LicenceTmdReport rep;
            std::string err;
            buildTmd.clear();
            buildConverted.clear();
            buildTmdError.clear();
            if (!splash::modelToLicenceTmd(buildModel, opt, buildTmd, rep, err)) {
                buildTmdError = buildTmdName + ": " + err;
                return;
            }
            buildConverted = buildTmdName + " converted: " + std::to_string(rep.trianglesOut) + " triangles, " +
                             std::to_string(rep.bytes) + " bytes";
            if (rep.simplified) buildConverted += ", simplified from " + std::to_string(rep.trianglesIn);
        };
        if (pick == 3) {
            buildModel.clear();
            buildConverted.clear();
            buildLogoSize = 100;
            // The current licence's logo and text, or psxsplash's when it has none.
            std::string why;
            std::vector<splash::LicenceSector> from = splash::resolveLicence(ds.licence, root, why);
            if (from.size() < 12) from = splash::parseLicence(splash::psxsplashLicence(), why);
            buildTmd = splash::licenceTmd(from);
            std::tie(buildTop, buildBottom) = splash::licenceText(from);
            buildRegion = splash::licenceRegionOf(from);
            buildTmdName.clear();
            buildTmdError.clear();
            buildOpen = true;
        }
        if (pick == 0 || pick == 1) {
            if (pick != cur) {
                splash::DiscSettings next = ds;
                next.licence = pick == 0 ? "none" : "psxsplash";
                save(std::move(next));
            }
        } else if (pick == 2) {
            const std::string loc = utf8(root);
            ui::showOpenFileDialog("licence", onLicencePicked, nullptr, kLicenceFilter, 2,
                                   root.empty() ? nullptr : loc.c_str(), false);
        }
        // One dim line, then room for the error, there from the first frame
        // so nothing below moves when one shows.
        const std::string about = cur == 0 ? "No licence data: with a Sony BIOS some emulators then glitch"
                                  : cur == 1
                                      ? "psxsplash licence, with its own boot logo. May not start on Japanese consoles"
                                      : licenceFile;
        {
            // Fixed heights (two lines, then three), whatever the text wraps to.
            const float tx = x0 + space::sm, tw = x1 - space::sm - tx;
            const float lineH = f.regular->CalcTextSizeA(type::caption, FLT_MAX, 0, "A").y;
            const ImRect ar(ImVec2(tx, y - 2), ImVec2(tx + tw, y - 2 + 2 * lineH));
            const ImVec4 aclip(ar.Min.x, ar.Min.y, ar.Max.x, ar.Max.y);
            dl->AddText(f.regular, type::caption, ar.Min, color::textFaint, about.c_str(), nullptr, tw, &aclip);
            y += 2 * lineH + space::xs;
            const float errH = 3 * lineH;
            const ImRect er(ImVec2(tx, y - 2), ImVec2(tx + tw, y - 2 + errH));
            if (!licenceError.empty()) {
                // The full path is long and the line above names the file.
                std::string msg = licenceError;
                const fs::path p(std::u8string(ds.licence.begin(), ds.licence.end()));
                const std::string full = utf8(p.is_relative() ? root / p : p);
                if (!full.empty() && msg.rfind(full + ": ", 0) == 0) msg.erase(0, full.size() + 2);
                for (size_t at; !full.empty() && (at = msg.find(full)) != std::string::npos;)
                    msg.replace(at, full.size(), licenceFile);
                const ImVec4 clip(er.Min.x, er.Min.y, er.Max.x, er.Max.y);
                dl->AddText(f.regular, type::caption, er.Min, color::warn, msg.c_str(), nullptr, tw, &clip);
                nameRect("disc.error", er);
                interact("discerror", er);
                tooltip(licenceError.c_str());
            }
            y += errH + space::xs;
        }
        if (pick >= 0 && pick <= 2) buildOpen = false;

        // Licence builder: a TMD logo and two text lines into
        // <project>/custom-licence.dat (splash::buildLicence), which then is
        // the licence.
        if (buildOpen) {
            {
                std::optional<std::string> picked;
                {
                    std::lock_guard<std::mutex> lock(g_licenceTmdMutex);
                    picked.swap(g_licenceTmdPicked);
                }
                if (picked) {
                    const fs::path p(std::u8string(picked->begin(), picked->end()));
                    buildTmdName = utf8(p.filename());
                    buildTmdError.clear();
                    buildModel.clear();
                    buildConverted.clear();
                    if (splash::canImportModel(p)) {
                        buildModel = p;
                        convertModel();
                    } else if (std::ifstream in(p, std::ios::binary); in) {
                        buildTmd.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
                    } else {
                        buildTmdError = "Cannot read " + buildTmdName;
                    }
                }
            }
            const float tx = x0 + space::sm, tw = x1 - space::sm - tx;
            const float lineH = f.regular->CalcTextSizeA(type::caption, FLT_MAX, 0, "A").y;
            dl->AddText(f.regular, type::caption, ImVec2(tx, y - 2), color::textFaint,
                        "Build a licence from a logo (a TMD or a model) and two lines of text.", nullptr, tw);
            y += lineH + space::xs;

            const ImRect mr =
                row("ldisclictmd", "Logo (.tmd or model)",
                    "The logo the BIOS shows: a TMD model of flat triangles, at most 14336 bytes. A model "
                    "(glTF, FBX, OBJ, .blend) is converted to flat triangles, as seen from the front, and "
                    "simplified when it does not fit.");
            const float bh = size::field + 6;
            const ImVec2 bp(mr.Min.x, mr.GetCenter().y - bh / 2);
            if (button("disc.licence.tmd", bp, nullptr, "Choose file...", ButtonKind::Secondary)) {
                const std::string loc = utf8(root);
                ui::showOpenFileDialog("licencetmd", onLicenceTmdPicked, nullptr, kTmdFilter, 2,
                                       root.empty() ? nullptr : loc.c_str(), false);
            }
            const float nameX = bp.x + buttonWidth(nullptr, "Choose file...") + space::xs;
            const std::string tmdShown = buildTmdName.empty() ? "from current licence" : buildTmdName;
            const ImVec4 nclip(nameX, mr.Min.y, x1 - space::xs, mr.Max.y);
            dl->AddText(f.regular, type::caption, ImVec2(nameX, centerY(f.regular, type::caption, mr.Min.y, mr.Max.y)),
                        buildTmdName.empty() ? color::textFaint : color::text, tmdShown.c_str(), nullptr, 0.0f, &nclip);
            if (!buildModel.empty()) {
                const ImRect sr =
                    row("ldisclicsize", "Logo size",
                        "How large the converted model is drawn: 100% fills the stock logo's box (10 to 200%).");
                nameRect("disc.licence.logosize", sr);
                float v = float(buildLogoSize);
                const FieldEdit fe =
                    numberField("disclicsize", sr, std::to_string(buildLogoSize).c_str(), "%", 0, nullptr, &v, true);
                if (fe.changed) buildLogoSize = std::clamp(int(std::lround(v)), 10, 200);
                // A conversion takes up to a second: a drag converts once, when released.
                if ((fe.done || (fe.changed && !fe.scrubbed)) && buildLogoSize != buildConvertedSize) convertModel();
            }

            static const char* const regionItems[3] = {"Japan", "America", "Europe"};
            const int curRegion = int(buildRegion);
            const ImRect rr =
                row("ldisclicregion", "Region",
                    "The console region whose sector layout the licence takes. America and Europe allow a "
                    "38-byte bottom line.");
            nameRect("disc.licence.region", rr);
            const int rp = dropdownMenu("disc.licence.region", rr, nullptr, regionItems[curRegion],
                                        {regionItems[0], regionItems[1], regionItems[2]}, curRegion);
            if (rp >= 0) buildRegion = splash::LicenceRegion(rp);
            {
                const char* note =
                    "Japanese BIOSes and the European PSone's (4.4E, 4.5E) stop at the Sony screen for a "
                    "logo that is not Sony's; the SCPH-5500 goes to its menu for text that is not "
                    "Sony's (seen in pcsx-redux, not measured on a console).";
                const float nh = f.regular->CalcTextSizeA(type::caption, FLT_MAX, tw, note).y;
                dl->AddText(f.regular, type::caption, ImVec2(tx, y - 2), color::textFaint, note, nullptr, tw);
                y += nh + space::xs;
            }
            const size_t bottomMax = buildRegion == splash::LicenceRegion::Japan ? 32 : 38;
            const std::string bottomTip = "The second line of text under the logo: printable ASCII, at most " +
                                          std::to_string(bottomMax) + " bytes.";

            const ImRect topR = row("ldisclictop", "Top line",
                                    "The first line of text under the logo: printable ASCII, at most 32 bytes.");
            nameRect("disc.licence.top", topR);
            std::string typed;
            if (textField("disclictop", topR, buildTop, &typed, nullptr, 32)) buildTop = typed;
            const ImRect botR = row("ldisclicbottom", "Bottom line", bottomTip.c_str());
            nameRect("disc.licence.bottom", botR);
            if (textField("disclicbottom", botR, buildBottom, &typed, nullptr, bottomMax)) buildBottom = typed;

            // What a Build now would do: the first check that fails, or the logo's size.
            std::string status;
            bool good = false;
            if (!buildTmdError.empty()) {
                status = buildTmdError;
            } else if (const splash::TmdCheck c = splash::checkLicenceTmd(buildTmd); !c.ok) {
                status = c.error;
            } else if (std::string e = splash::licenceLineError(buildTop); !e.empty()) {
                status = "Top line: " + e;
            } else if (std::string e2 = splash::licenceLineError(buildBottom, bottomMax); !e2.empty()) {
                status = "Bottom line: " + e2;
            } else {
                good = true;
                status = !buildConverted.empty() ? buildConverted
                                                 : "TMD ok, " + std::to_string(c.triangles) +
                                                       (c.triangles == 1 ? " triangle" : " triangles");
            }
            {
                // Two lines, whatever the message wraps to, so the buttons stay put.
                const ImRect sr(ImVec2(tx, y + space::xs - 2), ImVec2(tx + tw, y + space::xs - 2 + 2 * lineH));
                const ImVec4 sclip(sr.Min.x, sr.Min.y, sr.Max.x, sr.Max.y);
                dl->AddText(f.regular, type::caption, sr.Min, good ? color::textDim : color::warn, status.c_str(),
                            nullptr, tw, &sclip);
                nameRect("disc.licence.status", sr);
                y += space::xs + 2 * lineH + space::xs;
            }

            const bool canBuild = good && !root.empty();
            ImGui::BeginDisabled(!canBuild);
            const bool doBuild =
                button("disc.licence.build", ImVec2(tx, y), nullptr, "Build", ButtonKind::Primary, nullptr,
                       root.empty() ? "Open a project first" : "Writes custom-licence.dat in the project and uses it");
            ImGui::EndDisabled();
            const bool doCancel =
                button("disc.licence.cancel", ImVec2(tx + buttonWidth(nullptr, "Build") + space::sm, y), nullptr,
                       "Cancel", ButtonKind::Ghost);
            y += bh + space::sm;
            scriptLine("disclicbuild", std::string("disc: licence build ") + splash::licenceRegionName(buildRegion) +
                                           " \"" + buildTop + "\" \"" + buildBottom + "\" " + status);
            if (doBuild && canBuild) {
                std::vector<uint8_t> bytes;
                std::string err;
                const fs::path out = root / "custom-licence.dat";
                bool wrote = false;
                if (splash::buildLicence(buildTmd, buildTop, buildBottom, bytes, err, buildRegion)) {
                    std::ofstream o(out, std::ios::binary | std::ios::trunc);
                    o.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
                    o.close();
                    wrote = !o.fail();
                    if (!wrote) err = "Cannot write " + utf8(out);
                }
                if (wrote) {
                    splash::DiscSettings next = ds;
                    next.licence = "custom-licence.dat";
                    save(std::move(next));
                    buildOpen = false;
                } else {
                    notify(st, err, true);
                }
            } else if (doCancel) {
                buildOpen = false;
            }
        }

        // Preview boot screen: the real BIOS (Play settings' BIOS) showing
        // this licence in pcsx-redux, run in the background, its frame under
        // the button (startLicencePreview, pollLicencePreview). With no BIOS,
        // or the Simulated toggle on, a software re-render instead, redrawn
        // when the licence changes (simulateLicencePreview).
        if (cur != 0) {
            State::Play::LicencePreview& lp = st.play.licencePreview;
            const bool busy = lp.emu.running();
            const float tx = x0 + space::sm, tw = x1 - space::sm - tx;
            const float lineH = f.regular->CalcTextSizeA(type::caption, FLT_MAX, 0, "A").y;
            const float bh = size::field + 6;
            ImGui::BeginDisabled(busy || root.empty());
            const char* label = busy ? "Booting..." : "Preview boot screen";
            const bool doPreview = button(
                "disc.licence.preview", ImVec2(tx, y), nullptr, label, ButtonKind::Secondary, nullptr,
                root.empty()
                    ? "Open a project first"
                    : "Boots this licence on the BIOS set in Play settings, in pcsx-redux, and shows its boot screen "
                      "(with no BIOS, or Simulated on, a software re-render of it)");
            ImGui::EndDisabled();
            const float swX = tx + buttonWidth(nullptr, label) + space::md, swY = y + bh / 2;
            const ImRect simSw(ImVec2(swX, swY - 8), ImVec2(swX + 30, swY + 8));
            nameRect("disc.licence.previewsim", simSw);
            if (toggle("previewsim", simSw, lp.simulated)) lp.simulated = !lp.simulated;
            dl->AddText(f.regular, type::caption, ImVec2(simSw.Max.x + space::xs, swY - lineH / 2), color::textFaint,
                        "Simulated");
            y += bh + space::xs;
            if (doPreview && !busy && !root.empty()) startLicencePreview(st, root, ds.licence);
            if (lp.status == "simulated" && !busy && !root.empty() &&
                (lp.licence != ds.licence || now - lp.simAt > 1.0)) {
                lp.simAt = now;
                simulateLicencePreview(lp, root, ds.licence, lp.message.rfind("No BIOS", 0) == 0);
            }
            // What it shows is for the licence it ran on; another one hides it.
            const bool current = lp.licence == ds.licence;
            if (current && !lp.message.empty()) {
                const ImRect sr(ImVec2(tx, y - 2), ImVec2(tx + tw, y - 2 + 2 * lineH));
                const ImVec4 sclip(sr.Min.x, sr.Min.y, sr.Max.x, sr.Max.y);
                const bool bad = lp.status == "no-bios" || lp.status.rfind("failed", 0) == 0;
                dl->AddText(f.regular, type::caption, sr.Min, bad ? color::warn : color::textFaint, lp.message.c_str(),
                            nullptr, tw, &sclip);
                nameRect("disc.licence.previewstatus", sr);
                y += 2 * lineH + space::xs;
            }
            if (current && !busy && lp.tex && lp.width > 0 && lp.height > 0) {
                // The whole frame across the section, at its own proportions.
                const float ih = tw * float(lp.height) / float(lp.width);
                const ImRect ir(ImVec2(tx, y), ImVec2(tx + tw, y + ih));
                ui::addTextureImage(dl, (ImTextureID)(intptr_t)lp.tex, ir.Min, ir.Max);
                dl->AddRect(ir.Min, ir.Max, color::border);
                nameRect("disc.licence.previewimage", ir);
                y += ih + space::sm;
            }
        }

        // Music (CD-DA): the audio tracks Export writes as disc tracks 2 and
        // up. Drawn from a copy of the list so a button that edits mid-frame
        // leaves the rest of this frame on the old list (no held pointers).
        const std::vector<std::string> tracks = ds.tracks;
        {
            std::optional<std::string> picked;
            {
                std::lock_guard<std::mutex> lock(g_trackMutex);
                picked.swap(g_trackPicked);
            }
            if (picked && !root.empty()) {
                splash::DiscSettings next = ds;
                next.tracks.push_back(discPath(root, *picked));
                save(std::move(next));
            }
        }
        // Each track's duration, looked at when the list changes or now and
        // then (a file that appears or changes) but read again only when the
        // file has changed (#369). "missing"/"unreadable" else.
        static std::vector<std::string> durFor, durList;
        static double durAt = -1;
        static editor::FileCache<std::string> durCache;
        if (durFor != tracks || now - durAt > 1.0) {
            durFor = tracks;
            durAt = now;
            durList.clear();
            for (const std::string& rel : tracks) {
                const fs::path p = root.empty() ? fs::path(std::u8string(rel.begin(), rel.end()))
                                                : root / fs::path(std::u8string(rel.begin(), rel.end()));
                durList.push_back(durCache.get(p, [](const fs::path& file) {
                    std::error_code fe;
                    if (!fs::is_regular_file(file, fe)) return std::string("missing");
                    try {
                        const splash::AudioFileInfo info = splash::audioFileInfo(file);
                        const long secs = info.rate > 0 ? long(info.frames / uint64_t(info.rate)) : 0;
                        char b[32];
                        std::snprintf(b, sizeof b, "%ld:%02ld", secs / 60, secs % 60);
                        return std::string(b);
                    } catch (const std::exception&) {
                        return std::string("unreadable");
                    }
                }));
            }
        }

        caption("Music (CD-DA)", color::textDim);
        int tMove = -1, tMoveBy = 0, tRemove = -1;
        RowDrag tDrag("disc.trackdrag", int(tracks.size()));
        for (size_t i = 0; i < tracks.size(); ++i) {
            const ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + 28));
            nameRect("disc.track" + std::to_string(i), rr);
            const float ty = centerY(f.regular, type::body, rr.Min.y, rr.Max.y);
            const std::string num = "Track " + std::to_string(i + 2);
            text(dl, ImVec2(rr.Min.x + space::xs, ty), f.medium, type::body, color::textFaint, num.c_str());
            const fs::path rp(std::u8string(tracks[i].begin(), tracks[i].end()));
            const std::string file = utf8(rp.filename());
            dl->AddText(f.regular, type::body, ImVec2(rr.Min.x + 62, ty), color::text, file.c_str(), nullptr);
            const std::string& d = i < durList.size() ? durList[i] : std::string();
            const bool bad = d == "missing" || d == "unreadable";
            const float dw = f.regular->CalcTextSizeA(type::body, FLT_MAX, 0, d.c_str()).x;
            dl->AddText(f.regular, type::body, ImVec2(rr.Max.x - 3 * 22 - 8 - dw, ty),
                        bad ? color::warn : color::textDim, d.c_str(), nullptr);
            ImGui::PushID(int(1000 + i));
            const float bw = 22;
            const ImRect up(ImVec2(rr.Max.x - 3 * bw - 4, rr.Min.y + 3), ImVec2(rr.Max.x - 2 * bw - 4, rr.Max.y - 3));
            const ImRect down(ImVec2(rr.Max.x - 2 * bw - 2, rr.Min.y + 3), ImVec2(rr.Max.x - bw - 2, rr.Max.y - 3));
            const ImRect del(ImVec2(rr.Max.x - bw, rr.Min.y + 3), ImVec2(rr.Max.x, rr.Max.y - 3));
            tDrag.row(int(i), rr, ImRect(rr.Min, ImVec2(up.Min.x - 2, rr.Max.y)), file);
            nameRect("disc.track" + std::to_string(i) + ".up", up);
            nameRect("disc.track" + std::to_string(i) + ".down", down);
            nameRect("disc.track" + std::to_string(i) + ".remove", del);
            if (iconButton("tup", up, icon::arrowUp, false, "Move up", color::textDim, i > 0)) {
                tMove = int(i);
                tMoveBy = -1;
            }
            if (iconButton("tdown", down, icon::arrowDown, false, "Move down", color::textDim, i + 1 < tracks.size())) {
                tMove = int(i);
                tMoveBy = 1;
            }
            if (iconButton("tremove", del, icon::x, false, "Remove track")) tRemove = int(i);
            ImGui::PopID();
            y += 28;
        }
        const auto tDropped = tDrag.end(dl);
        if (tMove >= 0) {
            splash::DiscSettings next = ds;
            std::swap(next.tracks[size_t(tMove)], next.tracks[size_t(tMove + tMoveBy)]);
            save(std::move(next));
        } else if (tDropped) {
            splash::DiscSettings next = ds;
            ui::moveItem(next.tracks, tDropped->first, tDropped->second);
            save(std::move(next));
        } else if (tRemove >= 0) {
            splash::DiscSettings next = ds;
            next.tracks.erase(next.tracks.begin() + tRemove);
            save(std::move(next));
        }
        // Add: the project's audio files, then "Choose file...".
        const std::vector<std::string>& audioFiles = projectFileLists(root, now).audio;
        std::vector<const char*> addItems;
        for (const std::string& a : audioFiles) addItems.push_back(a.c_str());
        addItems.push_back("Choose file...");
        const ImRect addRow(ImVec2(x0 + space::sm, y + space::xs),
                            ImVec2(x0 + space::sm + 220, y + space::xs + size::field));
        nameRect("disc.addtrack", addRow);
        const int addPick = dropdownMenu("disc.addtrack", addRow, icon::plus, "Add track", addItems, -1);
        if (addPick >= 0 && addPick < int(audioFiles.size())) {
            splash::DiscSettings next = ds;
            next.tracks.push_back(audioFiles[size_t(addPick)]);
            save(std::move(next));
        } else if (addPick == int(audioFiles.size())) {
            const std::string loc = utf8(root);
            ui::showOpenFileDialog("track", onTrackPicked, nullptr, kAudioFilter, 1,
                                   root.empty() ? nullptr : loc.c_str(), false);
        }
        y += size::field + space::xs + space::sm;
        caption("Music plays in Play and on the disc image, as tracks 2 and up: Audio.PlayCDDA(2) is the first.",
                color::textFaint);
        if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty()) {
            // Scripted tests: the whole list after every change, one block.
            std::string block = "disc music: " + std::to_string(tracks.size()) + " tracks";
            for (size_t i = 0; i < tracks.size(); ++i)
                block += "\ndisc music: track " + std::to_string(i + 2) + " " + tracks[i] + " " +
                         (i < durList.size() ? durList[i] : std::string("missing"));
            scriptLine("discmusic", block);
        }

        // Movies: what Movie.Play and Movie.PlayOn find under MOVIES/ on the
        // disc. The same shape as the music list, and from a copy of the list
        // for the same reason.
        const std::vector<std::string> movies = ds.movies;
        {
            std::optional<std::string> picked;
            {
                std::lock_guard<std::mutex> lock(g_movieMutex);
                picked.swap(g_moviePicked);
            }
            if (picked && !root.empty()) {
                splash::DiscSettings next = ds;
                next.movies.push_back(discPath(root, *picked));
                save(std::move(next));
            }
        }
        // A row's words, recomputed when the list changes or, looked at now
        // and then, one of its files has (#369: not read again every second).
        static std::vector<std::string> mvFor, mvInfo;
        static std::vector<editor::FileStamp> mvStamps;
        static std::vector<char> mvBad;
        static double mvAt = -1;
        std::vector<editor::FileStamp> stampsNow;
        const bool mvLook = mvFor != movies || now - mvAt > 1.0;
        if (mvLook) {
            mvAt = now;
            for (const std::string& rel : movies)
                stampsNow.push_back(editor::fileStamp(root.empty()
                                                          ? fs::path(std::u8string(rel.begin(), rel.end()))
                                                          : root / fs::path(std::u8string(rel.begin(), rel.end()))));
        }
        if (mvLook && (mvFor != movies || stampsNow != mvStamps)) {
            mvFor = movies;
            mvStamps = std::move(stampsNow);
            mvInfo.clear();
            mvBad.clear();
            for (const std::string& rel : movies) {
                const fs::path p = root.empty() ? fs::path(std::u8string(rel.begin(), rel.end()))
                                                : root / fs::path(std::u8string(rel.begin(), rel.end()));
                std::error_code fe;
                std::string d;
                bool bad = true;
                if (!fs::is_regular_file(p, fe)) {
                    d = "missing";
                } else if (!splash::movieNameFits(p)) {
                    d = "name too long";
                } else {
                    const splash::MovieInfo info = splash::movieInfo(p);
                    if (!info.ok) {
                        d = "not a movie";
                    } else if (info.sbs) {
                        d = "for a mesh";
                        bad = false;
                    } else if (info.srt) {
                        // Subtitles show only over the movie of their name, and only what the player can read.
                        const std::string stem = utf8(p.stem());
                        bool movie = false;
                        for (const std::string& o : movies) {
                            const fs::path q(std::u8string(o.begin(), o.end()));
                            std::string a = utf8(q.stem()), b = stem;
                            for (char& ch : a) ch = char(std::toupper((unsigned char)ch));
                            for (char& ch : b) ch = char(std::toupper((unsigned char)ch));
                            std::string ext = utf8(q.extension());
                            for (char& ch : ext) ch = char(std::tolower((unsigned char)ch));
                            movie = movie || (a == b && ext == ".str");
                        }
                        char b[64];
                        if (!movie) {
                            d = "no movie of this name";
                        } else if (!info.leftOut.empty()) {
                            std::snprintf(b, sizeof b, "%u subtitle%s, %zu left out", info.subtitles,
                                          info.subtitles == 1 ? "" : "s", info.leftOut.size());
                            d = b;
                        } else if (!info.wide.empty()) {
                            std::snprintf(b, sizeof b, "%u subtitle%s, %zu too wide", info.subtitles,
                                          info.subtitles == 1 ? "" : "s", info.wide.size());
                            d = b;
                        } else {
                            std::snprintf(b, sizeof b, "%u subtitle%s", info.subtitles, info.subtitles == 1 ? "" : "s");
                            d = b;
                            bad = false;
                        }
                    } else {
                        const long secs = long(info.sectors / 150);
                        char b[48];
                        std::snprintf(b, sizeof b, "%ux%u  %ld:%02ld%s", info.width, info.height, secs / 60, secs % 60,
                                      info.audio ? "  sound" : "");
                        d = b;
                        bad = false;
                    }
                }
                mvInfo.push_back(d);
                mvBad.push_back(bad ? 1 : 0);
            }
        }

        caption("Movies", color::textDim);
        int mRemove = -1;
        for (size_t i = 0; i < movies.size(); ++i) {
            const ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + 28));
            nameRect("disc.movie" + std::to_string(i), rr);
            const float ty = centerY(f.regular, type::body, rr.Min.y, rr.Max.y);
            const fs::path rp(std::u8string(movies[i].begin(), movies[i].end()));
            const std::string file = utf8(rp.filename());
            dl->AddText(f.regular, type::body, ImVec2(rr.Min.x + space::xs, ty), color::text, file.c_str(), nullptr);
            const std::string& d = i < mvInfo.size() ? mvInfo[i] : std::string();
            const bool bad = i < mvBad.size() && mvBad[i];
            const float dw = f.regular->CalcTextSizeA(type::body, FLT_MAX, 0, d.c_str()).x;
            const float bw = 22;
            dl->AddText(f.regular, type::body, ImVec2(rr.Max.x - bw - 8 - dw, ty), bad ? color::warn : color::textDim,
                        d.c_str(), nullptr);
            ImGui::PushID(int(2000 + i));
            const ImRect del(ImVec2(rr.Max.x - bw, rr.Min.y + 3), ImVec2(rr.Max.x, rr.Max.y - 3));
            nameRect("disc.movie" + std::to_string(i) + ".remove", del);
            if (iconButton("mremove", del, icon::x, false, "Remove movie")) mRemove = int(i);
            ImGui::PopID();
            y += 28;
        }
        if (mRemove >= 0) {
            splash::DiscSettings next = ds;
            next.movies.erase(next.movies.begin() + mRemove);
            save(std::move(next));
        }
        // Add: the project's movie files, then "Choose file...".
        const std::vector<std::string>& movieFiles = projectFileLists(root, now).movies;
        std::vector<const char*> addMovies;
        for (const std::string& a : movieFiles) addMovies.push_back(a.c_str());
        addMovies.push_back("Choose file...");
        const ImRect addMovieRow(ImVec2(x0 + space::sm, y + space::xs),
                                 ImVec2(x0 + space::sm + 220, y + space::xs + size::field));
        nameRect("disc.addmovie", addMovieRow);
        const int moviePick = dropdownMenu("disc.addmovie", addMovieRow, icon::plus, "Add movie", addMovies, -1);
        if (moviePick >= 0 && moviePick < int(movieFiles.size())) {
            splash::DiscSettings next = ds;
            next.movies.push_back(movieFiles[size_t(moviePick)]);
            save(std::move(next));
        } else if (moviePick == int(movieFiles.size())) {
            const std::string loc = utf8(root);
            ui::showOpenFileDialog("movie", onMoviePicked, nullptr, kMovieFilter, 1,
                                   root.empty() ? nullptr : loc.c_str(), false);
        }
        y += size::field + space::xs + space::sm;
        caption(
            "Movies play in Play and on the disc image: Movie.Play(\"INTRO\") plays intro.str, with intro.srt's "
            "subtitles when it is listed too; Movie.PlayOn a .sbs on a mesh.",
            color::textFaint);
        if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty()) {
            // Scripted tests: the whole list after every change, one block.
            std::string block = "disc movies: " + std::to_string(movies.size()) + " movies";
            for (size_t i = 0; i < movies.size(); ++i)
                block += "\ndisc movies: " + movies[i] + " " + (i < mvInfo.size() ? mvInfo[i] : std::string("missing"));
            scriptLine("discmovies", block);
        }

        // Songs: the tracker modules Music.Play finds under MUSIC/, from a copy of the list as above.
        const std::vector<std::string> songs = ds.songs;
        {
            std::optional<std::string> picked;
            {
                std::lock_guard<std::mutex> lock(g_songMutex);
                picked.swap(g_songPicked);
            }
            if (picked && !root.empty()) {
                splash::DiscSettings next = ds;
                next.songs.push_back(discPath(root, *picked));
                save(std::move(next));
            }
        }
        // Each song's voices and sound RAM, or why it does not convert; converted again only when its file changes.
        static std::vector<std::string> sgFor, sgInfo;
        static double sgAt = -1;
        static editor::FileCache<std::string> sgCache;
        if (sgFor != songs || now - sgAt > 1.0) {
            sgFor = songs;
            sgAt = now;
            sgInfo.clear();
            for (const std::string& rel : songs) {
                const fs::path p = root.empty() ? fs::path(std::u8string(rel.begin(), rel.end()))
                                                : root / fs::path(std::u8string(rel.begin(), rel.end()));
                sgInfo.push_back(sgCache.get(p, [](const fs::path& file) {
                    std::error_code fe;
                    if (!fs::is_regular_file(file, fe)) return std::string("!missing");
                    if (!splash::movieNameFits(file)) return std::string("!name too long");
                    try {
                        const splash::Song song = splash::loadSong(file);
                        char b[48];
                        std::snprintf(b, sizeof b, "%u voices  %zu KB sound", song.channels,
                                      (song.samples.data.size() + 1023) / 1024);
                        return std::string(b);
                    } catch (const std::exception& e) {
                        return std::string("!") + e.what();
                    }
                }));
            }
        }

        caption("Songs (XM)", color::textDim);
        int sRemove = -1;
        for (size_t i = 0; i < songs.size(); ++i) {
            const ImRect rr(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + 28));
            nameRect("disc.song" + std::to_string(i), rr);
            const float ty = centerY(f.regular, type::body, rr.Min.y, rr.Max.y);
            const fs::path rp(std::u8string(songs[i].begin(), songs[i].end()));
            const std::string file = utf8(rp.filename());
            std::string d = i < sgInfo.size() ? sgInfo[i] : std::string();
            const bool bad = !d.empty() && d[0] == '!';
            if (bad) d.erase(0, 1);
            const float bw = 22;
            const float right = rr.Max.x - bw - 8;
            const float nameW = f.regular->CalcTextSizeA(type::body, FLT_MAX, 0, file.c_str()).x;
            const float left = rr.Min.x + space::xs + nameW + space::sm;
            const float dw = f.regular->CalcTextSizeA(type::body, FLT_MAX, 0, d.c_str()).x;
            dl->AddText(f.regular, type::body, ImVec2(rr.Min.x + space::xs, ty), color::text, file.c_str(), nullptr);
            // The converter's reason can be longer than the row: cut there, whole in the tooltip.
            const ImVec4 clip(left, rr.Min.y, right, rr.Max.y);
            dl->AddText(f.regular, type::body, ImVec2(std::max(left, right - dw), ty),
                        bad ? color::warn : color::textDim, d.c_str(), nullptr, 0.0f, &clip);
            ImGui::PushID(int(3000 + i));
            if (bad) {
                interact("songwhy", ImRect(ImVec2(left, rr.Min.y), ImVec2(right, rr.Max.y)));
                tooltip(d.c_str());
            }
            const ImRect del(ImVec2(rr.Max.x - bw, rr.Min.y + 3), ImVec2(rr.Max.x, rr.Max.y - 3));
            nameRect("disc.song" + std::to_string(i) + ".remove", del);
            if (iconButton("sremove", del, icon::x, false, "Remove song")) sRemove = int(i);
            ImGui::PopID();
            y += 28;
        }
        if (sRemove >= 0) {
            splash::DiscSettings next = ds;
            next.songs.erase(next.songs.begin() + sRemove);
            save(std::move(next));
        }
        const std::vector<std::string>& songFileList = projectFileLists(root, now).songs;
        std::vector<const char*> addSongs;
        for (const std::string& a : songFileList) addSongs.push_back(a.c_str());
        addSongs.push_back("Choose file...");
        const ImRect addSongRow(ImVec2(x0 + space::sm, y + space::xs),
                                ImVec2(x0 + space::sm + 220, y + space::xs + size::field));
        nameRect("disc.addsong", addSongRow);
        const int songPick = dropdownMenu("disc.addsong", addSongRow, icon::plus, "Add song", addSongs, -1);
        if (songPick >= 0 && songPick < int(songFileList.size())) {
            splash::DiscSettings next = ds;
            next.songs.push_back(songFileList[size_t(songPick)]);
            save(std::move(next));
        } else if (songPick == int(songFileList.size())) {
            const std::string loc = utf8(root);
            ui::showOpenFileDialog("song", onSongPicked, nullptr, kSongFilter, 2, root.empty() ? nullptr : loc.c_str(),
                                   false);
        }
        y += size::field + space::xs + space::sm;
        caption(
            "Songs play on the sound chip, in Play and on the disc image: Music.Play(\"NIGHT\") plays night.xm, "
            "through scene loads too. A song takes a voice per channel from Audio.Play.",
            color::textFaint);
        if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty()) {
            std::string block = "disc songs: " + std::to_string(songs.size()) + " songs";
            for (size_t i = 0; i < songs.size(); ++i)
                block += "\ndisc songs: " + songs[i] + " " + (i < sgInfo.size() ? sgInfo[i] : std::string("missing"));
            scriptLine("discsongs", block);
        }

        if (namedRectsOn() && ImGui::GetFrameCount() > 1 && !root.empty()) {
            // Scripted tests: the settings after every change.
            static std::string reportedVolume, reportedLicence, reportedError;
            auto report = [](std::string& last, const std::string& now2) {
                if (last == now2) return;
                last = now2;
                if (now2.empty()) return;
                std::printf("%s\n", now2.c_str());
                std::fflush(stdout);
            };
            report(reportedVolume, "disc: volume " + (ds.volume.empty() ? std::string("default") : ds.volume));
            report(reportedLicence, "disc: licence " + (cur == 0   ? std::string("none")
                                                        : cur == 1 ? std::string("psxsplash")
                                                                   : licenceFile));
            report(reportedError, licenceError.empty() ? std::string() : "disc: licence error " + licenceError);
        }
        endSectionCard(dl, sOpen, x0, x1, stop, y);
    }
}

}  // namespace mainscreen

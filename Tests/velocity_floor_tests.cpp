// velocity_floor_tests.cpp - the velocity floor is 1 (QBX-337, the author's
// decision of 2026-12-01; DESIGN §2).
//
// A MIDI 1.0 note-on at velocity 0 is a note-off, so no velocity range starts
// below 1:
//   F1 the crossfade edge: a layer 1..127 with velFade > 0 in a zone at the
//      default range has nothing below it to fade against, so velocity 1 plays
//      at full level (before QBX-337 the default zone started at 0 and the
//      layer faded in from silence at 1). Built in code, read from a file with
//      no velLo, and read from an old file with velLo="0".
//   F2 the defaults and the table: Zone, Layer and their table range are 1..127;
//      a command's absolute velocity 0 is refused, a relative edit clamps at 1.
//   F3 a stored 0 reads as 1: a program file's velLo/velHi="0" loads as 1, and
//      that program equals the one written with 1 (it sounds the same).
//   F4 a library overlay stays consistent: a stored set-zone / set-layer whose
//      value or `.was` is 0 applies as 1 on both sides (neither refused nor
//      drifted on a base read from an old file), add-zone / add-layer written
//      with velLo="0" (every one an older core wrote) apply as 1, and the
//      overlay still writes back its own bytes.
//   F5 a lower neighbour still fades: the fix moves only the zone's bottom edge.

#include "nd_edit.h"
#include "nd_instrument.h"
#include "nd_overlay.h"
#include "nd_program_xml.h"
#include "render_util.h"
#include "test_util.h"

using namespace nd;
using namespace ndtest;

namespace {

constexpr double kRate = 48000.0;
size_t at(double seconds) { return static_cast<size_t>(std::llround(seconds * kRate)); }

Program parsed(const std::string& text) {
    const ProgramParseResult r = parseProgram(text);
    if (!r.ok) note("did not parse: " + r.error);
    return r.program;
}

// The RMS of key 60 at `vel` over [0.05 s, 0.15 s): the program's first
// layer plays a 500 Hz sine, velocity -> level off so only the crossfade
// gain moves the level.
double levelAt(Program prog, int vel) {
    for (Zone& z : prog.zones) z.velToLevel = 0.0;
    Instrument inst;
    inst.prepare(kRate);
    install(inst, prog);
    inst.setSample(prog.zones[0].layers[0].id, Sample::mono(kRate, sine(500.0, kRate, 0.5)));
    const Stereo a = render(inst, {on(0, 60, vel)}, static_cast<int64_t>(at(0.2)));
    return rms(a.l, at(0.05), at(0.15));
}

// One zone over every key, its range as given (or the default), one layer.
Program oneLayer(int layerLo, int layerHi, int fade, int zoneLo = -1) {
    Program p;
    Zone z = fullZone(PlayMode::Gated, 60);
    if (zoneLo >= 0) z.velLo = zoneLo;
    z.layers[0].velLo = layerLo;
    z.layers[0].velHi = layerHi;
    z.layers[0].velFade = fade;
    addZone(p, z);
    return p;
}

const char* const kOldBase = R"(<NassauDigitalProgram version="1" name="Old" nextId="5">
  <zone id="1" keyLo="0" keyHi="127" velLo="0" velHi="127" rootKey="60" mode="gated">
    <layer id="2" src="a.wav" velLo="1" velHi="127" velFade="8"/>
  </zone>
  <zone id="3" keyLo="0" keyHi="127" velLo="0" velHi="0" rootKey="60" mode="gated">
    <layer id="4" src="b.wav" velLo="0" velHi="0"/>
  </zone>
</NassauDigitalProgram>
)";

}  // namespace

int main() {
    std::printf("=== NassauDigital core: the velocity floor is 1 (QBX-337) ===\n");

    // ------------------------------------------------------------------ F1 ---
    group("F1 a layer 1..127 with velFade in a zone at the default range does not fade at velocity 1");
    {
        const double ref = levelAt(oneLayer(1, 127, 0), 1);  // velFade 0: no fade at all
        const double code = levelAt(oneLayer(1, 127, 8), 1);
        note("velocity 1, velFade 0: rms " + std::to_string(ref) + "; velFade 8: rms " + std::to_string(code));
        check("the reference plays (velocity 1, velFade 0)", ref > 0.1);
        check("built in code, zone at the default: velocity 1 plays at full level (within 1e-6 of velFade 0)",
              std::fabs(code / ref - 1.0) < 1e-6);
        check("...and so does velocity 4, inside where the fade would be", std::fabs(levelAt(oneLayer(1, 127, 8), 4) /
                                                                                     levelAt(oneLayer(1, 127, 0), 4) -
                                                                                 1.0) < 1e-6);
        const double explicit0 = levelAt(oneLayer(1, 127, 8, 0), 1);
        check("built in code with the zone's velLo set to 0: velocity 1 plays at full level (compile's floor)",
              std::fabs(explicit0 / ref - 1.0) < 1e-6);
        const Program noAttr = parsed(R"(<NassauDigitalProgram version="1">
  <zone id="1" rootKey="60"><layer id="2" velLo="1" velHi="127" velFade="8"/></zone>
</NassauDigitalProgram>)");
        check("read from a file whose zone has no velLo: velocity 1 at full level",
              !noAttr.zones.empty() && std::fabs(levelAt(noAttr, 1) / ref - 1.0) < 1e-6);
        const Program old = parsed(kOldBase);
        check("read from an old file whose zone says velLo=\"0\": velocity 1 at full level",
              !old.zones.empty() && std::fabs(levelAt(old, 1) / ref - 1.0) < 1e-6);
    }

    // ------------------------------------------------------------------ F2 ---
    group("F2 the defaults and the table are 1..127; a command's velocity 0 is refused");
    {
        check("Zone{}.velLo == 1 and Layer{}.velLo == 1 (velHi 127)",
              Zone{}.velLo == 1 && Layer{}.velLo == 1 && Zone{}.velHi == 127 && Layer{}.velHi == 127);
        const ZoneParam* zl = findZoneParam("velLo");
        const ZoneParam* zh = findZoneParam("velHi");
        const LayerParam* ll = findLayerParam("velLo");
        const LayerParam* lh = findLayerParam("velHi");
        check("the table's range of zone and layer velLo / velHi is [1, 127]",
              zl && zh && ll && lh && zl->minValue == 1 && zh->minValue == 1 && ll->minValue == 1 &&
                  lh->minValue == 1 && zl->maxValue == 127 && lh->maxValue == 127);
        Program p = oneLayer(10, 127, 0);
        p.zones[0].velLo = 10;
        const uint32_t zid = p.zones[0].id, lid = p.zones[0].layers[0].id;
        const EditResult z0 = setZones(p, ZoneScope::zones({zid}), {ParamEdit::absolute("velLo", "0")});
        const EditResult l0 = setLayers(p, {lid}, {ParamEdit::absolute("velHi", "0")});
        note("refusals: \"" + z0.error + "\", \"" + l0.error + "\"");
        check("an absolute velLo=0 on a zone and velHi=0 on a layer are refused, changing nothing",
              !z0.ok && !l0.ok && p.zones[0].velLo == 10 && p.zones[0].layers[0].velHi == 127);
        const EditResult rel = setZones(p, ZoneScope::zones({zid}), {ParamEdit::by("velLo", -50)});
        check("a relative edit of -50 from 10 clamps at 1", rel.ok && p.zones[0].velLo == 1);
        const EditResult one = setLayers(p, {lid}, {ParamEdit::absolute("velLo", "1")});
        check("an absolute velLo=1 is accepted", one.ok && p.zones[0].layers[0].velLo == 1);
    }

    // ------------------------------------------------------------------ F3 ---
    group("F3 a stored velLo / velHi of 0 reads as 1, and writes back as 1");
    {
        const ProgramParseResult r = parseProgram(kOldBase);
        check("an old file with velLo=\"0\" and velHi=\"0\" loads", r.ok);
        if (!r.ok) note(r.error);
        const Program& p = r.program;
        check("zone 1: velLo 0 -> 1, velHi 127 untouched; its layer's velLo 1 untouched",
              r.ok && p.zones[0].velLo == 1 && p.zones[0].velHi == 127 && p.zones[0].layers[0].velLo == 1);
        check("zone 3 and its layer: velLo and velHi 0 -> 1",
              r.ok && p.zones[1].velLo == 1 && p.zones[1].velHi == 1 && p.zones[1].layers[0].velLo == 1 &&
                  p.zones[1].layers[0].velHi == 1);
        std::string same = kOldBase;
        for (const char* a : {"velLo=\"0\"", "velHi=\"0\""})
            for (size_t i; (i = same.find(a)) != std::string::npos;) same.replace(i + 7, 1, "1");
        const Program q = parsed(same);
        check("it equals the same file written with 1 (so it plays the same)", r.ok && q == p);
        const std::string w = writeProgram(p);
        check("it writes back with velLo=\"1\", and no velocity 0",
              w.find("velLo=\"1\"") != std::string::npos && w.find("velLo=\"0\"") == std::string::npos &&
                  w.find("velHi=\"0\"") == std::string::npos);
        check("a negative velocity is still refused (velLo=\"-1\")",
              !parseProgram(R"(<NassauDigitalProgram version="1"><zone id="1" velLo="-1"/></NassauDigitalProgram>)").ok);
        check("velocity 128 is still refused",
              !parseProgram(R"(<NassauDigitalProgram version="1"><zone id="1" velHi="128"/></NassauDigitalProgram>)").ok);
    }

    // ------------------------------------------------------------------ F4 ---
    group("F4 overlay: a stored 0 reads as 1 on both sides of the pair, and in add-zone / add-layer");
    {
        const Program base = parsed(kOldBase);
        // Made by an older core on the old base: zone 1's velLo was 0 there.
        const char* kOverlay = R"(<NassauDigitalOverlay version="1" base="Old.ndp">
  <set-zone zone="1" velLo="5" velLo.was="0"/>
  <set-layer layer="2" velHi="0" velHi.was="127"/>
  <add-zone zone="1000000" keyLo="0" keyHi="127" velLo="0" velHi="127" rootKey="60"/>
  <add-layer layer="1000001" zone="1000000" src="c.wav" velLo="0" velHi="127" velFade="8"/>
  <set-zone zone="3" velHi="0" velHi.was="0"/>
</NassauDigitalOverlay>
)";
        const OverlayParseResult op = parseOverlay(kOverlay);
        check("the overlay parses", op.ok);
        const OverlayResult r = applyOverlay(base, op.overlay);
        std::string states;
        for (const OverlayEditReport& e : r.edits) {
            states += std::to_string(static_cast<int>(e.state)) + (e.error.empty() ? "" : " (" + e.error + ")") + " ";
            for (const OverlayDrift& d : e.drift) states += "[" + d.attr + " " + d.was + "->" + d.now + "] ";
        }
        note("edit states (0 = applied): " + states);
        bool allApplied = r.edits.size() == 5;
        for (const OverlayEditReport& e : r.edits) allApplied = allApplied && e.state == OverlayEditState::Applied;
        check("every edit applies, none refused and none drifted", allApplied);
        const Zone* z1 = r.program.findZone(1);
        const Zone* added = r.program.findZone(1000000);
        const Layer* l2 = r.program.findLayer(2).second;
        const Zone* z3 = r.program.findZone(3);
        check("set-zone velLo 0 -> 5 applied (zone 1 velLo 5)", z1 && z1->velLo == 5);
        check("set-layer velHi=\"0\" applied as 1 (layer 2 velHi 1)", l2 && l2->velHi == 1);
        check("add-zone and add-layer with velLo=\"0\" applied as 1",
              added && added->velLo == 1 && added->layers.size() == 1 && added->layers[0].velLo == 1);
        check("set-zone velHi=\"0\" with velHi.was=\"0\" on a zone read as 1: no drift, velHi 1", z3 && z3->velHi == 1);
        const std::string written = writeOverlay(op.overlay);
        check("the overlay is kept as written: its 0s are written back, not rewritten to 1",
              written.find("velLo=\"5\" velLo.was=\"0\"") != std::string::npos &&
                  written.find("velHi=\"0\" velHi.was=\"127\"") != std::string::npos &&
                  written.find("keyHi=\"127\" velLo=\"0\"") != std::string::npos);

        // The reverse: an overlay recorded by THIS core on a base read from an
        // old file names 1 as the value it replaced; a base written later
        // with 1 does not drift it either.
        Overlay ov;
        Program current = base;
        const RecordedEdit rec = recordZoneEdit(ov, current, ZoneScope::zones({1}), {ParamEdit::absolute("velLo", "7")});
        const std::string* was = rec.ok && !ov.edits.empty() ? ov.edits[0].attribute("velLo.was") : nullptr;
        check("an edit recorded now on the old base stores velLo.was=\"1\"", was && *was == "1");
        std::string rewritten = kOldBase;
        for (size_t i; (i = rewritten.find("velLo=\"0\"")) != std::string::npos;) rewritten.replace(i, 9, "velLo=\"1\"");
        const OverlayResult again = applyOverlay(parsed(rewritten), ov);
        check("...and applies without drift on the base rewritten with 1",
              again.edits.size() == 1 && again.edits[0].state == OverlayEditState::Applied);
    }

    // ------------------------------------------------------------------ F5 ---
    group("F5 a layer above the zone's bottom still fades in from it");
    {
        const double ref = levelAt(oneLayer(20, 127, 0), 20);
        const double edge = levelAt(oneLayer(20, 127, 8), 20);
        const double mid = levelAt(oneLayer(20, 127, 8), 24);
        note("layer 20..127 fade 8: velocity 20 rms " + std::to_string(edge) + ", 24 rms " + std::to_string(mid) +
             " (no fade: " + std::to_string(ref) + ")");
        check("velocity 20 (the layer's bottom, above the zone's) is silent: sin(0)", edge < 1e-6 && ref > 0.1);
        check("velocity 24 (half the fade) is at sin(pi/4) of full level, +-1e-3",
              std::fabs(mid / levelAt(oneLayer(20, 127, 0), 24) - std::sin(kPi / 4.0)) < 1e-3);
    }

    return summary("velocity_floor_tests");
}

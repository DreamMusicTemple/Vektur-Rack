// Original factory presets. Values are given by permanent parameter id; anything not listed is the default.
#include "vektur/Factory.h"

namespace vektur {

const std::vector<Preset>& presets() {
    static const std::vector<Preset> p = {
        // VORTEX-VA: oscillators 0-17, filter 100-106, amp env 107-110, filter env 111-114, mod env 115-118, LFOs 119-126, voice 127-133, matrix from 134
        {"inst.vortex", "Seven sisters", "Lead", {{4, 7}, {5, .32f}, {6, .9f}, {7, 0}, {9, -1}, {12, .3f}, {101, 9000}, {104, .1f}, {109, .9f}, {110, 350}, {133, -9}}},
        {"inst.vortex", "Sync razor", "Lead", {{0, 0}, {3, 7}, {12, 0}, {15, 1}, {101, 12000}, {104, 0}, {115, 2}, {116, 900}, {117, 0}, {128, 2}, {127, 60}, {134, 4}, {135, 1}, {136, .6f}, {133, -9}}},
        {"inst.vortex", "Hollow square", "Lead", {{0, 1}, {1, .5f}, {7, 1}, {8, .3f}, {10, 7}, {12, .35f}, {101, 2600}, {102, .3f}, {127, 45}, {128, 2}, {134, 2}, {135, 1}, {136, .01f}}},
        {"inst.vortex", "Rubber floor", "Bass", {{2, -1}, {7, 1}, {9, -1}, {13, .7f}, {101, 180}, {102, .4f}, {104, .5f}, {112, 180}, {113, .05f}, {110, 80}, {128, 2}, {127, 25}, {133, -4}}},
        {"inst.vortex", "Growl under", "Bass", {{2, -1}, {4, 3}, {9, -2}, {16, .35f}, {100, 0}, {101, 420}, {102, .45f}, {105, 14}, {119, 2.5f}, {128, 1}, {134, 1}, {135, 7}, {136, .3f}, {133, -9}}},
        {"inst.vortex", "Slow dawn", "Pad", {{4, 7}, {5, .4f}, {6, 1}, {7, 2}, {12, .4f}, {101, 700}, {107, 1800}, {109, .9f}, {110, 3500}, {111, 3000}, {112, 4000}, {113, .5f}, {119, .09f}, {134, 1}, {135, 7}, {136, .2f}, {133, -8}}},
        {"inst.vortex", "Glass choir", "Pad", {{0, 4}, {17, 2}, {1, .4f}, {4, 5}, {7, 4}, {10, 12}, {100, 2}, {101, 1400}, {102, .1f}, {107, 900}, {110, 2600}, {119, .2f}, {134, 1}, {135, 3}, {136, .4f}, {133, 0}}},
        {"inst.vortex", "Paper pluck", "Pluck", {{0, 1}, {1, .25f}, {101, 500}, {102, .25f}, {104, .6f}, {108, 350}, {109, 0}, {110, 300}, {112, 140}, {113, 0}, {133, -3}}},
        {"inst.vortex", "Brass section", "Keys", {{4, 3}, {5, .18f}, {101, 700}, {104, .5f}, {107, 35}, {111, 60}, {112, 700}, {113, .5f}, {109, .85f}, {110, 200}, {133, -7}}},
        {"inst.vortex", "Engine room", "Texture", {{0, 0}, {9, -2}, {16, .8f}, {14, .1f}, {100, 5}, {101, 160}, {102, .7f}, {107, 600}, {110, 2500}, {119, .15f}, {134, 1}, {135, 7}, {136, .35f}, {137, 2}, {138, 6}, {139, .3f}, {133, -9}}},
        // SPECTRA: per oscillator table, position, warp mode, amount, semitone, unison, detune, spread
        {"inst.spectra", "Morphing vowels", "Pad", {{0, 2}, {5, 5}, {6, .3f}, {8, 7}, {16, .25f}, {101, 5000}, {107, 700}, {110, 2400}, {119, .13f}, {134, 1}, {135, 3}, {136, .5f}, {133, -8}}},
        {"inst.spectra", "Folded steel", "Lead", {{0, 10}, {1, .35f}, {5, 3}, {8, 0}, {101, 8000}, {112, 600}, {128, 2}, {127, 40}, {134, 3}, {135, 3}, {136, .4f}, {133, -9}}},
        {"inst.spectra", "Neon worm", "Bass", {{0, 8}, {1, .2f}, {4, -12}, {5, 1}, {16, .2f}, {8, 0}, {12, -12}, {101, 900}, {102, .35f}, {119, 3}, {120, 1}, {121, 8}, {128, 1}, {134, 1}, {135, 3}, {136, .35f}, {137, 1}, {138, 7}, {139, .3f}, {133, -7}}},
        {"inst.spectra", "Sync tower", "Lead", {{0, 0}, {1, .66f}, {2, 1}, {3, .4f}, {5, 3}, {16, 0}, {101, 9000}, {116, 1200}, {117, .2f}, {128, 1}, {133, -9}}},
        {"inst.spectra", "Cold bells", "Keys", {{0, 3}, {1, .6f}, {5, 1}, {8, 6}, {9, .4f}, {12, 12}, {16, .35f}, {17, .1f}, {101, 9000}, {108, 1800}, {109, 0}, {110, 1800}, {133, -5}}},
        {"inst.spectra", "Drawbar ghost", "Keys", {{0, 9}, {1, .5f}, {5, 1}, {8, 9}, {9, .9f}, {12, 12}, {13, 1}, {16, .3f}, {101, 6000}, {107, 5}, {109, 1}, {110, 60}, {130, 0}, {123, 6}, {134, 2}, {135, 1}, {136, .006f}}},
        {"inst.spectra", "Static bloom", "Texture", {{0, 11}, {5, 5}, {6, .6f}, {8, 5}, {16, .5f}, {100, 6}, {101, 300}, {102, .6f}, {107, 1500}, {110, 4000}, {119, .05f}, {122, 6}, {134, 1}, {135, 3}, {136, .8f}, {137, 1}, {138, 4}, {139, -.7f}, {133, -9}}},
        {"inst.spectra", "Glass pluck", "Pluck", {{0, 6}, {1, .2f}, {5, 3}, {16, .2f}, {101, 1200}, {104, .5f}, {108, 500}, {109, 0}, {110, 500}, {112, 200}, {113, 0}, {133, -4}}},
        // TESSERA: per oscillator table, index, motion, formant, semitone, scatter, width
        {"inst.tessera", "Frozen crowd", "Pad", {{0, 2}, {2, .08f}, {5, .4f}, {6, 1}, {7, 7}, {9, .05f}, {101, 4000}, {107, 1200}, {110, 3500}, {133, -4}}},
        {"inst.tessera", "Talking reed", "Lead", {{0, 2}, {2, 0}, {3, 5}, {6, .1f}, {14, 0}, {101, 6000}, {128, 2}, {127, 50}, {119, .7f}, {134, 1}, {135, 3}, {136, .45f}}},
        {"inst.tessera", "Sand organ", "Keys", {{0, 9}, {1, .4f}, {2, .3f}, {5, .2f}, {7, 0}, {8, .5f}, {11, 12}, {14, .3f}, {101, 5000}, {109, 1}, {110, 150}}},
        {"inst.tessera", "Grit bass", "Bass", {{0, 8}, {2, .6f}, {4, -12}, {6, .1f}, {7, 1}, {11, -12}, {14, .4f}, {101, 500}, {102, .3f}, {104, .4f}, {112, 260}, {113, .1f}, {131, 2}, {132, .4f}, {128, 1}, {133, -4}}},
        {"inst.tessera", "Swarm", "Texture", {{0, 11}, {2, 1.5f}, {5, 1}, {6, 1}, {7, 5}, {9, -1.2f}, {12, 1}, {14, .5f}, {100, 2}, {101, 1800}, {107, 800}, {110, 2500}, {133, 0}}},
        {"inst.tessera", "Clay marimba", "Pluck", {{0, 3}, {2, .2f}, {3, -5}, {6, .4f}, {14, 0}, {101, 2500}, {104, .3f}, {108, 450}, {109, 0}, {110, 450}, {133, 0}}},
        // HEXAFM: operator * 20 + level 0, ratio 1, detune 4, attack 5, decay 6, sustain 7, release 8, velocity 9, feedback 10
        {"inst.hexafm", "Tine piano", "Keys", {{200, 11}, {0, .9f}, {6, 3000}, {7, 0}, {8, 350}, {20, .5f}, {26, 900}, {27, .1f}, {40, .5f}, {41, 1}, {44, 4}, {46, 2600}, {47, 0}, {60, .32f}, {61, 14}, {66, 160}, {67, 0}, {80, .25f}, {81, 2}, {86, 1500}, {87, 0}, {211, 0}}},
        {"inst.hexafm", "Solid bass", "Bass", {{200, 0}, {1, .5f}, {7, .7f}, {8, 90}, {20, .55f}, {21, .5f}, {26, 220}, {27, .15f}, {40, .3f}, {41, 1}, {46, 90}, {47, 0}, {209, 2}, {208, 25}}},
        {"inst.hexafm", "Church metal", "Bell", {{200, 10}, {6, 7000}, {7, 0}, {8, 4000}, {20, .55f}, {21, 3.5f}, {26, 4000}, {27, 0}, {40, .4f}, {41, 2.76f}, {46, 4500}, {47, 0}, {48, 2500}, {60, .3f}, {61, 5.4f}, {66, 2000}, {67, 0}, {80, .3f}, {81, .5f}, {86, 6000}, {87, 0}, {100, 0}}},
        {"inst.hexafm", "Reed box", "Lead", {{200, 0}, {5, 40}, {7, 1}, {8, 80}, {20, .4f}, {21, 1}, {27, .9f}, {25, 60}, {30, .4f}, {209, 2}, {208, 40}, {202, 5.5f}, {204, .05f}}},
        {"inst.hexafm", "Slow comets", "Pad", {{200, 1}, {5, 1200}, {7, .9f}, {8, 3000}, {20, .35f}, {21, 2}, {25, 2500}, {27, .8f}, {28, 3000}, {60, .7f}, {61, 2.01f}, {65, 1800}, {67, .8f}, {68, 3500}, {80, .3f}, {81, 3}, {85, 3000}, {87, .7f}, {88, 3000}, {202, .2f}, {205, .5f}, {211, -3}}},
        {"inst.hexafm", "Clang lab", "Texture", {{200, 4}, {6, 2500}, {7, .1f}, {20, .6f}, {21, 1.41f}, {40, .5f}, {41, 2.73f}, {47, .3f}, {60, .4f}, {61, 5.19f}, {67, .2f}, {203, 5}, {202, 7}, {205, .7f}, {211, -5}}},
        {"inst.hexafm", "Wood block", "Pluck", {{200, 0}, {6, 260}, {7, 0}, {8, 200}, {20, .6f}, {21, 3.9f}, {26, 40}, {27, 0}, {211, 0}}},
        // RESONATOR: model, excitation, hardness, position, decay, material, damping, stiffness, body size, body level, breath
        {"inst.resonator", "Steel strings", "String", {{2, .75f}, {3, .14f}, {4, 6}, {5, .2f}, {6, .25f}, {8, .55f}, {9, .5f}}},
        {"inst.resonator", "Felt harp", "String", {{2, .3f}, {3, .35f}, {4, 7}, {5, .35f}, {6, 3}, {9, .4f}, {16, 0}}},
        {"inst.resonator", "Stiff wire", "String", {{1, 1}, {2, .8f}, {4, 8}, {5, .12f}, {6, 1.5f}, {7, .6f}, {9, .2f}}},
        {"inst.resonator", "Pan pipe", "Wind", {{0, 1}, {1, 2}, {2, .6f}, {4, 1}, {5, .4f}, {6, .08f}, {10, .8f}, {11, .2f}}},
        {"inst.resonator", "Rosewood bars", "Mallet", {{0, 2}, {1, 1}, {2, .5f}, {4, 1.4f}, {5, .5f}, {6, 1.1f}, {8, .4f}, {9, .3f}, {16, -3}}},
        {"inst.resonator", "Temple bowl", "Mallet", {{0, 3}, {1, 1}, {2, .4f}, {4, 14}, {5, .15f}, {6, 5}, {9, 0}, {16, -5}}},
        {"inst.resonator", "Tin plate", "Mallet", {{0, 4}, {1, 1}, {2, .95f}, {4, 2.5f}, {5, .1f}, {6, 1.8f}, {16, -11}}},
        {"inst.resonator", "Frame drum", "Mallet", {{0, 5}, {1, 1}, {2, .5f}, {4, .9f}, {5, .7f}, {6, .8f}, {8, .8f}, {9, .6f}, {16, -6}}},
        // LOWLINE
        {"inst.lowline", "Acid thread", "Bass", {{2, 0}, {3, .5f}, {4, 220}, {5, .85f}, {6, .6f}, {7, 220}, {9, 60}, {10, -4}}},
        {"inst.lowline", "Sub anchor", "Bass", {{0, 1}, {2, 1}, {3, 0}, {4, 120}, {5, .1f}, {6, .1f}, {7, 300}, {8, 120}, {10, 3}}},
        {"inst.lowline", "Punch clock", "Bass", {{0, .4f}, {2, .6f}, {3, .3f}, {4, 160}, {5, .3f}, {6, .75f}, {7, 90}, {8, 50}}},
        {"inst.lowline", "Rubber pulse", "Bass", {{0, 1}, {1, .7f}, {2, .3f}, {4, 400}, {5, .5f}, {6, .35f}, {7, 350}, {9, 120}}},
        {"inst.lowline", "Overdriven", "Bass", {{0, .2f}, {2, .5f}, {3, 1}, {4, 600}, {5, .4f}, {6, .4f}, {10, -7}}},
        // IMPACT-16: pad n is 100 + 10n (model, tune, decay, tone, level, pan, choke, output); effects at 300 + 10n (drive, punch, layer, layer level, layer tune, crush)
        {"inst.impact16", "House keys", "Kit", {{102, .6f}, {103, .25f}, {301, .3f}, {110, 2}, {114, .7f}, {312, 2}, {313, .4f}, {134, .5f}, {144, .5f}}},
        {"inst.impact16", "Broken radio", "Kit", {{300, .4f}, {305, .3f}, {310, .3f}, {315, .5f}, {325, .5f}, {335, .6f}, {345, .6f}, {101, 3}, {111, -3}, {385, .5f}}},
        {"inst.impact16", "Deep and slow", "Kit", {{101, -5}, {102, .95f}, {103, .1f}, {300, .15f}, {111, -4}, {112, .8f}, {312, 3}, {313, .5f}, {131, -4}, {141, -4}, {142, .8f}}},
        {"inst.impact16", "Tight electro", "Kit", {{101, 3}, {102, .35f}, {103, .7f}, {301, .5f}, {104, .55f}, {114, .5f}, {134, .5f}, {124, .5f}, {111, 5}, {112, .3f}, {311, .6f}, {132, .3f}, {133, .9f}, {142, .3f}, {122, .3f}}},
        {"inst.impact16", "Warehouse", "Kit", {{102, .7f}, {103, .5f}, {300, .7f}, {302, 2}, {303, .15f}, {310, .5f}, {114, .6f}, {130, 8}, {132, .1f}, {134, .4f}, {340, .4f}}},
        // Effects
        {"fx.distortion", "Tape kiss", "Subtle", {{0, 2}, {1, 6}, {2, .3f}, {3, 14000}, {4, -3}}},
        {"fx.distortion", "Bass grit", "Bass", {{0, 1}, {1, 18}, {2, .4f}, {3, 5000}, {4, -11}, {5, .5f}}},
        {"fx.distortion", "Fuzz pedal", "Heavy", {{0, 4}, {1, 26}, {2, .6f}, {3, 4500}, {4, -12}}},
        {"fx.distortion", "Fold lab", "Heavy", {{0, 6}, {1, 14}, {2, .7f}, {3, 9000}, {4, -10}}},
        {"fx.distortion", "Eight bit", "Digital", {{0, 8}, {1, 6}, {2, .75f}, {4, -6}}},
        {"fx.distortion", "Slow clock", "Digital", {{0, 9}, {1, 3}, {2, .4f}, {3, 8000}, {4, -5}}},
        {"fx.delay-matrix", "Dotted eighth", "Tempo", {{2, 6}, {3, .45f}, {12, .3f}}},
        {"fx.delay-matrix", "Dub chamber", "Character", {{2, 6}, {3, .75f}, {4, 250}, {5, 2200}, {6, 9}, {7, .35f}, {12, .4f}}},
        {"fx.delay-matrix", "Wide bounce", "Tempo", {{2, 8}, {3, .5f}, {10, 1}, {11, .4f}, {12, .35f}}},
        {"fx.delay-matrix", "Slapback", "Short", {{0, 95}, {1, 0}, {3, .12f}, {5, 5000}, {12, .35f}}},
        {"fx.delay-matrix", "Endless", "Character", {{2, 5}, {3, 1.02f}, {4, 180}, {5, 3500}, {6, 6}, {7, .3f}, {12, .3f}}},
        {"fx.space-verb", "Small wood", "Room", {{0, 4}, {1, .4f}, {2, .6f}, {3, .5f}, {10, .22f}}},
        {"fx.space-verb", "Concert hall", "Hall", {{0, 28}, {1, 1.3f}, {2, 3}, {3, .45f}, {10, .28f}}},
        {"fx.space-verb", "Gated snare", "Gated", {{0, 5}, {1, .8f}, {2, 4}, {3, .1f}, {7, 1}, {8, -20}, {9, 180}, {10, .45f}}},
        {"fx.space-verb", "Cathedral", "Hall", {{0, 45}, {1, 1.6f}, {2, 8}, {3, .55f}, {5, .5f}, {10, .35f}}},
        {"fx.space-verb", "Bright plate", "Plate", {{0, 0}, {1, .7f}, {2, 1.8f}, {3, .05f}, {4, 250}, {10, .28f}}},
        {"fx.chamber", "Vocal booth", "Room", {{0, 0}, {4, .25f}}}, {"fx.chamber", "Long hall", "Hall", {{0, 2}, {1, 15}, {4, .3f}}}, {"fx.chamber", "Spring tank", "Character", {{0, 4}, {2, 150}, {3, 6000}, {4, .4f}}}, {"fx.chamber", "Rising cloud", "Character", {{0, 5}, {2, 200}, {4, .5f}}},
        {"fx.nebula", "Four corners", "Tempo", {{12, -1}, {15, 1}, {18, -.5f}, {21, .5f}, {30, .4f}, {31, .2f}}},
        {"fx.nebula", "Dust cloud", "Texture", {{31, 1}, {30, .8f}, {33, 3000}, {34, .2f}, {35, .7f}, {36, .6f}, {38, .5f}}},
        {"fx.nebula", "Broken satellite", "Texture", {{2, 8}, {30, .7f}, {34, .7f}, {36, 1}, {33, 4000}, {38, .4f}}},
        {"fx.filter-bank", "Low sweep", "Filter", {{0, 0}, {1, 500}, {2, .5f}, {4, .8f}}}, {"fx.filter-bank", "Telephone band", "Filter", {{0, 2}, {1, 1500}, {2, .2f}}}, {"fx.filter-bank", "Gate wah", "Envelope", {{0, 1}, {1, 250}, {2, .7f}, {3, 6}, {5, .6f}, {6, 180}}},
        {"fx.eq", "Clear the mud", "Mix", {{0, 35}, {3, 300}, {4, -4}, {5, .8f}, {9, 9000}, {10, 2}}}, {"fx.eq", "Smile", "Tone", {{1, 90}, {2, 4}, {3, 700}, {4, -3}, {9, 9000}, {10, 4}}}, {"fx.eq", "Bass and out", "Tone", {{1, 70}, {2, 3}, {11, 4000}}},
        {"fx.imager", "Mono bass, wide top", "Mix", {{0, 200}, {1, 0}, {2, 1.4f}}}, {"fx.imager", "All mono", "Check", {{1, 0}, {2, 0}}},
        {"fx.patina", "Worn cassette", "Tape", {{0, 2}, {1, .7f}}}, {"fx.patina", "Old record", "Vinyl", {{0, 13}, {1, .6f}}}, {"fx.patina", "Through the wall", "Space", {{0, 10}, {1, .9f}}}, {"fx.patina", "Desk warmth", "Subtle", {{0, 15}, {1, .3f}}},
        {"fx.voxmesh", "Clear robot", "Voice", {{0, 2}, {1, 1}, {2, 25}, {5, .6f}}}, {"fx.voxmesh", "Eight-band toy", "Voice", {{0, 0}, {2, 60}, {5, .2f}}}, {"fx.voxmesh", "Giant", "Voice", {{0, 1}, {2, 120}, {3, -7}}},
        // Dynamics
        {"dyn.clamp", "Kick duck", "Sidechain", {{0, -30}, {1, 8}, {2, .5f}, {3, 180}}}, {"dyn.clamp", "Bus glue", "Mix", {{0, -14}, {1, 2}, {2, 25}, {3, 150}, {4, 12}, {5, 2}}}, {"dyn.clamp", "Smash in parallel", "Heavy", {{0, -40}, {1, 12}, {2, 1}, {3, 80}, {5, 14}, {6, .35f}}},
        {"dyn.sluice", "Tight drums", "Gate", {{0, -28}, {4, 15}, {5, 45}}}, {"dyn.sluice", "Soft expander", "Gate", {{0, -40}, {2, -12}, {3, 5}, {5, 250}}},
        {"dyn.triband", "Master polish", "Mix", {{2, 20}, {10, -16}, {11, 2}, {20, -16}, {21, 1.8f}, {30, -20}, {31, 2}, {13, 1}, {33, 1.5f}, {51, 200}}}, {"dyn.triband", "Loud and flat", "Heavy", {{2, 2}, {10, -34}, {11, 6}, {13, 8}, {20, -34}, {21, 6}, {23, 8}, {30, -36}, {31, 6}, {33, 9}, {50, .6f}}},
        {"dyn.peakguard", "Gentle ceiling", "Master", {{0, 2}, {1, -1}, {2, 150}}}, {"dyn.peakguard", "Loud", "Master", {{0, 9}, {1, -1}, {2, 60}}},
        // Modulation and players
        {"mod.orbit", "Slow and slower", "Free", {{0, .12f}, {10, .05f}, {13, 6}}}, {"mod.orbit", "Tempo pair", "Tempo", {{1, 1}, {2, 8}, {11, 1}, {12, 2}, {13, 1}}}, {"mod.orbit", "Seasick", "Free", {{0, 4}, {10, .4f}, {30, .6f}}},
        {"mod.hub", "Living rack", "Free", {{0, .06f}, {10, .11f}, {20, .19f}, {30, .31f}, {110, 2}, {120, 3}, {130, 4}, {140, 8}, {150, 7}}}, {"mod.hub", "Tempo steps", "Tempo", {{1, 1}, {2, 5}, {3, 4}, {11, 1}, {12, 8}, {13, 5}, {21, 1}, {22, 3}, {23, 2}, {120, 3}}},
        {"mod.curve", "Pump", "Level", {{0, 5}, {2, .9f}}},
        {"mod.curve", "Trance gate", "Level", {{0, 3}, {1, 0}, {2, 1}, {100, 1}, {101, 1}, {102, 0}, {103, 1}, {104, 1}, {105, 0}, {106, 1}, {107, 0}, {108, 1}, {109, 1}, {110, 0}, {111, 1}, {112, 0}, {113, 1}, {114, 1}, {115, 0}}},
        {"mod.curve", "Auto wah and pan", "Filter", {{2, 0}, {3, 1}, {13, 1}, {10, 3}, {18, .7f}, {19, 1}}}, {"mod.curve", "Echo throws", "Echo", {{2, 0}, {16, .8f}, {17, 2}, {11, 1}}},
        {"play.arp-engine", "Up two octaves", "Arpeggio", {{102, 2}}}, {"play.arp-engine", "Three against four", "Polyrhythm", {{101, 0}, {200, 1}, {201, 1}, {203, 10}, {206, 12}}}, {"play.arp-engine", "Gapped seven", "Polyrhythm", {{101, 2}, {102, 2}, {105, 7}, {112, 0}, {115, 0}}}, {"play.arp-engine", "Chord stabs", "Chords", {{101, 5}, {103, 8}, {105, 8}, {111, 0}, {112, 0}, {114, 0}, {116, 0}}},
        {"play.scale-chords", "Major sevenths", "Chords", {{2, 4}}}, {"play.scale-chords", "Open minor", "Chords", {{0, 9}, {1, 2}, {2, 3}, {3, 1}}}, {"play.scale-chords", "Pentatonic safety", "Scale", {{0, 9}, {1, 8}, {2, 1}}},
        {"play.note-echo", "Octave ladder", "Pitch", {{0, 3}, {1, 8}, {2, 12}, {3, .6f}}}, {"play.note-echo", "Stutter", "Rhythm", {{0, 7}, {1, 13}, {3, .85f}}},
        {"play.drift", "Four on the floor", "Beat", {{0, 0}, {1, 0}, {4, .12f}, {5, .07f}, {6, .55f}}}, {"play.drift", "Off the grid", "Beat", {{0, .7f}, {1, .7f}, {2, .3f}, {3, .4f}, {4, .35f}, {5, .2f}, {6, .5f}, {7, .4f}}}, {"play.drift", "Only the bones", "Beat", {{0, 1}, {4, .1f}, {5, .05f}, {6, .1f}}},
        // Samplers and console: settings only, so they keep the audio and routing already there
        {"inst.samplecore", "Straight playback", "Sampler", {}}, {"inst.samplecore", "Frozen pad", "Texture", {{2, 2}, {6, 1}, {7, .08f}, {8, 200}, {16, 600}, {19, 1500}}}, {"inst.samplecore", "Slice keys", "Slices", {{9, 1}, {19, 30}}}, {"inst.samplecore", "Backwards", "Texture", {{5, 1}, {16, 30}}},
        {"inst.slicework", "Straight loop", "Loop", {}}, {"inst.slicework", "Glitch engine", "Loop", {{9, .4f}, {10, .35f}, {11, .25f}}}, {"inst.slicework", "Short and dry", "Loop", {{5, .3f}}}, {"inst.slicework", "Low and slow", "Loop", {{4, -7}, {14, 1}, {7, 3500}}}};
    return p;
}

}  // namespace vektur

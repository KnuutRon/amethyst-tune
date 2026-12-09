#pragma once

/*
    Factory presets. Artist presets are "in the style of" starting points built
    from how these vocal sounds are commonly described/recreated. They are not
    official settings and aren't affiliated with or endorsed by any artist.

    Presets deliberately do NOT change Key/Scale (set those to your beat), except
    where scale = -1 means "leave as is".

    Delay sync index: 0=1/16 1=1/8 2=1/8D 3=1/4 4=1/4D 5=1/2
*/
namespace presets
{
    struct Preset
    {
        const char* name;
        float retune;   // ms
        float humanize; // %
        float amount;   // %
        float formant;  // semitones
        float shift;    // semitones
        float doubler;  // %
        float drive;    // %
        float dlyMix;   // %
        float dlyFb;    // %
        int   dlySync;
        float revMix;   // %
        float revSize;  // %
        float mix;      // %
        float output;   // dB
        float flex;     // %
        float protect;  // % consonant protection
    };

    //                                     retune hum  amt   form  shift dbl  drv  dly  fb  sync rev  size mix  out   flex  prot
    inline const Preset kPresets[] = {
        { "Natural Polish",                40.0f, 20.0f, 100.0f, 0.0f,  0.0f,  0.0f,  0.0f,  0.0f, 30.0f, 3, 10.0f, 40.0f, 100.0f,  0.0f, 30.0f, 60.0f },
        { "Travis Scott Style",             2.0f,  0.0f, 100.0f, 0.0f,  0.0f, 35.0f, 20.0f, 22.0f, 45.0f, 4, 38.0f, 88.0f, 100.0f, -1.0f,  0.0f, 50.0f },
        { "Lil Uzi Vert Style",             0.0f,  0.0f, 100.0f, 1.5f,  0.0f, 25.0f, 15.0f, 15.0f, 30.0f, 1, 20.0f, 55.0f, 100.0f,  0.0f,  0.0f, 45.0f },
        { "Playboi Carti Style (Baby)",     5.0f,  0.0f, 100.0f, 4.0f,  3.0f, 15.0f, 30.0f, 10.0f, 25.0f, 1, 20.0f, 50.0f, 100.0f, -1.0f,  0.0f,  0.0f },
        { "Future Style",                   0.0f,  0.0f, 100.0f,-0.5f,  0.0f, 20.0f, 35.0f, 18.0f, 35.0f, 2, 30.0f, 70.0f, 100.0f, -2.0f,  0.0f, 40.0f },
        { "Young Thug Style",               0.0f,  0.0f, 100.0f, 2.0f,  0.0f, 15.0f, 20.0f, 12.0f, 30.0f, 1, 22.0f, 55.0f, 100.0f,  0.0f, 10.0f, 45.0f },
        { "Don Toliver Style",             12.0f, 25.0f, 100.0f, 0.0f,  0.0f, 30.0f,  5.0f, 20.0f, 40.0f, 4, 45.0f, 90.0f, 100.0f, -1.0f, 25.0f, 60.0f },
        { "Gunna Style",                   15.0f, 30.0f, 100.0f, 0.0f,  0.0f, 20.0f, 10.0f, 12.0f, 30.0f, 1, 28.0f, 65.0f, 100.0f,  0.0f, 30.0f, 60.0f },
        { "Lil Baby Style",                 8.0f, 15.0f, 100.0f, 0.0f,  0.0f, 10.0f, 15.0f,  0.0f, 30.0f, 3, 12.0f, 45.0f, 100.0f,  0.0f, 15.0f, 55.0f },
        { "Juice WRLD Style",              18.0f, 35.0f, 100.0f, 0.0f,  0.0f, 25.0f, 10.0f, 25.0f, 40.0f, 3, 40.0f, 80.0f, 100.0f, -1.0f, 35.0f, 60.0f },
        { "Yeat Style",                     0.0f,  0.0f, 100.0f,-1.0f,  0.0f, 30.0f, 55.0f, 10.0f, 30.0f, 1, 25.0f, 60.0f, 100.0f, -3.0f,  0.0f, 35.0f },
        { "Ken Carson Style",               0.0f,  0.0f, 100.0f, 1.0f,  0.0f, 20.0f, 60.0f,  8.0f, 25.0f, 0, 18.0f, 50.0f, 100.0f, -3.0f,  0.0f, 35.0f },
        { "21 Savage Style",               50.0f, 40.0f,  60.0f,-0.5f,  0.0f,  5.0f, 10.0f,  0.0f, 30.0f, 3, 15.0f, 50.0f, 100.0f,  0.0f, 50.0f, 70.0f },
        { "808s Robot",                     0.0f,  0.0f, 100.0f, 0.0f,  0.0f, 10.0f,  5.0f,  0.0f, 30.0f, 3, 25.0f, 60.0f, 100.0f,  0.0f,  0.0f, 20.0f },
        { "Pitched-Down Adlib",             0.0f,  0.0f, 100.0f,-3.0f,-12.0f, 20.0f, 25.0f, 20.0f, 35.0f, 2, 30.0f, 70.0f, 100.0f,  0.0f,  0.0f,  0.0f },
        { "Chipmunk Adlib",                 0.0f,  0.0f, 100.0f, 4.0f, 12.0f, 20.0f, 10.0f, 20.0f, 35.0f, 1, 25.0f, 60.0f, 100.0f, -2.0f,  0.0f,  0.0f },

        // ---- Practical starting points (added in 1.1; append only - saved projects store the index)
        //                                     retune hum  amt   form  shift dbl  drv  dly  fb  sync rev  size mix  out   flex  prot
        { "Transparent Fix",               60.0f, 40.0f, 100.0f, 0.0f,  0.0f,  0.0f,  0.0f,  0.0f, 30.0f, 3,  0.0f, 40.0f, 100.0f,  0.0f, 50.0f, 70.0f },
        { "Rap Verse (Subtle)",            80.0f, 50.0f,  60.0f, 0.0f,  0.0f,  5.0f,  5.0f,  0.0f, 30.0f, 3,  8.0f, 40.0f, 100.0f,  0.0f, 60.0f, 80.0f },
        { "Pop Lead",                      25.0f, 25.0f, 100.0f, 0.0f,  0.0f, 10.0f,  0.0f,  8.0f, 25.0f, 3, 15.0f, 45.0f, 100.0f,  0.0f, 20.0f, 60.0f },
        { "R&B Smooth",                    30.0f, 35.0f, 100.0f, 0.0f,  0.0f, 15.0f,  0.0f, 12.0f, 30.0f, 4, 25.0f, 65.0f, 100.0f, -1.0f, 35.0f, 60.0f },
        { "Melodic Rap",                   10.0f, 10.0f, 100.0f, 0.0f,  0.0f, 20.0f, 10.0f, 12.0f, 30.0f, 1, 20.0f, 55.0f, 100.0f,  0.0f, 10.0f, 55.0f },
        { "Trap Hook (Hard)",               0.0f,  0.0f, 100.0f, 0.0f,  0.0f, 30.0f, 15.0f, 18.0f, 35.0f, 2, 30.0f, 70.0f, 100.0f, -1.0f,  0.0f, 45.0f },
        { "Drill",                          5.0f,  5.0f, 100.0f,-0.5f,  0.0f, 10.0f, 25.0f, 10.0f, 25.0f, 1, 15.0f, 45.0f, 100.0f, -1.0f,  5.0f, 50.0f },
        { "Rage / Emo",                     0.0f,  0.0f, 100.0f, 0.5f,  0.0f, 25.0f, 45.0f, 15.0f, 30.0f, 1, 30.0f, 70.0f, 100.0f, -2.0f,  0.0f, 40.0f },
        { "Afrobeats",                     15.0f, 20.0f, 100.0f, 0.0f,  0.0f, 15.0f,  0.0f, 15.0f, 35.0f, 4, 25.0f, 60.0f, 100.0f,  0.0f, 20.0f, 55.0f },
        { "Backing Vocals (Wide)",         15.0f, 10.0f, 100.0f, 0.0f,  0.0f, 70.0f,  0.0f,  0.0f, 30.0f, 3, 30.0f, 70.0f, 100.0f, -3.0f, 10.0f, 60.0f },
        { "Vocal Stack / Double",           5.0f,  0.0f, 100.0f, 0.0f,  0.0f,100.0f,  5.0f,  0.0f, 30.0f, 3, 15.0f, 50.0f, 100.0f, -2.0f,  0.0f, 50.0f },
        { "Octave Up Layer",                0.0f,  0.0f, 100.0f,-1.0f, 12.0f, 10.0f,  0.0f, 10.0f, 30.0f, 1, 20.0f, 55.0f,  45.0f, -1.0f,  0.0f,  0.0f },
        { "Octave Down Layer",              0.0f,  0.0f, 100.0f, 1.0f,-12.0f, 10.0f, 10.0f, 10.0f, 30.0f, 1, 20.0f, 55.0f,  45.0f, -1.0f,  0.0f,  0.0f },
        { "Demon Voice",                    0.0f,  0.0f, 100.0f,-5.0f, -7.0f, 20.0f, 30.0f, 10.0f, 30.0f, 2, 30.0f, 75.0f, 100.0f,  0.0f,  0.0f,  0.0f },
        { "Whisper / Breathy",             50.0f, 40.0f, 100.0f, 0.0f,  0.0f, 10.0f,  0.0f, 10.0f, 30.0f, 3, 30.0f, 60.0f, 100.0f,  0.0f, 40.0f, 90.0f },
    };

    constexpr int kNumPresets = (int) (sizeof (kPresets) / sizeof (kPresets[0]));
}

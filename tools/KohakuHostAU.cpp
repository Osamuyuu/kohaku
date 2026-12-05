// KohakuHost, macOS only: "--reset" for a hosted Audio Unit. JUCE's Audio Unit hosting has no reset() of its own
// (the hosted instance keeps AudioProcessor::reset(), which does nothing), so KohakuHost calls AudioUnitReset on the
// Audio Unit itself; JUCE's Audio Unit wrapper hands that to the plug-in's reset().
// Kept apart from KohakuHost.cpp so that the Audio Toolbox headers do not meet JUCE's names there.
#include <AudioToolbox/AudioToolbox.h>

int kohakuHostResetAudioUnit (void* audioUnit)
{
    return (int) AudioUnitReset (static_cast<AudioUnit> (audioUnit), kAudioUnitScope_Global, 0);
}

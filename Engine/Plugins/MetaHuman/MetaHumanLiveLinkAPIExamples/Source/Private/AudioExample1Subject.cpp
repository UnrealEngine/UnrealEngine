// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioExample1Subject.h"



FAudioExample1Subject::FAudioExample1Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanAudioBaseLiveLinkSubjectSettings* InSettings) : FMetaHumanAudioBaseLiveLinkSubject(InLiveLinkClient, InSourceGuid, InSubjectName, InSettings)
{
	// This is running in the game thread - create any needed UObjects here
}

void FAudioExample1Subject::MediaSamplerMain()
{
	// The MediaSamplerMain function is called to supply the realtime animation processing with media (audio) samples.

	// This is running in its own thread

	int32 Frame = 0;
	const double Start = FPlatformTime::Seconds();

	while (IsRunning()) // IsRunning will be false when the Live Link Subject is deleted. Exit function.
	{
		while (FPlatformTime::Seconds() - Start < Frame / 25.0) // Loop iterates at 25 fps
		{
			FPlatformProcess::Sleep(0.001);
		}

		// Create an audio sample for the realtime animation to process. Just a continuous 2kHz tone in this
		// trivial example so no real processing will actually occur.
		FAudioSample AudioSample;

		AudioSample.NumChannels = 2;    // Stereo
		AudioSample.SampleRate = 20000; // 20k sample rate
		AudioSample.NumSamples = 800;   // There will be 20000/25 = 800 samples per loop interation. SampleRate / FrameRate

		AudioSample.Data.Reserve(AudioSample.NumSamples * AudioSample.NumChannels);

		for (int32 Sample = 0; Sample < AudioSample.NumSamples; ++Sample) // Fill in PCM data
		{
			float Value = sin(((Sample % 10) / 10.0) * TWO_PI); // 10 = 20000 sample rate / 2000 Hz tone
			Value *= 0.5; // Not full volume!

			AudioSample.Data.Add(Value); // Channel 1
			AudioSample.Data.Add(Value); // Channel 2
		}

		// A timestamp for the audio sample. Use a timecode starting at 01:00:00:00
		// and increments every frame. (A seconds field > 60 will correctly be converted
		// into minutes). Its a non-drop frame timecode at 25 fps.
		FTimecode Timecode(1, 0, Frame / 25, Frame % 25, false);
		AudioSample.Time = FQualifiedFrameTime(Timecode, FFrameRate(25, 1));

		// Also provide a hint as to the source of this timestamp. Maybe its unset, obtained
		// from the system clock, or like here, specified by the media itself.
		AudioSample.TimeSource = ETimeSource::Media;

		// Pass audio sample to realtime animation - this requires
		// a move operation to avoid an expensive copy of the PCM data.
		AddAudioSample(MoveTemp(AudioSample));

		Frame++;
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample1Subject.h"



FVideoExample1Subject::FVideoExample1Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanVideoBaseLiveLinkSubjectSettings* InSettings) : FMetaHumanVideoBaseLiveLinkSubject(InLiveLinkClient, InSourceGuid, InSubjectName, InSettings)
{
	// This is running in the game thread - create any needed UObjects here
}

void FVideoExample1Subject::MediaSamplerMain()
{
	// The MediaSamplerMain function is called to supply the realtime animation processing with media (video) samples.

	// This is running in its own thread

	int32 Frame = 0;
	const double Start = FPlatformTime::Seconds();

	while (IsRunning()) // IsRunning will be false when the Live Link Subject is deleted. Exit function.
	{
		while (FPlatformTime::Seconds() - Start < Frame / 60.0) // Loop iterates at 60 fps
		{
			FPlatformProcess::Sleep(0.001);
		}

		// Create a video sample for the realtime animation to process. Just a solid image in this
		// trivial example so no real processing will actually occur.
		FVideoSample VideoSample;

		VideoSample.Width = 1920;
		VideoSample.Height = 1080;
		VideoSample.Data.SetNumUninitialized(VideoSample.Width * VideoSample.Height * 4);

		uint8* Buffer = VideoSample.Data.GetData();
		const FColor Colour(Frame % 256, 0, 0); // Ramping red

		for (int32 Index = 0; Index < VideoSample.Width * VideoSample.Height; ++Index, Buffer += 4)
		{
			Buffer[0] = Colour.B; // Note BGRA order
			Buffer[1] = Colour.G;
			Buffer[2] = Colour.R;
			Buffer[3] = 255;	  // Alpha = 255 for fully opaque. The alpha value is not relevant for processing.
		}

		// A timestamp for the video sample. Use a timecode starting at 01:00:00:00
		// and increments every frame. (A seconds field > 60 will correctly be converted
		// into minutes). Its a non-drop frame timecode at 60 fps.
		FTimecode Timecode(1, 0, Frame / 60, Frame % 60, false);
		VideoSample.Time = FQualifiedFrameTime(Timecode, FFrameRate(60, 1));

		// Also provide a hint as to the source of this timestamp. Maybe its unset, obtained
		// from the system clock, or like here, specified by the media itself.
		VideoSample.TimeSource = ETimeSource::Media;

		// Pass video sample to realtime animation - this requires
		// a move operation to avoid an expensive copy of the pixel data.
		AddVideoSample(MoveTemp(VideoSample));

		Frame++;
	}
}

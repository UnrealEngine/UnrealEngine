// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample4Subject.h"



FVideoExample4Subject::FVideoExample4Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UVideoExample4SubjectSettings* InSettings) : FMetaHumanVideoBaseLiveLinkSubject(InLiveLinkClient, InSourceGuid, InSubjectName, InSettings)
{
	Colour = InSettings->Colour;
}

void FVideoExample4Subject::MediaSamplerMain()
{
	int32 Frame = 0;
	const double Start = FPlatformTime::Seconds();

	while (IsRunning())
	{
		while (FPlatformTime::Seconds() - Start < Frame / 60.0) 
		{
			FPlatformProcess::Sleep(0.001);
		}

		FVideoSample VideoSample;

		VideoSample.Width = 1920;
		VideoSample.Height = 1080;
		VideoSample.Data.SetNumUninitialized(VideoSample.Width * VideoSample.Height * 4);

		FTimecode Timecode(1, 0, Frame / 60, Frame % 60, false);
		VideoSample.Time = FQualifiedFrameTime(Timecode, FFrameRate(60, 1));
		VideoSample.TimeSource = ETimeSource::Media;

		uint8* Buffer = VideoSample.Data.GetData();

		// The Colour parameter can be modified by another thread, so lock access
		FColor ColourCopy;
		{
			FScopeLock Lock(&Mutex);

			ColourCopy = Colour;
		}

		for (int32 Index = 0; Index < VideoSample.Width * VideoSample.Height; ++Index, Buffer += 4)
		{
			// Fill image with a colour that alternates between ColourCopy and black
			// every 480 horizontal pixels (1/4 image width) and also every 60 frames. 
			bool bAlternate = ((Index / 480) % 2) == 0;
			if ((Frame / 60) % 2 == 0)
			{
				bAlternate = !bAlternate;
			}

			if (bAlternate)
			{
				Buffer[0] = ColourCopy.B;
				Buffer[1] = ColourCopy.G;
				Buffer[2] = ColourCopy.R;
			}
			else
			{
				Buffer[0] = 0;
				Buffer[1] = 0;
				Buffer[2] = 0;
			}

			Buffer[3] = 255;
		}
		
		AddVideoSample(MoveTemp(VideoSample));

		Frame++;
	}
}

void FVideoExample4Subject::SetColour(const FColor& InColour)
{
	// The Colour parameter can be modified by another thread, so lock access

	FScopeLock Lock(&Mutex);

	Colour = InColour;
}

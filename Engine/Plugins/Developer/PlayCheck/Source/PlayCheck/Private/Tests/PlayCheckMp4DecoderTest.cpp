// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Tasks/Task.h"
#include "PlayCheckMp4Decoder.h"
#include "PlayCheckMp4Encoder.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace PlayCheckMp4DecoderTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
	constexpr int32 Width = 320;
	constexpr int32 Height = 180;
	constexpr int32 FrameCount = 20;
	constexpr int32 Fps = 30;
	constexpr int32 KeyframeInterval = 10;
	// H.264 4:2:0 with a limited-range round trip moves a flat colour by a few code values per channel.
	constexpr int32 ColourTolerance = 12;

	// Each frame is two solid greys, a light top half over a dark bottom half. No two frames share the pair, and the greys
	// step by more than twice ColourTolerance, so a decoder handing back any other frame fails. Grey carries no chroma, so
	// the check measures the decoder -- size, orientation, range -- and not the encoder's RGB to YUV matrix.
	constexpr int32 GreyStep = 25;
	constexpr int32 TopGreyLevels = 5;
	static_assert(GreyStep > 2 * ColourTolerance, "neighbouring greys must be told apart");
	static_assert(20 + (FrameCount - 1) / TopGreyLevels * GreyStep < 235 - (TopGreyLevels - 1) * GreyStep, "the top half must stay lighter");

	FColor TopColour(const int32 FrameIndex)
	{
		const uint8 Grey = static_cast<uint8>(235 - (FrameIndex % TopGreyLevels) * GreyStep);
		return FColor(Grey, Grey, Grey, 255);
	}

	FColor BottomColour(const int32 FrameIndex)
	{
		const uint8 Grey = static_cast<uint8>(20 + (FrameIndex / TopGreyLevels) * GreyStep);
		return FColor(Grey, Grey, Grey, 255);
	}

	bool ProduceSolidFrame(const int32 FrameIndex, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError)
	{
		OutWidth = Width;
		OutHeight = Height;
		OutPixels.SetNumUninitialized(Width * Height);
		for (int32 Row = 0; Row < Height; ++Row)
		{
			const FColor RowColour = Row < Height / 2 ? TopColour(FrameIndex) : BottomColour(FrameIndex);
			for (int32 Column = 0; Column < Width; ++Column)
			{
				OutPixels[Row * Width + Column] = RowColour;
			}
		}
		return true;
	}

	bool IsWithinTolerance(const FColor& Decoded, const FColor& Encoded)
	{
		return FMath::Abs(Decoded.R - Encoded.R) <= ColourTolerance
			&& FMath::Abs(Decoded.G - Encoded.G) <= ColourTolerance
			&& FMath::Abs(Decoded.B - Encoded.B) <= ColourTolerance;
	}

	struct FDecodedClip
	{
		bool bOpened = false;
		FString Error;
		int32 Width = 0;
		int32 Height = 0;
		TArray<double> PresentationSeconds;
		TArray<FColor> FrameTops;
		TArray<FColor> FrameBottoms;
	};

	// Decodes the whole clip on a worker, where COM is the multithreaded apartment the encode used, and waits for it
	// through an event so TTask::Wait cannot run it inline here; inline when there are no worker threads.
	FDecodedClip DecodeOnWorker(const FString& Mp4Path)
	{
		const auto Decode = [Mp4Path]()
		{
			FDecodedClip Clip;
			FPlayCheckMp4Decoder Decoder;
			Clip.bOpened = Decoder.Open(Mp4Path, Clip.Error);
			if (!Clip.bOpened)
			{
				return Clip;
			}
			Clip.Width = Decoder.GetWidth();
			Clip.Height = Decoder.GetHeight();
			TArray<FColor> Pixels;
			for (;;)
			{
				double PresentationSeconds = 0.0;
				bool bEndOfStream = false;
				if (!Decoder.ReadNextFrame(Pixels, PresentationSeconds, bEndOfStream, Clip.Error) || bEndOfStream)
				{
					break;
				}
				Clip.FrameTops.Add(Pixels[(Clip.Height / 4) * Clip.Width + Clip.Width / 2]);
				Clip.FrameBottoms.Add(Pixels[(Clip.Height * 3 / 4) * Clip.Width + Clip.Width / 2]);
				Clip.PresentationSeconds.Add(PresentationSeconds);
			}
			Decoder.Close();
			return Clip;
		};
		if (!FPlatformProcess::SupportsMultithreading())
		{
			return Decode();
		}
		const FSharedEventRef DecodeFinished;
		UE::Tasks::TTask<FDecodedClip> Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[Decode, DecodeFinished]()
			{
				FDecodedClip Clip = Decode();
				DecodeFinished->Trigger();
				return Clip;
			},
			UE::Tasks::ETaskPriority::BackgroundNormal);
		DecodeFinished->Wait();
		return Task.GetResult();
	}
}

// A clip FPlayCheckMp4Encoder wrote decodes back frame for frame: the encoded size (not the decoder's macroblock
// padding), every frame, presentation times one frame apart, and each frame's own colours as they were encoded.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4DecoderDecodesEncodedClipTest,
	"PlayCheck.Mp4Decoder.DecodesEncodedClip", PlayCheckMp4DecoderTest::Flags)

bool FPlayCheckMp4DecoderDecodesEncodedClipTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4DecoderTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(TEXT("skipped: Media Foundation is not installed on this machine"));
		return true;
	}
	const FString Mp4Path = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("PlayCheckMp4Decoder") / TEXT("solid.mp4"));
	IFileManager::Get().Delete(*Mp4Path, false, true, true);
	const FPlayCheckMp4EncodeOutcome Outcome = UE::PlayCheck::EncodeFrameSequenceOnWorker(Mp4Path, FrameCount, Fps, KeyframeInterval, ProduceSolidFrame);
	if (!TestTrue(FString::Printf(TEXT("the clip encoded (%s)"), *Outcome.Error), Outcome.bSuccess))
	{
		return false;
	}

	const FDecodedClip Clip = DecodeOnWorker(Mp4Path);
	IFileManager::Get().Delete(*Mp4Path, false, true, true);
	if (!TestTrue(FString::Printf(TEXT("the decoder opened the clip (%s)"), *Clip.Error), Clip.bOpened))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("no read error (%s)"), *Clip.Error), Clip.Error.IsEmpty());
	TestEqual(TEXT("frames decoded"), Clip.PresentationSeconds.Num(), FrameCount);
	TestEqual(TEXT("width"), Clip.Width, Width);
	TestEqual(TEXT("height"), Clip.Height, Height);
	for (int32 FrameIndex = 1; FrameIndex < Clip.PresentationSeconds.Num(); ++FrameIndex)
	{
		const double Step = Clip.PresentationSeconds[FrameIndex] - Clip.PresentationSeconds[FrameIndex - 1];
		TestTrue(FString::Printf(TEXT("frame %d is presented one frame after frame %d (%.5f s)"), FrameIndex, FrameIndex - 1, Step),
			Step > 0.0 && FMath::Abs(Step - 1.0 / Fps) < 0.005);
	}
	for (int32 FrameIndex = 0; FrameIndex < Clip.FrameTops.Num(); ++FrameIndex)
	{
		TestTrue(FString::Printf(TEXT("frame %d's top %s is within %d of the encoded %s per channel"), FrameIndex, *Clip.FrameTops[FrameIndex].ToString(),
				ColourTolerance, *TopColour(FrameIndex).ToString()), IsWithinTolerance(Clip.FrameTops[FrameIndex], TopColour(FrameIndex)));
		TestTrue(FString::Printf(TEXT("frame %d's bottom %s is within %d of the encoded %s per channel"), FrameIndex, *Clip.FrameBottoms[FrameIndex].ToString(),
				ColourTolerance, *BottomColour(FrameIndex).ToString()), IsWithinTolerance(Clip.FrameBottoms[FrameIndex], BottomColour(FrameIndex)));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

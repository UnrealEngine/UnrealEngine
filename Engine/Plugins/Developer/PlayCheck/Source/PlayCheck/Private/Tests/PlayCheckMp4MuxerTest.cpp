// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/Archive.h"
#include "Tasks/Task.h"
#include "PlayCheckMp4Decoder.h"
#include "PlayCheckMp4Encoder.h"
#include "PlayCheckMp4Muxer.h"
#include "PlayCheckRealtimeRecorder.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "Windows/WindowsHWrapper.h"

namespace PlayCheckMp4MuxerTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
	constexpr int32 Width = 128;
	constexpr int32 Height = 96;
	constexpr int32 Fps = 30;
	constexpr int32 FrameCount = 45;
	constexpr int32 KeyframeInterval = 10;
	constexpr int32 BitrateBitsPerSecond = 200000;
	constexpr int64 HundredNanosecondsPerSecond = 10000000;

	// 1.5 s of 128x96 Annex-B H.264, an IDR with SPS and PPS every 10 frames, so no hardware encoder is needed. Made with
	// ffmpeg's libx264 -profile:v baseline -bf 0 -g 10 -crf 35 -x264-params repeat-headers=1, SEI removed.
	const uint8 Stream[] =
	{
		0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xC0, 0x0B, 0xA6, 0x11, 0x08, 0x36, 0xC0, 0x44, 0x00, 0x00, 0x03, 0x00, 0x04, 0x00,
		0x00, 0x03, 0x00, 0xF0, 0x3C, 0x50, 0xA8, 0x46, 0x00, 0x00, 0x00, 0x01, 0x68, 0xC8, 0x42, 0x02, 0x52, 0xC8, 0x00, 0x00,
		0x01, 0x65, 0x88, 0x82, 0x05, 0xF8, 0x89, 0x05, 0x00, 0x01, 0x03, 0x58, 0xE0, 0x00, 0x72, 0x38, 0x00, 0x19, 0xB9, 0x6F,
		0xBE, 0xFB, 0xEF, 0xBE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA,
		0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAF, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A,
		0x1C, 0x0B, 0xF0, 0x63, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x2A, 0x02, 0xFC, 0x18, 0xC0, 0x00, 0x00, 0x00, 0x01, 0x41,
		0x9A, 0x3B, 0x02, 0xFC, 0x18, 0xC0, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x49, 0x00, 0xBF, 0x06, 0x30, 0x00, 0x00, 0x00,
		0x01, 0x41, 0x9A, 0x59, 0x40, 0xBF, 0x06, 0x30, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x69, 0x80, 0xBF, 0x06, 0x30, 0x00,
		0x00, 0x00, 0x01, 0x41, 0x9A, 0x79, 0xC0, 0xBF, 0x06, 0x30, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x88, 0x80, 0x2F, 0xC1,
		0x8C, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x98, 0x90, 0x2F, 0xC1, 0x8C, 0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xC0, 0x0B,
		0xA6, 0x11, 0x08, 0x36, 0xC0, 0x44, 0x00, 0x00, 0x03, 0x00, 0x04, 0x00, 0x00, 0x03, 0x00, 0xF0, 0x3C, 0x50, 0xA8, 0x46,
		0x00, 0x00, 0x00, 0x01, 0x68, 0xC8, 0x42, 0x02, 0x52, 0xC8, 0x00, 0x00, 0x01, 0x65, 0x88, 0x81, 0x01, 0xDE, 0x23, 0x14,
		0x00, 0x04, 0x1F, 0xE3, 0x80, 0x00, 0x80, 0xA4, 0x70, 0x00, 0x10, 0x0D, 0xBE, 0xFB, 0xEF, 0xBE, 0xFB, 0xEB, 0xAE, 0xBA,
		0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE,
		0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xF0, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x1C, 0x0B, 0xF0, 0x63, 0x00, 0x00,
		0x00, 0x01, 0x41, 0x9A, 0x2A, 0x02, 0xFC, 0x18, 0xC0, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x3B, 0x02, 0xFC, 0x18, 0xC0,
		0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x49, 0x00, 0xBF, 0x06, 0x30, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x59, 0x40, 0xBF,
		0x06, 0x30, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x69, 0x80, 0xBF, 0x06, 0x30, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x79,
		0xC0, 0xBF, 0x06, 0x30, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x88, 0x80, 0x2F, 0xC1, 0x8C, 0x00, 0x00, 0x00, 0x01, 0x41,
		0x9A, 0x98, 0x90, 0x2F, 0xC1, 0x8C, 0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xC0, 0x0B, 0xA6, 0x11, 0x08, 0x36, 0xC0, 0x44,
		0x00, 0x00, 0x03, 0x00, 0x04, 0x00, 0x00, 0x03, 0x00, 0xF0, 0x3C, 0x50, 0xA8, 0x46, 0x00, 0x00, 0x00, 0x01, 0x68, 0xC8,
		0x42, 0x02, 0x52, 0xC8, 0x00, 0x00, 0x01, 0x65, 0x88, 0x82, 0x07, 0x78, 0x8C, 0x50, 0x00, 0x10, 0x7F, 0x8E, 0x00, 0x02,
		0x02, 0x91, 0xC0, 0x00, 0x40, 0x36, 0xFB, 0xEF, 0xBE, 0xFB, 0xEF, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB,
		0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA,
		0xEB, 0xC0, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x1C, 0x0B, 0xF0, 0x63, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x2A, 0x02,
		0xFC, 0x18, 0xC0, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x3B, 0x02, 0xFC, 0x18, 0xC0, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A,
		0x49, 0x00, 0xBF, 0x06, 0x30, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x59, 0x40, 0xBF, 0x06, 0x30, 0x00, 0x00, 0x00, 0x01,
		0x41, 0x9A, 0x69, 0x80, 0xBF, 0x06, 0x30, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x79, 0xC0, 0xBF, 0x06, 0x30, 0x00, 0x00,
		0x00, 0x01, 0x41, 0x9A, 0x88, 0x80, 0x2F, 0xC1, 0x8C, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x98, 0x90, 0x2F, 0xC1, 0x8C,
		0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xC0, 0x0B, 0xA6, 0x11, 0x08, 0x36, 0xC0, 0x44, 0x00, 0x00, 0x03, 0x00, 0x04, 0x00,
		0x00, 0x03, 0x00, 0xF0, 0x3C, 0x50, 0xA8, 0x46, 0x00, 0x00, 0x00, 0x01, 0x68, 0xC8, 0x42, 0x02, 0x52, 0xC8, 0x00, 0x00,
		0x01, 0x65, 0x88, 0x81, 0x01, 0xDE, 0x23, 0x14, 0x00, 0x04, 0x1F, 0xE3, 0x80, 0x00, 0x80, 0xA4, 0x70, 0x00, 0x10, 0x0D,
		0xBE, 0xFB, 0xEF, 0xBE, 0xFB, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA,
		0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xF0, 0x00, 0x00, 0x00, 0x01,
		0x41, 0x9A, 0x1C, 0x0B, 0xF0, 0x63, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x2A, 0x02, 0xFC, 0x18, 0xC0, 0x00, 0x00, 0x00,
		0x01, 0x41, 0x9A, 0x3B, 0x02, 0xFC, 0x18, 0xC0, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x49, 0x00, 0xBF, 0x06, 0x30, 0x00,
		0x00, 0x00, 0x01, 0x41, 0x9A, 0x59, 0x40, 0xBF, 0x06, 0x30, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x69, 0x80, 0xBF, 0x06,
		0x30, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x79, 0xC0, 0xBF, 0x06, 0x30, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x88, 0x80,
		0x2F, 0xC1, 0x8C, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x98, 0x90, 0x2F, 0xC1, 0x8C, 0x00, 0x00, 0x00, 0x01, 0x67, 0x42,
		0xC0, 0x0B, 0xA6, 0x11, 0x08, 0x36, 0xC0, 0x44, 0x00, 0x00, 0x03, 0x00, 0x04, 0x00, 0x00, 0x03, 0x00, 0xF0, 0x3C, 0x50,
		0xA8, 0x46, 0x00, 0x00, 0x00, 0x01, 0x68, 0xC8, 0x42, 0x02, 0x52, 0xC8, 0x00, 0x00, 0x01, 0x65, 0x88, 0x82, 0x07, 0x78,
		0x8C, 0x50, 0x00, 0x10, 0x7F, 0x8E, 0x00, 0x02, 0x02, 0x91, 0xC0, 0x00, 0x40, 0x36, 0xFB, 0xEF, 0xBE, 0xFB, 0xEF, 0xAE,
		0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB,
		0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xAE, 0xBA, 0xEB, 0xC0, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x1C, 0x0B, 0xF0, 0x63,
		0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x2A, 0x02, 0xFC, 0x18, 0xC0, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x3B, 0x02, 0xBC,
		0x18, 0xC0, 0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x49, 0x00, 0x9F, 0x06, 0x30,
	};
	// Where each frame's access unit starts in Stream, and where the last one ends.
	const int32 FrameOffsets[FrameCount + 1] =
	{
		0, 94, 104, 115, 126, 137, 148, 159, 170, 181, 192, 288, 298, 309, 320, 331, 342, 353, 364, 375, 386, 482, 492, 503, 514, 525, 536, 547, 558, 569, 580, 676, 686, 697, 708, 719, 730, 741, 752, 763, 774, 870, 880, 891, 902, 913
	};
	static_assert(UE_ARRAY_COUNT(FrameOffsets) == FrameCount + 1, "one offset per frame, and the end");

	FString TransientPath(const TCHAR* const Filename)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("PlayCheckMp4Muxer") / Filename);
	}

	// Deleted on entry and exit, so a failed run leaves nothing for the next.
	struct FScopedFiles
	{
		explicit FScopedFiles(TArray<FString> InPaths)
			: Paths(MoveTemp(InPaths))
		{
			DeleteAll();
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Paths[0]), true);
		}
		~FScopedFiles() { DeleteAll(); }
		void DeleteAll() const
		{
			for (const FString& Path : Paths)
			{
				IFileManager::Get().Delete(*Path, false, true, true);
			}
		}
		TArray<FString> Paths;
	};

	int64 FrameTimeHns(const int32 FrameIndex)
	{
		return static_cast<int64>(FrameIndex) * HundredNanosecondsPerSecond / Fps;
	}

	bool WriteFrames(FPlayCheckMp4Muxer& Muxer, const int32 Count)
	{
		for (int32 FrameIndex = 0; FrameIndex < Count; ++FrameIndex)
		{
			const int32 Offset = FrameOffsets[FrameIndex];
			if (Muxer.WriteFrame(Stream + Offset, FrameOffsets[FrameIndex + 1] - Offset, FrameTimeHns(FrameIndex),
					FrameTimeHns(FrameIndex + 1) - FrameTimeHns(FrameIndex), FrameIndex % KeyframeInterval == 0) != EPlayCheckMp4MuxWrite::Written)
			{
				return false;
			}
		}
		return true;
	}

	// Reads a file the sink writer still holds open, which IFileManager::Copy and LoadFileToArray refuse.
	bool ReadSharedFile(const FString& Path, TArray<uint8>& OutBytes)
	{
		const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_AllowWrite));
		if (!Reader.IsValid())
		{
			return false;
		}
		OutBytes.SetNumUninitialized(Reader->TotalSize());
		Reader->Serialize(OutBytes.GetData(), OutBytes.Num());
		return Reader->Close();
	}

	// Up to the first box cut short.
	TArray<FString> TopLevelBoxes(const TArray<uint8>& Bytes)
	{
		TArray<FString> Boxes;
		int64 Offset = 0;
		while (Offset + 8 <= Bytes.Num())
		{
			const uint8* const Box = Bytes.GetData() + Offset;
			const int64 Size = (static_cast<int64>(Box[0]) << 24) | (static_cast<int64>(Box[1]) << 16) | (static_cast<int64>(Box[2]) << 8) | Box[3];
			if (Size < 8 || Offset + Size > Bytes.Num())
			{
				break;
			}
			Boxes.Add(FString::ConstructFromPtrSize(reinterpret_cast<const ANSICHAR*>(Box + 4), 4));
			Offset += Size;
		}
		return Boxes;
	}

	int32 CompleteFragments(const TArray<FString>& Boxes)
	{
		int32 Count = 0;
		for (int32 Index = 0; Index + 1 < Boxes.Num(); ++Index)
		{
			Count += Boxes[Index] == TEXT("moof") && Boxes[Index + 1] == TEXT("mdat");
		}
		return Count;
	}

	struct FDecodedClip
	{
		bool bOpened = false;
		FString Error;
		int32 Width = 0;
		int32 Height = 0;
		double DurationSeconds = 0.0;
		TArray<double> PresentationSeconds;
	};

	// Decodes on a worker (multithreaded COM apartment), waiting on an event so the task cannot run inline.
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
			Clip.DurationSeconds = Decoder.GetDurationSeconds();
			TArray<FColor> Pixels;
			for (;;)
			{
				double PresentationSeconds = 0.0;
				bool bEndOfStream = false;
				if (!Decoder.ReadNextFrame(Pixels, PresentationSeconds, bEndOfStream, Clip.Error) || bEndOfStream)
				{
					break;
				}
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

	EPlayCheckMp4MuxWrite WriteStreamFrame(FPlayCheckMp4Muxer& Muxer, const int32 FrameIndex, const int64 TimestampHns, const int64 DurationHns)
	{
		const int32 Offset = FrameOffsets[FrameIndex];
		return Muxer.WriteFrame(Stream + Offset, FrameOffsets[FrameIndex + 1] - Offset, TimestampHns, DurationHns, FrameIndex % KeyframeInterval == 0);
	}

	// Each frame one frame after the last, from 0.
	bool HasFrameTimes(FAutomationTestBase& Test, const FDecodedClip& Clip)
	{
		for (int32 FrameIndex = 0; FrameIndex < Clip.PresentationSeconds.Num(); ++FrameIndex)
		{
			if (!Test.TestEqual(FString::Printf(TEXT("frame %d's presentation time"), FrameIndex),
					Clip.PresentationSeconds[FrameIndex], static_cast<double>(FrameIndex) / Fps, 0.002))
			{
				return false;
			}
		}
		return true;
	}
}

// A finalized muxer publishes a fragmented mp4, header first, and every frame decodes at its time.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4MuxerFinalizedFileDecodesTest,
	"PlayCheck.Mp4Muxer.FinalizedFragmentedFileDecodes", PlayCheckMp4MuxerTest::Flags)
bool FPlayCheckMp4MuxerFinalizedFileDecodesTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4MuxerTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddInfo(TEXT("Media Foundation is not installed here; the muxer test is skipped"));
		return true;
	}
	const FString Mp4Path = TransientPath(TEXT("finalized.mp4"));
	const FString PartialPath = TransientPath(TEXT("finalized.partial.mp4"));
	const FScopedFiles Files({ Mp4Path, PartialPath });

	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("the muxer initializes", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		UTEST_TRUE("every frame is written", WriteFrames(Muxer, FrameCount));
		UTEST_TRUE("the muxer finalizes", Muxer.Finalize());
	}
	UTEST_TRUE("the mp4 is at its final path", IFileManager::Get().FileExists(*Mp4Path));
	UTEST_FALSE("the partial file is gone", IFileManager::Get().FileExists(*PartialPath));

	TArray<uint8> Bytes;
	UTEST_TRUE("the mp4 reads", FFileHelper::LoadFileToArray(Bytes, *Mp4Path));
	const TArray<FString> Boxes = TopLevelBoxes(Bytes);
	const int32 MoovIndex = Boxes.IndexOfByKey(TEXT("moov"));
	const int32 FirstMoofIndex = Boxes.IndexOfByKey(TEXT("moof"));
	UTEST_TRUE(*FString::Printf(TEXT("the header precedes the first fragment (boxes: %s)"), *FString::Join(Boxes, TEXT(" "))),
		MoovIndex != INDEX_NONE && FirstMoofIndex != INDEX_NONE && MoovIndex < FirstMoofIndex);
	const int32 FragmentCount = Boxes.FilterByPredicate([](const FString& Box) { return Box == TEXT("moof"); }).Num();
	UTEST_EQUAL("fragments", FragmentCount, FMath::DivideAndRoundUp(FrameCount, KeyframeInterval));

	const FDecodedClip Clip = DecodeOnWorker(Mp4Path);
	UTEST_TRUE(*FString::Printf(TEXT("the mp4 opens (%s)"), *Clip.Error), Clip.bOpened);
	UTEST_EQUAL("decoded width", Clip.Width, Width);
	UTEST_EQUAL("decoded height", Clip.Height, Height);
	UTEST_EQUAL("decoded frames", Clip.PresentationSeconds.Num(), FrameCount);
	UTEST_EQUAL_TOLERANCE("duration", Clip.DurationSeconds, static_cast<double>(FrameCount) / Fps, 0.01);
	UTEST_TRUE("frame times", HasFrameTimes(*this, Clip));
	return true;
}

// A copy taken mid-recording, as a crash leaves the file, decodes up to its last complete fragment.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4MuxerCrashCopyDecodesTest,
	"PlayCheck.Mp4Muxer.UnfinalizedFileDecodesToItsLastFragment", PlayCheckMp4MuxerTest::Flags)
bool FPlayCheckMp4MuxerCrashCopyDecodesTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4MuxerTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddInfo(TEXT("Media Foundation is not installed here; the muxer test is skipped"));
		return true;
	}
	const FString Mp4Path = TransientPath(TEXT("unfinalized.mp4"));
	const FString PartialPath = TransientPath(TEXT("unfinalized.partial.mp4"));
	const FString CrashCopyPath = TransientPath(TEXT("unfinalized.crashcopy.mp4"));
	const FScopedFiles Files({ Mp4Path, PartialPath, CrashCopyPath });

	// Every fragment but the last is closed by the next keyframe, so written before Finalize.
	const int32 ClosableFragments = (FrameCount - 1) / KeyframeInterval;
	TArray<uint8> CrashBytes;
	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("the muxer initializes", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		UTEST_TRUE("every frame is written", WriteFrames(Muxer, FrameCount));
		int32 FragmentCount = 0;
		for (const double GiveUpSeconds = FPlatformTime::Seconds() + 10.0; FPlatformTime::Seconds() < GiveUpSeconds; FPlatformProcess::Sleep(0.05f))
		{
			UTEST_TRUE("the partial file reads while it is being written", ReadSharedFile(PartialPath, CrashBytes));
			FragmentCount = CompleteFragments(TopLevelBoxes(CrashBytes));
			if (FragmentCount >= ClosableFragments)
			{
				break;
			}
		}
		UTEST_EQUAL("whole fragments the sink wrote before Finalize", FragmentCount, ClosableFragments);
		UTEST_TRUE("the crash copy is saved", FFileHelper::SaveArrayToFile(CrashBytes, *CrashCopyPath));
		UTEST_TRUE("the muxer finalizes", Muxer.Finalize());
	}

	const FDecodedClip CrashClip = DecodeOnWorker(CrashCopyPath);
	UTEST_TRUE(*FString::Printf(TEXT("the file as a crash leaves it opens (%s)"), *CrashClip.Error), CrashClip.bOpened);
	UTEST_EQUAL("its width", CrashClip.Width, Width);
	UTEST_EQUAL("its height", CrashClip.Height, Height);
	const int32 CompleteFrames = ClosableFragments * KeyframeInterval;
	UTEST_EQUAL("frames it decodes", CrashClip.PresentationSeconds.Num(), CompleteFrames);
	UTEST_TRUE("its frame times", HasFrameTimes(*this, CrashClip));
	UTEST_EQUAL_TOLERANCE("its duration", CrashClip.DurationSeconds, static_cast<double>(CompleteFrames) / Fps, 0.01);
	return true;
}

// A muxer destroyed without Finalize keeps every frame in its partial file and leaves the final path alone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4MuxerDestroyedKeepsEveryFrameTest,
	"PlayCheck.Mp4Muxer.DestroyedWithoutFinalizeKeepsEveryFrame", PlayCheckMp4MuxerTest::Flags)
bool FPlayCheckMp4MuxerDestroyedKeepsEveryFrameTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4MuxerTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddInfo(TEXT("Media Foundation is not installed here; the muxer test is skipped"));
		return true;
	}
	const FString Mp4Path = TransientPath(TEXT("destroyed.mp4"));
	const FString PartialPath = TransientPath(TEXT("destroyed.partial.mp4"));
	const FScopedFiles Files({ Mp4Path, PartialPath });
	const FString EarlierMp4 = TEXT("an earlier, finished recording");
	UTEST_TRUE("an earlier mp4 is at the final path", FFileHelper::SaveStringToFile(EarlierMp4, *Mp4Path));

	AddExpectedMessagePlain(TEXT("destroyed without Finalize"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("the muxer initializes", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		UTEST_TRUE("every frame is written", WriteFrames(Muxer, FrameCount));
	}

	FString FinalContents;
	UTEST_TRUE("the final path still reads", FFileHelper::LoadFileToString(FinalContents, *Mp4Path));
	UTEST_EQUAL("an unfinalized recording does not replace the finished mp4", FinalContents, EarlierMp4);
	UTEST_TRUE("the recording is kept at its partial path", IFileManager::Get().FileExists(*PartialPath));

	const FDecodedClip LeftClip = DecodeOnWorker(PartialPath);
	UTEST_TRUE(*FString::Printf(TEXT("the partial file a destroyed muxer leaves opens (%s)"), *LeftClip.Error), LeftClip.bOpened);
	UTEST_EQUAL("it decodes every frame", LeftClip.PresentationSeconds.Num(), FrameCount);
	UTEST_TRUE("its frame times", HasFrameTimes(*this, LeftClip));
	UTEST_EQUAL_TOLERANCE("its duration", LeftClip.DurationSeconds, static_cast<double>(FrameCount) / Fps, 0.01);
	return true;
}

// Unevenly paced frames from a non-zero start decode at their written times, less the first. The slower first
// fragment sets the declared frame rate, so frame rate conversion would drop frames.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4MuxerUnevenFrameTimesTest,
	"PlayCheck.Mp4Muxer.UnevenFrameTimesDecodeAsWritten", PlayCheckMp4MuxerTest::Flags)
bool FPlayCheckMp4MuxerUnevenFrameTimesTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4MuxerTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddInfo(TEXT("Media Foundation is not installed here; the muxer test is skipped"));
		return true;
	}
	const FString Mp4Path = TransientPath(TEXT("uneven.mp4"));
	const FString PartialPath = TransientPath(TEXT("uneven.partial.mp4"));
	const FScopedFiles Files({ Mp4Path, PartialPath });

	constexpr int64 StartHns = 5 * HundredNanosecondsPerSecond;
	TArray<int64> TimesHns;
	for (int64 FrameIndex = 0, TimeHns = StartHns; FrameIndex < FrameCount; ++FrameIndex)
	{
		TimesHns.Add(TimeHns);
		TimeHns += FrameIndex < KeyframeInterval ? 500000 : (FrameIndex % 2 == 0 ? 250000 : 400000);
	}
	const int64 ClaimedDurationHns = HundredNanosecondsPerSecond / Fps;
	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("the muxer initializes", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		for (int32 FrameIndex = 0; FrameIndex < FrameCount; ++FrameIndex)
		{
			UTEST_TRUE(*FString::Printf(TEXT("frame %d is written"), FrameIndex),
				WriteStreamFrame(Muxer, FrameIndex, TimesHns[FrameIndex], ClaimedDurationHns) == EPlayCheckMp4MuxWrite::Written);
		}
		UTEST_TRUE("the muxer finalizes", Muxer.Finalize());
		UTEST_TRUE("its container is complete", Muxer.IsContainerComplete());
		UTEST_EQUAL("no frame was moved", Muxer.GetFramesRetimed(), 0);
	}

	const FDecodedClip Clip = DecodeOnWorker(Mp4Path);
	UTEST_TRUE(*FString::Printf(TEXT("the mp4 opens (%s)"), *Clip.Error), Clip.bOpened);
	UTEST_EQUAL("decoded frames", Clip.PresentationSeconds.Num(), FrameCount);
	for (int32 FrameIndex = 0; FrameIndex < Clip.PresentationSeconds.Num(); ++FrameIndex)
	{
		UTEST_EQUAL_TOLERANCE(*FString::Printf(TEXT("frame %d's presentation time"), FrameIndex),
			Clip.PresentationSeconds[FrameIndex], static_cast<double>(TimesHns[FrameIndex] - StartHns) / HundredNanosecondsPerSecond, 0.002);
	}
	UTEST_EQUAL_TOLERANCE("duration", Clip.DurationSeconds,
		static_cast<double>(TimesHns.Last() - StartHns + ClaimedDurationHns) / HundredNanosecondsPerSecond, 0.01);
	return true;
}

// A timestamp that does not rise is moved just after the previous frame, logged once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4MuxerNonIncreasingTimesTest,
	"PlayCheck.Mp4Muxer.NonIncreasingTimesAreMovedAfterTheFrameBefore", PlayCheckMp4MuxerTest::Flags)
bool FPlayCheckMp4MuxerNonIncreasingTimesTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4MuxerTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddInfo(TEXT("Media Foundation is not installed here; the muxer test is skipped"));
		return true;
	}
	const FString Mp4Path = TransientPath(TEXT("retimed.mp4"));
	const FString PartialPath = TransientPath(TEXT("retimed.partial.mp4"));
	const FScopedFiles Files({ Mp4Path, PartialPath });

	// Frame 13 repeats frame 12's time and frame 27 goes back before frame 26's; each lands 1 ms after the frame before.
	constexpr int32 RepeatedFrame = 13;
	constexpr int32 EarlierFrame = 27;
	constexpr int64 StepHns = 10000;
	TArray<int64> WrittenHns;
	TArray<int64> ExpectedHns;
	for (int32 FrameIndex = 0; FrameIndex < FrameCount; ++FrameIndex)
	{
		WrittenHns.Add(FrameIndex == RepeatedFrame ? FrameTimeHns(FrameIndex - 1)
			: FrameIndex == EarlierFrame ? FrameTimeHns(FrameIndex - 1) - 2 * StepHns : FrameTimeHns(FrameIndex));
		ExpectedHns.Add(FrameIndex == RepeatedFrame || FrameIndex == EarlierFrame ? FrameTimeHns(FrameIndex - 1) + StepHns : FrameTimeHns(FrameIndex));
	}
	AddExpectedMessagePlain(TEXT("does not come after"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("the muxer initializes", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		for (int32 FrameIndex = 0; FrameIndex < FrameCount; ++FrameIndex)
		{
			UTEST_TRUE(*FString::Printf(TEXT("frame %d is written"), FrameIndex),
				WriteStreamFrame(Muxer, FrameIndex, WrittenHns[FrameIndex], FrameTimeHns(1)) == EPlayCheckMp4MuxWrite::Written);
		}
		UTEST_TRUE("the muxer finalizes", Muxer.Finalize());
		UTEST_EQUAL("frames moved after the frame before them", Muxer.GetFramesRetimed(), 2);
	}

	const FDecodedClip Clip = DecodeOnWorker(Mp4Path);
	UTEST_TRUE(*FString::Printf(TEXT("the mp4 opens (%s)"), *Clip.Error), Clip.bOpened);
	UTEST_EQUAL("decoded frames", Clip.PresentationSeconds.Num(), FrameCount);
	for (int32 FrameIndex = 0; FrameIndex < Clip.PresentationSeconds.Num(); ++FrameIndex)
	{
		UTEST_EQUAL_TOLERANCE(*FString::Printf(TEXT("frame %d's presentation time"), FrameIndex),
			Clip.PresentationSeconds[FrameIndex], static_cast<double>(ExpectedHns[FrameIndex]) / HundredNanosecondsPerSecond, 0.0004);
	}
	return true;
}

// A muxer no frame reached leaves no file; frames before the first keyframe are skipped, not failed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4MuxerNoFrameLeavesNoFileTest,
	"PlayCheck.Mp4Muxer.NoFrameLeavesNoFile", PlayCheckMp4MuxerTest::Flags)
bool FPlayCheckMp4MuxerNoFrameLeavesNoFileTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4MuxerTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddInfo(TEXT("Media Foundation is not installed here; the muxer test is skipped"));
		return true;
	}
	const FString Mp4Path = TransientPath(TEXT("empty.mp4"));
	const FString PartialPath = TransientPath(TEXT("empty.partial.mp4"));
	const FScopedFiles Files({ Mp4Path, PartialPath });
	const FString EarlierMp4 = TEXT("an earlier, finished recording");
	UTEST_TRUE("an earlier mp4 is at the final path", FFileHelper::SaveStringToFile(EarlierMp4, *Mp4Path));

	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("the muxer initializes", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		UTEST_TRUE("Initialize creates the partial file", IFileManager::Get().FileExists(*PartialPath));
	}
	UTEST_FALSE("a muxer destroyed before any frame deletes its partial file", IFileManager::Get().FileExists(*PartialPath));

	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("the muxer initializes again", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		AddExpectedErrorPlain(TEXT("no frame was written"), EAutomationExpectedErrorFlags::Contains, 1);
		UTEST_TRUE("a frame before the first keyframe is left out",
			WriteStreamFrame(Muxer, 1, FrameTimeHns(1), FrameTimeHns(1)) == EPlayCheckMp4MuxWrite::SkippedBeforeKeyframe);
		UTEST_TRUE("and so is the next",
			WriteStreamFrame(Muxer, 2, FrameTimeHns(2), FrameTimeHns(1)) == EPlayCheckMp4MuxWrite::SkippedBeforeKeyframe);
		UTEST_EQUAL("both are counted", Muxer.GetFramesSkippedBeforeKeyframe(), 2);
		UTEST_FALSE("a muxer no frame reached does not finalize", Muxer.Finalize());
		UTEST_FALSE("nor is its container complete", Muxer.IsContainerComplete());
	}
	UTEST_FALSE("nor does it leave a partial file", IFileManager::Get().FileExists(*PartialPath));
	FString FinalContents;
	UTEST_TRUE("the final path still reads", FFileHelper::LoadFileToString(FinalContents, *Mp4Path));
	UTEST_EQUAL("the finished mp4 is untouched", FinalContents, EarlierMp4);

	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("the muxer initializes a third time", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		AddExpectedMessagePlain(TEXT("carries no SPS and PPS"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		UTEST_TRUE("a keyframe without SPS and PPS is left out, not failed",
			Muxer.WriteFrame(Stream + FrameOffsets[5], FrameOffsets[6] - FrameOffsets[5], FrameTimeHns(5), FrameTimeHns(1), true) == EPlayCheckMp4MuxWrite::SkippedBeforeKeyframe);
		UTEST_TRUE("a frame before the first keyframe is left out again",
			WriteStreamFrame(Muxer, 9, FrameTimeHns(9), FrameTimeHns(1)) == EPlayCheckMp4MuxWrite::SkippedBeforeKeyframe);
		for (int32 FrameIndex = KeyframeInterval; FrameIndex < FrameCount; ++FrameIndex)
		{
			UTEST_TRUE(*FString::Printf(TEXT("frame %d, from the first keyframe on, is written"), FrameIndex),
				WriteStreamFrame(Muxer, FrameIndex, FrameTimeHns(FrameIndex), FrameTimeHns(1)) == EPlayCheckMp4MuxWrite::Written);
		}
		UTEST_TRUE("the muxer finalizes", Muxer.Finalize());
		UTEST_EQUAL("both left-out frames are counted", Muxer.GetFramesSkippedBeforeKeyframe(), 2);
	}
	const FDecodedClip Clip = DecodeOnWorker(Mp4Path);
	UTEST_TRUE(*FString::Printf(TEXT("the mp4 opens (%s)"), *Clip.Error), Clip.bOpened);
	UTEST_EQUAL("it holds every frame from the first keyframe", Clip.PresentationSeconds.Num(), FrameCount - KeyframeInterval);
	return true;
}

// An earlier recording's partial file is moved aside if it holds footage, deleted if not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4MuxerStalePartialSetAsideTest,
	"PlayCheck.Mp4Muxer.StalePartialFileIsSetAside", PlayCheckMp4MuxerTest::Flags)
bool FPlayCheckMp4MuxerStalePartialSetAsideTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4MuxerTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddInfo(TEXT("Media Foundation is not installed here; the muxer test is skipped"));
		return true;
	}
	const FString Mp4Path = TransientPath(TEXT("stale.mp4"));
	const FString PartialPath = TransientPath(TEXT("stale.partial.mp4"));
	const FString AsideWildcard = TransientPath(TEXT("stale.partial.*.mp4"));
	const auto FindAside = [&AsideWildcard]()
	{
		TArray<FString> Found;
		IFileManager::Get().FindFiles(Found, *AsideWildcard, true, false);
		for (FString& Filename : Found)
		{
			Filename = FPaths::GetPath(AsideWildcard) / Filename;
		}
		return Found;
	};
	const FScopedFiles Files({ Mp4Path, PartialPath });
	for (const FString& Aside : FindAside())
	{
		IFileManager::Get().Delete(*Aside, false, true, true);
	}
	ON_SCOPE_EXIT
	{
		for (const FString& Aside : FindAside())
		{
			IFileManager::Get().Delete(*Aside, false, true, true);
		}
	};

	// A crash's partial file: the frames of a muxer destroyed without Finalize.
	AddExpectedMessagePlain(TEXT("destroyed without Finalize"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("the first muxer initializes", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		UTEST_TRUE("its frames are written", WriteFrames(Muxer, FrameCount));
	}
	TArray<uint8> StaleBytes;
	UTEST_TRUE("the stale partial reads", FFileHelper::LoadFileToArray(StaleBytes, *PartialPath));
	UTEST_TRUE("and holds footage", ReadPlayCheckMp4Contents(PartialPath) == EPlayCheckMp4Contents::Complete);

	AddExpectedMessagePlain(TEXT("moved aside to"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("the next muxer initializes", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		const TArray<FString> Aside = FindAside();
		UTEST_EQUAL("the stale partial was moved aside", Aside.Num(), 1);
		TArray<uint8> AsideBytes;
		UTEST_TRUE("the file set aside reads", FFileHelper::LoadFileToArray(AsideBytes, *Aside[0]));
		UTEST_TRUE("it is the stale partial, whole", AsideBytes == StaleBytes);
		UTEST_EQUAL("the new recording writes the usual partial file", Muxer.GetPartialPath(), PartialPath);
		UTEST_TRUE("a new partial file is open", IFileManager::Get().FileSize(*PartialPath) < StaleBytes.Num());
		UTEST_TRUE(*FString::Printf(TEXT("the note says where the stale partial went (%s)"), *Muxer.GetPartialNote()),
			Muxer.GetPartialNote().Contains(FPaths::GetCleanFilename(Aside[0])));
	}

	const TArray<uint8> HeaderOnlyBytes(StaleBytes.GetData(), 64);
	UTEST_TRUE("a header-only partial is planted", FFileHelper::SaveArrayToFile(HeaderOnlyBytes, *PartialPath));
	UTEST_TRUE("which holds no footage", ReadPlayCheckMp4Contents(PartialPath) == EPlayCheckMp4Contents::NoFrame);
	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("a third muxer initializes", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		UTEST_EQUAL("the header-only partial was deleted, not set aside", FindAside().Num(), 1);
		UTEST_TRUE("which leaves no note", Muxer.GetPartialNote().IsEmpty());
	}
	UTEST_FALSE("and the third muxer, which no frame reached, leaves none", IFileManager::Get().FileExists(*PartialPath));
	return true;
}

namespace PlayCheckMp4MuxerTest
{
	TArray<FString> FindMatching(const FString& Wildcard)
	{
		TArray<FString> Found;
		IFileManager::Get().FindFiles(Found, *Wildcard, true, false);
		for (FString& Filename : Found)
		{
			Filename = FPaths::GetPath(Wildcard) / Filename;
		}
		return Found;
	}

	void DeleteMatching(const FString& Wildcard)
	{
		for (const FString& Path : FindMatching(Wildcard))
		{
			IFileManager::Get().Delete(*Path, false, true, true);
		}
	}

	// A Win32 handle held until destroyed, as another process's player or writer holds the file.
	class FScopedFileHandle
	{
	public:
		FScopedFileHandle(const FString& Path, const DWORD Access, const DWORD ShareMode)
			: Handle(::CreateFileW(*Path, Access, ShareMode, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr))
		{
		}
		~FScopedFileHandle()
		{
			if (IsOpen())
			{
				::CloseHandle(Handle);
			}
		}
		FScopedFileHandle(const FScopedFileHandle&) = delete;
		FScopedFileHandle& operator=(const FScopedFileHandle&) = delete;
		bool IsOpen() const { return Handle != INVALID_HANDLE_VALUE; }

	private:
		HANDLE Handle;
	};

	struct FBoxExtent
	{
		FString Type;
		int64 Offset = 0;
		int64 Size = 0;
	};
	TArray<FBoxExtent> TopLevelBoxExtents(const TArray<uint8>& Bytes)
	{
		TArray<FBoxExtent> Boxes;
		int64 Offset = 0;
		while (Offset + 8 <= Bytes.Num())
		{
			const uint8* const Box = Bytes.GetData() + Offset;
			const int64 Size = (static_cast<int64>(Box[0]) << 24) | (static_cast<int64>(Box[1]) << 16) | (static_cast<int64>(Box[2]) << 8) | Box[3];
			if (Size < 8 || Offset + Size > Bytes.Num())
			{
				break;
			}
			Boxes.Add({ FString::ConstructFromPtrSize(reinterpret_cast<const ANSICHAR*>(Box + 4), 4), Offset, Size });
			Offset += Size;
		}
		return Boxes;
	}
}

// What a finished file, copies cut where a crash can leave it, and a file held open for writing read and decode as.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4ContentsOfCutFilesTest,
	"PlayCheck.Mp4Muxer.ContentsOfCutFiles", PlayCheckMp4MuxerTest::Flags)
bool FPlayCheckMp4ContentsOfCutFilesTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4MuxerTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddInfo(TEXT("Media Foundation is not installed here; the muxer test is skipped"));
		return true;
	}
	const FString Mp4Path = TransientPath(TEXT("cut.mp4"));
	const FString CutPath = TransientPath(TEXT("cut.copy.mp4"));
	const FScopedFiles Files({ Mp4Path, CutPath, TransientPath(TEXT("cut.partial.mp4")) });
	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("the muxer initializes", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		UTEST_TRUE("every frame is written", WriteFrames(Muxer, FrameCount));
		UTEST_TRUE("the muxer finalizes", Muxer.Finalize());
		UTEST_EQUAL("the sink took every frame", Muxer.GetFramesWritten(), FrameCount);
	}
	UTEST_TRUE("a missing file is unreadable", ReadPlayCheckMp4Contents(CutPath) == EPlayCheckMp4Contents::Unreadable);
	UTEST_TRUE("the finished file is complete", ReadPlayCheckMp4Contents(Mp4Path) == EPlayCheckMp4Contents::Complete);
	TArray<uint8> Bytes;
	UTEST_TRUE("the mp4 reads", FFileHelper::LoadFileToArray(Bytes, *Mp4Path));
	const TArray<FBoxExtent> Boxes = TopLevelBoxExtents(Bytes);
	TArray<int32> MoofIndices;
	for (int32 Index = 0; Index < Boxes.Num(); ++Index)
	{
		if (Boxes[Index].Type == TEXT("moof"))
		{
			MoofIndices.Add(Index);
		}
	}
	UTEST_EQUAL("fragments", MoofIndices.Num(), FMath::DivideAndRoundUp(FrameCount, KeyframeInterval));
	UTEST_TRUE("the last box is the index", Boxes.Last().Type == TEXT("mfra"));

	const auto CutAt = [&Bytes, &CutPath](const int64 NumBytes)
	{
		return FFileHelper::SaveArrayToFile(TArrayView<const uint8>(Bytes.GetData(), static_cast<int32>(NumBytes)), *CutPath);
	};

	const FBoxExtent& ThirdData = Boxes[MoofIndices[2] + 1];
	UTEST_TRUE("the third fragment's data follows its header", ThirdData.Type == TEXT("mdat"));
	UTEST_TRUE("cut mid-way through the third fragment's data", CutAt(ThirdData.Offset + ThirdData.Size / 2));
	UTEST_TRUE("holds fragments", ReadPlayCheckMp4Contents(CutPath) == EPlayCheckMp4Contents::Fragments);
	{
		const FDecodedClip Clip = DecodeOnWorker(CutPath);
		UTEST_TRUE(*FString::Printf(TEXT("the cut file opens (%s)"), *Clip.Error), Clip.bOpened);
		UTEST_TRUE(*FString::Printf(TEXT("it decodes the two whole fragments, and none past the cut one (%d frames)"), Clip.PresentationSeconds.Num()),
			Clip.PresentationSeconds.Num() >= 2 * KeyframeInterval && Clip.PresentationSeconds.Num() < 3 * KeyframeInterval);
		UTEST_TRUE("at their times", HasFrameTimes(*this, Clip));
		UTEST_EQUAL_TOLERANCE("and lasts as long as they do", Clip.DurationSeconds, 2.0 * KeyframeInterval / Fps, 0.01);
	}

	UTEST_TRUE("cut before the index", CutAt(Boxes.Last().Offset));
	UTEST_TRUE("holds fragments, unfinished", ReadPlayCheckMp4Contents(CutPath) == EPlayCheckMp4Contents::Fragments);
	{
		const FDecodedClip Clip = DecodeOnWorker(CutPath);
		UTEST_TRUE(*FString::Printf(TEXT("the file without its index opens (%s)"), *Clip.Error), Clip.bOpened);
		UTEST_EQUAL("it decodes every frame", Clip.PresentationSeconds.Num(), FrameCount);
		UTEST_EQUAL_TOLERANCE("and lasts the whole clip", Clip.DurationSeconds, static_cast<double>(FrameCount) / Fps, 0.01);
	}

	const FBoxExtent& FirstData = Boxes[MoofIndices[0] + 1];
	UTEST_TRUE("cut mid-way through the first fragment's data", CutAt(FirstData.Offset + FirstData.Size / 2));
	UTEST_TRUE("holds fragments, since the cut fragment's whole samples still decode", ReadPlayCheckMp4Contents(CutPath) == EPlayCheckMp4Contents::Fragments);
	{
		const FDecodedClip Clip = DecodeOnWorker(CutPath);
		AddInfo(FString::Printf(TEXT("a file cut mid-way through its first fragment's data decodes %d frames (opened: %s)"),
			Clip.PresentationSeconds.Num(), Clip.bOpened ? TEXT("yes") : *Clip.Error));
	}
	{
		const FString PartialPath = TransientPath(TEXT("cut.partial.mp4"));
		const FString AsideWildcard = TransientPath(TEXT("cut.partial.*.mp4"));
		DeleteMatching(AsideWildcard);
		ON_SCOPE_EXIT
		{
			DeleteMatching(AsideWildcard);
		};
		UTEST_EQUAL("the cut file is left as a crash's partial", IFileManager::Get().Copy(*PartialPath, *CutPath), static_cast<uint32>(COPY_OK));
		AddExpectedMessagePlain(TEXT("moved aside to"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		FString Note;
		UTEST_EQUAL("the next recording gets the usual partial path", ClaimPlayCheckPartialPath(Mp4Path, TEXT("ContentsOfCutFiles"), Note), PartialPath);
		UTEST_EQUAL(*FString::Printf(TEXT("and the cut partial is set aside, not deleted (%s)"), *Note), FindMatching(AsideWildcard).Num(), 1);
		UTEST_TRUE("set-aside names are partial names", IsPlayCheckPartialMp4Filename(FPaths::GetCleanFilename(FindMatching(AsideWildcard)[0]), TEXT("cut")));
	}
	UTEST_TRUE("cut in its header", CutAt(Boxes[MoofIndices[0]].Offset - 1));
	UTEST_TRUE("holds no frame", ReadPlayCheckMp4Contents(CutPath) == EPlayCheckMp4Contents::NoFrame);
	UTEST_TRUE("<tag>.partial.mp4 is a partial name", IsPlayCheckPartialMp4Filename(TEXT("match.partial.mp4"), TEXT("match")));
	UTEST_TRUE("so is a set-aside one with a suffix", IsPlayCheckPartialMp4Filename(TEXT("match.partial.20261110-001234-2.mp4"), TEXT("match")));
	UTEST_FALSE("a published mp4 whose tag holds .partial. is not",
		IsPlayCheckPartialMp4Filename(TEXT("match.partial.test.mp4"), TEXT("match.partial.test")));
	UTEST_FALSE("nor is another tag's partial", IsPlayCheckPartialMp4Filename(TEXT("other.partial.mp4"), TEXT("match")));

	UTEST_TRUE("the whole file is copied", CutAt(Bytes.Num()));
	{
		const FScopedFileHandle Writer(CutPath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE);
		UTEST_TRUE("a writer holds the copy", Writer.IsOpen());
		UTEST_TRUE("which reads as unreadable", ReadPlayCheckMp4Contents(CutPath) == EPlayCheckMp4Contents::Unreadable);
	}
	UTEST_TRUE("and as complete once the writer lets go", ReadPlayCheckMp4Contents(CutPath) == EPlayCheckMp4Contents::Complete);
	return true;
}

// Sample data with no index, as a regular mp4 cut short leaves it, is footage: an earlier run's partial holding it is set aside, never deleted.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4UnindexedDataIsFootageTest,
	"PlayCheck.Mp4Muxer.UnindexedDataIsFootage", PlayCheckMp4MuxerTest::Flags)
bool FPlayCheckMp4UnindexedDataIsFootageTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4MuxerTest;
	const FString Mp4Path = TransientPath(TEXT("unindexed.mp4"));
	const FString PartialPath = TransientPath(TEXT("unindexed.partial.mp4"));
	const FString AsideWildcard = TransientPath(TEXT("unindexed.partial.*.mp4"));
	const FScopedFiles Files({ Mp4Path, PartialPath });
	DeleteMatching(AsideWildcard);
	ON_SCOPE_EXIT
	{
		DeleteMatching(AsideWildcard);
	};
	const auto PlantBoxes = [&PartialPath](const uint32 MdatSizeField, const int32 MdatBytes, const bool bLargeSize)
	{
		TArray<uint8> Bytes = { 0, 0, 0, 16, 'f', 't', 'y', 'p', 'i', 's', 'o', 'm', 0, 0, 2, 0 };
		Bytes.Append({ static_cast<uint8>(MdatSizeField >> 24), static_cast<uint8>(MdatSizeField >> 16), static_cast<uint8>(MdatSizeField >> 8),
			static_cast<uint8>(MdatSizeField), 'm', 'd', 'a', 't' });
		if (bLargeSize)
		{
			Bytes.AddZeroed(8);
		}
		Bytes.Append(Stream, MdatBytes);
		return FFileHelper::SaveArrayToFile(Bytes, *PartialPath);
	};
	UTEST_TRUE("an empty mdat is planted", PlantBoxes(8, 0, false));
	UTEST_TRUE("which holds no frame", ReadPlayCheckMp4Contents(PartialPath) == EPlayCheckMp4Contents::NoFrame);
	UTEST_TRUE("a cut mdat is planted", PlantBoxes(4096, 200, false));
	UTEST_TRUE("which holds frames with no index", ReadPlayCheckMp4Contents(PartialPath) == EPlayCheckMp4Contents::Unindexed);
	UTEST_TRUE("an mdat with a 64-bit size not yet written is planted", PlantBoxes(1, 200, true));
	UTEST_TRUE("which holds frames with no index too", ReadPlayCheckMp4Contents(PartialPath) == EPlayCheckMp4Contents::Unindexed);
	UTEST_TRUE("a whole mdat is planted", PlantBoxes(8 + 200, 200, false));
	UTEST_TRUE("which holds frames with no index as well", ReadPlayCheckMp4Contents(PartialPath) == EPlayCheckMp4Contents::Unindexed);

	AddExpectedMessagePlain(TEXT("moved aside to"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	FString Note;
	UTEST_EQUAL("the next recording gets the usual partial path", ClaimPlayCheckPartialPath(Mp4Path, TEXT("UnindexedDataIsFootage"), Note), PartialPath);
	const TArray<FString> Aside = FindMatching(AsideWildcard);
	UTEST_EQUAL(*FString::Printf(TEXT("the earlier partial is set aside, not deleted (%s)"), *Note), Aside.Num(), 1);
	UTEST_TRUE("whole", IFileManager::Get().FileSize(*Aside[0]) == 16 + 8 + 200);
	UTEST_TRUE("and the note says it has no index", Note.Contains(DescribePlayCheckMp4Contents(EPlayCheckMp4Contents::Unindexed)));
	return true;
}

// An earlier partial file held by a player or writer is left as it is, without retries; the new one gets its own name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4MuxerHeldStalePartialIsKeptTest,
	"PlayCheck.Mp4Muxer.HeldStalePartialFileIsKept", PlayCheckMp4MuxerTest::Flags)
bool FPlayCheckMp4MuxerHeldStalePartialIsKeptTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4MuxerTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddInfo(TEXT("Media Foundation is not installed here; the muxer test is skipped"));
		return true;
	}
	const FString Mp4Path = TransientPath(TEXT("held.mp4"));
	const FString PartialPath = TransientPath(TEXT("held.partial.mp4"));
	const FString TimedWildcard = TransientPath(TEXT("held.partial.*.mp4"));
	const FScopedFiles Files({ Mp4Path, PartialPath });
	DeleteMatching(TimedWildcard);
	ON_SCOPE_EXIT
	{
		DeleteMatching(TimedWildcard);
	};

	// A finished container whose move failed, left at the partial path.
	{
		FPlayCheckMp4Muxer Muxer;
		UTEST_TRUE("the first muxer initializes", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
		UTEST_TRUE("its frames are written", WriteFrames(Muxer, FrameCount));
		UTEST_TRUE("it finalizes", Muxer.Finalize());
	}
	UTEST_EQUAL("it is copied to the partial path", IFileManager::Get().Copy(*PartialPath, *Mp4Path), static_cast<uint32>(COPY_OK));
	TArray<uint8> StaleBytes;
	UTEST_TRUE("the stale partial reads", FFileHelper::LoadFileToArray(StaleBytes, *PartialPath));

	struct FHolder
	{
		const TCHAR* Name;
		DWORD Access;
		DWORD ShareMode;
	};
	const FHolder Holders[] =
	{
		{ TEXT("a player"), GENERIC_READ, FILE_SHARE_READ },
		{ TEXT("a writer"), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE },
	};
	AddExpectedMessagePlain(TEXT("was left as it was"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2 * UE_ARRAY_COUNT(Holders));
	for (const FHolder& Holder : Holders)
	{
		const FScopedFileHandle Handle(PartialPath, Holder.Access, Holder.ShareMode);
		UTEST_TRUE(*FString::Printf(TEXT("%s holds the stale partial"), Holder.Name), Handle.IsOpen());

		{
			FPlayCheckMp4Muxer Muxer;
			const double StartSeconds = FPlatformTime::Seconds();
			UTEST_TRUE(*FString::Printf(TEXT("with %s holding it, a muxer initializes"), Holder.Name),
				Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
			// A move retried ten times half a second apart would take five seconds.
			UTEST_TRUE("without waiting on retries", FPlatformTime::Seconds() - StartSeconds < 2.0);
			UTEST_TRUE(*FString::Printf(TEXT("under a partial name of its own (%s)"), *Muxer.GetPartialPath()),
				Muxer.GetPartialPath() != PartialPath && FindMatching(TimedWildcard).Contains(Muxer.GetPartialPath()));
			UTEST_TRUE(*FString::Printf(TEXT("which its note names (%s)"), *Muxer.GetPartialNote()),
				Muxer.GetPartialNote().Contains(FPaths::GetCleanFilename(Muxer.GetPartialPath())));
		}
		UTEST_EQUAL("and leaves no file of its own", FindMatching(TimedWildcard).Num(), 0);

		{
			FPlayCheckMp4Muxer Muxer;
			UTEST_TRUE("a second muxer initializes", Muxer.Initialize(Mp4Path, Width, Height, Fps, BitrateBitsPerSecond));
			UTEST_TRUE("its frames are written", WriteFrames(Muxer, FrameCount));
			UTEST_TRUE("it finalizes", Muxer.Finalize());
		}
		UTEST_EQUAL("and leaves no partial file of its own", FindMatching(TimedWildcard).Num(), 0);
		const FDecodedClip Clip = DecodeOnWorker(Mp4Path);
		UTEST_TRUE(*FString::Printf(TEXT("its mp4 opens (%s)"), *Clip.Error), Clip.bOpened);
		UTEST_EQUAL("with every frame", Clip.PresentationSeconds.Num(), FrameCount);
	}
	TArray<uint8> KeptBytes;
	UTEST_TRUE("the stale partial is still there", FFileHelper::LoadFileToArray(KeptBytes, *PartialPath));
	UTEST_TRUE("unchanged", KeptBytes == StaleBytes);
	return true;
}

// Keyframes are forced on the first frame, then about once a second of wall clock at any frame rate.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRealtimeKeyframeCadenceTest,
	"PlayCheck.RealtimeRecorder.KeyframeCadence", PlayCheckMp4MuxerTest::Flags)
bool FPlayCheckRealtimeKeyframeCadenceTest::RunTest(const FString& Parameters)
{
	constexpr int32 RecordFps = 30;
	constexpr double FrameInterval = 1.0 / RecordFps;
	constexpr double IntervalSeconds = FPlayCheckRealtimeRecorder::KeyframeIntervalSeconds;
	const auto KeyframeTimes = [](const TArray<double>& FrameTimes)
	{
		TArray<double> Keyframes;
		double PreviousKeyframeSeconds = 0.0;
		for (int32 FrameIndex = 0; FrameIndex < FrameTimes.Num(); ++FrameIndex)
		{
			if (FPlayCheckRealtimeRecorder::IsKeyframeDue(FrameIndex, FrameTimes[FrameIndex], PreviousKeyframeSeconds, FrameInterval))
			{
				PreviousKeyframeSeconds = FrameTimes[FrameIndex];
				Keyframes.Add(FrameTimes[FrameIndex]);
			}
		}
		return Keyframes;
	};
	const auto EvenTimes = [](const double StartSeconds, const double Step, const int32 Count)
	{
		TArray<double> Times;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Times.Add(StartSeconds + Index * Step);
		}
		return Times;
	};

	UTEST_TRUE("the first frame", FPlayCheckRealtimeRecorder::IsKeyframeDue(0, 12345.0, 12345.0, FrameInterval));

	struct FPace
	{
		double Fps;
		int32 FramesPerKeyframe;
	};
	for (const FPace Pace : { FPace{ 30.0, 30 }, FPace{ 10.0, 10 }, FPace{ 7.0, 7 } })
	{
		const TArray<double> Keyframes = KeyframeTimes(EvenTimes(100.0, 1.0 / Pace.Fps, 10 * Pace.FramesPerKeyframe));
		UTEST_EQUAL(*FString::Printf(TEXT("keyframes at %.0f fps"), Pace.Fps), Keyframes.Num(), 10);
		for (int32 Index = 1; Index < Keyframes.Num(); ++Index)
		{
			UTEST_EQUAL_TOLERANCE(*FString::Printf(TEXT("keyframe %d at %.0f fps, %d frames after the one before"), Index, Pace.Fps, Pace.FramesPerKeyframe),
				Keyframes[Index] - Keyframes[Index - 1], Pace.FramesPerKeyframe / Pace.Fps, 1.0e-6);
		}
	}
	{
		const TArray<double> Keyframes = KeyframeTimes(EvenTimes(100.0, 1.0 / 144.0, 1440));
		UTEST_TRUE("keyframes at 144 fps", Keyframes.Num() >= 9);
		for (int32 Index = 1; Index < Keyframes.Num(); ++Index)
		{
			const double Gap = Keyframes[Index] - Keyframes[Index - 1];
			UTEST_TRUE(*FString::Printf(TEXT("keyframe %d at 144 fps comes about a second after the one before (%.4f s)"), Index, Gap),
				Gap >= IntervalSeconds - 0.5 * FrameInterval - 1.0e-9 && Gap <= IntervalSeconds - 0.5 * FrameInterval + 1.0 / 144.0 + 1.0e-9);
		}
	}

	TArray<double> UnevenTimes;
	for (int32 Index = 0, StepMs = 15; Index < 400; ++Index, StepMs = 15 + (StepMs + 37) % 81)
	{
		UnevenTimes.Add((UnevenTimes.IsEmpty() ? 50.0 : UnevenTimes.Last()) + StepMs / 1000.0);
	}
	const TArray<double> Keyframes = KeyframeTimes(UnevenTimes);
	UTEST_TRUE("uneven frames have keyframes", Keyframes.Num() > 10);
	for (int32 Index = 1; Index < Keyframes.Num(); ++Index)
	{
		const double Gap = Keyframes[Index] - Keyframes[Index - 1];
		UTEST_TRUE(*FString::Printf(TEXT("uneven keyframe %d is about a second after the one before (%.3f s)"), Index, Gap),
			Gap >= IntervalSeconds - 0.5 * FrameInterval - 1.0e-9 && Gap <= IntervalSeconds + 0.095 + 1.0e-9);
	}
	return true;
}

// The recorder's mp4 and index from encoder packets: pre-keyframe packets skipped, times from 0, a repeated time moved.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRealtimeMp4FromPacketsTest,
	"PlayCheck.RealtimeRecorder.Mp4AndIndexFromPackets", PlayCheckMp4MuxerTest::Flags)
bool FPlayCheckRealtimeMp4FromPacketsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckMp4MuxerTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddInfo(TEXT("Media Foundation is not installed here; the recorder test is skipped"));
		return true;
	}
	const FString Mp4Path = TransientPath(TEXT("recorded.mp4"));
	const FScopedFiles Files({ Mp4Path, TransientPath(TEXT("recorded.partial.mp4")) });

	// Frames 5 to 44, 2 s in: 5 to 9 precede the keyframe at 10, and frame 20 repeats frame 19's time.
	constexpr int32 FirstFrame = 5;
	constexpr int32 FirstKeyframe = KeyframeInterval;
	constexpr int32 RepeatedFrame = 20;
	constexpr int64 OffsetHns = 2 * HundredNanosecondsPerSecond;
	constexpr int64 StepHns = 10000;
	constexpr double StartSeconds = 1000.0;
	constexpr int64 FirstEngineFrame = 500;
	TArray<FPlayCheckRealtimeRecorder::FTestPacket> Packets;
	for (int32 FrameIndex = FirstFrame; FrameIndex < FrameCount; ++FrameIndex)
	{
		FPlayCheckRealtimeRecorder::FTestPacket& Packet = Packets.AddDefaulted_GetRef();
		Packet.Data.Append(Stream + FrameOffsets[FrameIndex], FrameOffsets[FrameIndex + 1] - FrameOffsets[FrameIndex]);
		Packet.TimestampHns = OffsetHns + FrameTimeHns(FrameIndex == RepeatedFrame ? FrameIndex - 1 : FrameIndex);
		Packet.bKeyframe = FrameIndex % KeyframeInterval == 0;
		Packet.EngineFrame = FirstEngineFrame + FrameIndex;
	}
	AddExpectedMessagePlain(TEXT("does not come after"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	FPlayCheckRealtimeRecorder Recorder;
	Recorder.MuxPacketsForTest(Mp4Path, Width, Height, StartSeconds, Packets);

	UTEST_EQUAL(*FString::Printf(TEXT("mp4_status (%s)"), *Recorder.GetMp4Error()), Recorder.GetMp4Status(), FString(TEXT("ok")));
	UTEST_EQUAL("the mp4 is published", Recorder.GetMp4Path(), Mp4Path);
	const FString& Note = Recorder.GetMp4Note();
	UTEST_TRUE(*FString::Printf(TEXT("the note counts the packets before the keyframe (%s)"), *Note),
		Note.Contains(TEXT("the first 5 encoded packets came before any keyframe")));
	UTEST_TRUE(*FString::Printf(TEXT("and the frame moved (%s)"), *Note), Note.Contains(TEXT("1 frames came no later than the frame before them")));

	const TArray<FPlayCheckMuxedFrame>& MuxedFrames = Recorder.GetMuxedFrames();
	UTEST_EQUAL("the index lists every frame from the first keyframe", MuxedFrames.Num(), FrameCount - FirstKeyframe);
	const auto ExpectedTimeHns = [](const int32 FrameIndex)
	{
		return FrameIndex == RepeatedFrame ? FrameTimeHns(FrameIndex - 1) + StepHns - FrameTimeHns(FirstKeyframe)
			: FrameTimeHns(FrameIndex) - FrameTimeHns(FirstKeyframe);
	};
	for (int32 Index = 0; Index < MuxedFrames.Num(); ++Index)
	{
		UTEST_EQUAL(*FString::Printf(TEXT("index row %d's time"), Index), MuxedFrames[Index].TimeHns, ExpectedTimeHns(FirstKeyframe + Index));
		UTEST_EQUAL(*FString::Printf(TEXT("index row %d's engine frame"), Index), MuxedFrames[Index].EngineFrame, FirstEngineFrame + FirstKeyframe + Index);
		if (Index + 1 < MuxedFrames.Num())
		{
			UTEST_EQUAL(*FString::Printf(TEXT("index row %d lasts until the next"), Index), MuxedFrames[Index].DurationHns,
				MuxedFrames[Index + 1].TimeHns - MuxedFrames[Index].TimeHns);
		}
	}
	UTEST_EQUAL("the last frame the mp4 holds", Recorder.GetLastMp4EngineFrame(), FirstEngineFrame + FrameCount - 1);
	UTEST_EQUAL_TOLERANCE("the mp4's first sample on the wall clock", Recorder.GetFirstEncodedFrameWallClock(),
		StartSeconds + static_cast<double>(OffsetHns + FrameTimeHns(FirstKeyframe)) / HundredNanosecondsPerSecond, 1.0e-6);

	const FDecodedClip Clip = DecodeOnWorker(Mp4Path);
	UTEST_TRUE(*FString::Printf(TEXT("the mp4 opens (%s)"), *Clip.Error), Clip.bOpened);
	UTEST_EQUAL("it holds the frames the index lists", Clip.PresentationSeconds.Num(), MuxedFrames.Num());
	for (int32 Index = 0; Index < FMath::Min(Clip.PresentationSeconds.Num(), MuxedFrames.Num()); ++Index)
	{
		UTEST_EQUAL_TOLERANCE(*FString::Printf(TEXT("frame %d plays at its index time"), Index),
			Clip.PresentationSeconds[Index], static_cast<double>(MuxedFrames[Index].TimeHns) / HundredNanosecondsPerSecond, 0.002);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "PlayCheckBurstManager.h"
#include "PlayCheckFrameSource.h"
#include "PlayCheckModule.h"
#include "PlayCheckMp4Decoder.h"
#include "PlayCheckMp4Encoder.h"
#include "PlayCheckStills.h"
#include "Tests/PlayCheckCaptureTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace PlayCheckStillsTest
{
	using namespace PlayCheckCaptureTestHelpers;

	constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
	constexpr int32 Fps = 30;
	constexpr int32 KeyframeInterval = 10;
	constexpr int32 ClipFrameCount = 40;
	static_assert(ClipFrameCount <= DigitBase * DigitBase * DigitBase, "three digits must number every frame");

	bool ProduceNumberedFrame(const int32 FrameIndex, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError)
	{
		OutWidth = Width;
		OutHeight = Height;
		FillNumberedFrame(FrameIndex, FIntPoint(Width, Height), OutPixels);
		return true;
	}

	FString MakeTestDirectory(const TCHAR* const Name)
	{
		const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("PlayCheckStills") / Name);
		IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists=*/false, /*Tree=*/true);
		IFileManager::Get().MakeDirectory(*Directory, /*Tree=*/true);
		return Directory;
	}

	bool EncodeNumberedClip(FAutomationTestBase& Test, const FString& Mp4Path, const int32 FrameCount = ClipFrameCount)
	{
		const FPlayCheckMp4EncodeOutcome Outcome = UE::PlayCheck::EncodeFrameSequenceOnWorker(Mp4Path, FrameCount, Fps, KeyframeInterval, ProduceNumberedFrame);
		return Test.TestTrue(FString::Printf(TEXT("the clip encoded (%s)"), *Outcome.Error), Outcome.bSuccess);
	}

	// A clip at the caller's size and frame times, a keyframe every KeyframeInterval frames.
	struct FClipSpec
	{
		int32 FrameCount = ClipFrameCount;
		FIntPoint Size = FIntPoint(Width, Height);
		// Frame 0's time; each later frame starts where the one before it ends.
		int64 FirstTimeHns = 0;
		// Frames last 20, 35 and 50 ms in turn, not 1/Fps.
		bool bUnevenTimes = false;
	};

	int64 GetClipFrameDurationHns(const FClipSpec& Spec, const int32 Frame)
	{
		return Spec.bUnevenTimes ? 200000 + 150000 * (Frame % 3) : 10000000 / Fps;
	}

	int64 GetClipFrameTimeHns(const FClipSpec& Spec, const int32 Frame)
	{
		int64 TimeHns = Spec.FirstTimeHns;
		for (int32 Before = 0; Before < Frame; ++Before)
		{
			TimeHns += GetClipFrameDurationHns(Spec, Before);
		}
		return TimeHns;
	}

	// Writes Spec's frames FromFrame..ToFrame-1 to an encoder already initialized; empty when every frame was taken.
	FString WriteClipFrames(FPlayCheckMp4Encoder& Encoder, const FClipSpec& Spec, const int32 FromFrame, const int32 ToFrame)
	{
		TArray<FColor> Pixels;
		for (int32 Frame = FromFrame; Frame < ToFrame; ++Frame)
		{
			FillNumberedFrame(Frame, Spec.Size, Pixels);
			if (!Encoder.WriteFrameAt(Pixels, Spec.Size.X, Spec.Size.Y, GetClipFrameTimeHns(Spec, Frame), GetClipFrameDurationHns(Spec, Frame),
				Frame % KeyframeInterval == 0))
			{
				return FString::Printf(TEXT("frame %d: %s"), Frame, *Encoder.GetLastError());
			}
		}
		return FString();
	}

	bool EncodeClip(FAutomationTestBase& Test, const FString& Mp4Path, const FClipSpec& Spec)
	{
		const FString Error = RunOnWorker<FString>([Mp4Path, Spec]()
		{
			FPlayCheckMp4Encoder Encoder;
			FString EncodeError;
			if (!Encoder.Initialize(Mp4Path, Spec.Size.X, Spec.Size.Y, Fps, KeyframeInterval))
			{
				EncodeError = Encoder.GetLastError();
			}
			else
			{
				EncodeError = WriteClipFrames(Encoder, Spec, 0, Spec.FrameCount);
				if (EncodeError.IsEmpty() && !Encoder.Finalize())
				{
					EncodeError = Encoder.GetLastError();
				}
			}
			if (!EncodeError.IsEmpty())
			{
				Encoder.Abandon();
			}
			return EncodeError;
		});
		return Test.TestTrue(FString::Printf(TEXT("the %dx%d clip of %d frames encoded (%s)"), Spec.Size.X, Spec.Size.Y, Spec.FrameCount, *Error), Error.IsEmpty());
	}

	// The offsets at which the file's top-level boxes of Type start, and the offset its last box ends at.
	TArray<int64> FindTopLevelBoxes(const TArray<uint8>& Bytes, const ANSICHAR* const Type)
	{
		TArray<int64> Offsets;
		int64 Offset = 0;
		while (Offset + 8 <= Bytes.Num())
		{
			const int64 Size = (static_cast<int64>(Bytes[Offset]) << 24) | (static_cast<int64>(Bytes[Offset + 1]) << 16) | (static_cast<int64>(Bytes[Offset + 2]) << 8) | Bytes[Offset + 3];
			if (FMemory::Memcmp(&Bytes[Offset + 4], Type, 4) == 0)
			{
				Offsets.Add(Offset);
			}
			if (Size < 8)
			{
				break;
			}
			Offset += Size;
		}
		return Offsets;
	}

	// A frame source that decodes nothing: Count frames at Fps, for the selection rules.
	class FFakeFrameSource final : public IPlayCheckFrameSource
	{
	public:
		explicit FFakeFrameSource(const int32 Count, const int32 FramesPerSecond = Fps)
		{
			for (int32 Index = 0; Index < Count; ++Index)
			{
				FPlayCheckSourceFrame& Frame = Frames.AddDefaulted_GetRef();
				Frame.Index = Index;
				Frame.TimeSeconds = static_cast<double>(Index) / FramesPerSecond;
				Frame.DurationSeconds = 1.0 / FramesPerSecond;
			}
		}

		// Frames starting at StartSeconds, each ending where the next starts; the last one lasts LastDurationSeconds.
		FFakeFrameSource(const TConstArrayView<double> StartSeconds, const double LastDurationSeconds)
		{
			for (int32 Index = 0; Index < StartSeconds.Num(); ++Index)
			{
				FPlayCheckSourceFrame& Frame = Frames.AddDefaulted_GetRef();
				Frame.Index = Index;
				Frame.TimeSeconds = StartSeconds[Index];
				Frame.DurationSeconds = Index + 1 < StartSeconds.Num() ? StartSeconds[Index + 1] - StartSeconds[Index] : LastDurationSeconds;
			}
		}
		virtual FIntPoint GetFrameSize() const override { return FIntPoint(Width, Height); }
		virtual const TArray<FPlayCheckSourceFrame>& GetFrames() const override { return Frames; }
		virtual const TCHAR* GetPixelFormatName() const override { return TEXT("none"); }
		virtual bool ReadFrame(int32, TArray<FColor>&, FString& OutError) override
		{
			OutError = TEXT("the fake source holds no pixels");
			return false;
		}
		virtual FPlayCheckFrameSourceStats GetStats() const override { return FPlayCheckFrameSourceStats(); }

	private:
		TArray<FPlayCheckSourceFrame> Frames;
	};

	// A frame's row as a run records it. Engine frames step by 7 and world time by 0.05 s, so a row joined to the wrong
	// frame is told from the right one.
	int64 RowEngineFrame(const int32 Frame) { return 1000 + 7 * static_cast<int64>(Frame); }
	double RowWorldElapsed(const int32 Frame) { return 12.5 + 0.05 * Frame; }
	FString RunFrameName(const int32 StillNumber) { return FString::Printf(TEXT("clip_20260102-030405_frame_%04d.png"), StillNumber); }

	constexpr int32 SheetsStride = 6;

	// Frame's frame_timings[] row, its PNG the run's StillNumber-th, with its mp4_frame when bWithMp4Frame.
	FString MakeRow(const int32 Frame, const int32 StillNumber, const bool bWithMp4Frame = true)
	{
		return FString::Printf(TEXT("{\"file\":\"%s\",%s\"engine_frame\":%lld,\"world_elapsed_time\":%.3f,\"world_tick_counter\":%d,\"wall_clock_time\":%.3f,\"world_time_seconds\":%.3f}"),
			*RunFrameName(StillNumber), bWithMp4Frame ? *FString::Printf(TEXT("\"mp4_frame\":%d,"), Frame) : TEXT(""), RowEngineFrame(Frame), RowWorldElapsed(Frame), 300 + Frame,
			5000.0 + Frame, RowWorldElapsed(Frame));
	}

	// A row for every Stride-th frame of the clip, in order; with a row whose frame never reached the mp4 (a null
	// mp4_frame) before frame 2's when bWithUnfilmedRow.
	TArray<FString> MakeRows(const bool bWithMp4Frame = true, const bool bWithUnfilmedRow = false, const int32 Stride = 1)
	{
		TArray<FString> Rows;
		for (int32 Frame = 0; Frame < ClipFrameCount; Frame += Stride)
		{
			if (bWithUnfilmedRow && Frame == 2)
			{
				Rows.Add(TEXT("{\"file\":null,\"mp4_frame\":null,\"engine_frame\":7,\"world_elapsed_time\":1.0}"));
			}
			Rows.Add(MakeRow(Frame, Frame / Stride, bWithMp4Frame));
		}
		return Rows;
	}

	// A player's folder as its capture leaves it beside the mp4: a manifest naming the mp4, with Rows as its
	// frame_timings[] and no frame listed, saying the run was filmed with Stills when given. Realtime also has
	// mp4_frames.jsonl, IndexLines lines of it, every SheetsStride-th naming the run's own still when bIndexNamesStills.
	bool WriteRun(const FString& Directory, const bool bRealtime, const TArray<FString>& Rows, const TCHAR* const Stills = nullptr, const int32 Player = 1,
		const int32 IndexLines = ClipFrameCount, const bool bIndexNamesStills = false)
	{
		IFileManager::Get().MakeDirectory(*Directory, true);
		FString Lines;
		for (int32 Frame = 0; bRealtime && Frame < IndexLines; ++Frame)
		{
			Lines += FString::Printf(TEXT("{\"mp4_frame\":%d,\"mp4_time_seconds\":%.6f,\"engine_frame\":%lld,\"wall_clock_time\":%.3f,\"world_elapsed_time\":%.3f,\"world_tick_counter\":%d,\"world_time_seconds\":%.3f,\"still\":%s}\n"),
				Frame, static_cast<double>(Frame) / Fps, RowEngineFrame(Frame), 5000.0 + Frame, RowWorldElapsed(Frame), 300 + Frame, RowWorldElapsed(Frame),
				bIndexNamesStills && Frame % SheetsStride == 0 ? *FString::Printf(TEXT("\"%s\""), *RunFrameName(Frame / SheetsStride)) : TEXT("null"));
		}
		const FString Mode = bRealtime
			? FString::Printf(TEXT("\"timing_mode\":\"realtime\",\"mp4_codec_used\":\"nvenc_h264\",\"mp4_frames_path\":\"mp4_frames.jsonl\",\"mp4_frame_count\":%d,"), IndexLines)
			: FString(TEXT("\"timing_mode\":\"fixed\",\"fixed_fps\":30,\"mp4_codec_used\":\"h264_mf\",\"mp4_keyframe_interval_frames\":10,\"mp4_frames_path\":null,"));
		const FString FilmedWith = Stills == nullptr ? FString()
			: FString::Printf(TEXT("\"stills\":\"%s\",\"stills_pixels\":\"%s\","), Stills, bRealtime && !Rows.IsEmpty() ? TEXT("mp4") : TEXT("capture"));
		const FString Manifest = FString::Printf(TEXT("{\"manifest_version\":8,\"manifest_kind\":\"single_client\",\"tag\":\"clip\",\"run_timestamp\":\"20260102-030405\",%s%s")
			TEXT("\"filmed_player\":{\"number\":%d},\"delivered_frames\":%d,\"mp4_path\":\"clip.mp4\",\"mp4_status\":\"ok\",\"playback_fps_used\":30,\"frames\":[],\"frame_timings\":[%s]}"),
			*Mode, *FilmedWith, Player, Rows.Num(), *FString::Join(Rows, TEXT(",")));
		return (!bRealtime || FFileHelper::SaveStringToFile(Lines, *(Directory / TEXT("mp4_frames.jsonl")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			&& FFileHelper::SaveStringToFile(Manifest, *(Directory / TEXT("manifest.json")));
	}

	// A Realtime player's folder with RowCount lines in its frame index.
	bool WriteRealtimeRun(const FString& Directory, const int32 Player, const int32 RowCount)
	{
		return WriteRun(Directory, /*bRealtime=*/true, TArray<FString>(), nullptr, Player, RowCount, /*bIndexNamesStills=*/true);
	}

	// A run filmed with stills sheets or none, as its capture leaves it: the mp4, unless !bWithMp4, and no frame PNG. Fixed
	// keeps a row per mp4 frame; Realtime a row for every SheetsStride-th with sheets, and none with none.
	bool WriteRunWithoutFramePngs(FAutomationTestBase& Test, const FString& Directory, const bool bRealtime, const TCHAR* const Stills, const bool bWithMp4 = true)
	{
		IFileManager::Get().MakeDirectory(*Directory, true);
		if (bWithMp4 && !EncodeNumberedClip(Test, Directory / TEXT("clip.mp4")))
		{
			return false;
		}
		const bool bWithRows = !bRealtime || FCString::Strcmp(Stills, TEXT("sheets")) == 0;
		return WriteRun(Directory, bRealtime, bWithRows ? MakeRows(true, false, bRealtime ? SheetsStride : 1) : TArray<FString>(), Stills);
	}

	// Ticks Service until Future has its result.
	template <typename ResultType>
	bool WaitForResult(FAutomationTestBase& Test, FPlayCheckStills& Service, const TFuture<ResultType>& Future, const TCHAR* const What)
	{
		const double DeadlineSeconds = FPlatformTime::Seconds() + 120.0;
		while (!Future.IsReady() && FPlatformTime::Seconds() < DeadlineSeconds)
		{
			FPlatformProcess::Sleep(0.002f);
			Service.Tick();
		}
		return Test.TestTrue(FString::Printf(TEXT("%s has its result"), What), Future.IsReady());
	}

	FPlayCheckStillsRequest MakeFramesRequest(const FString& Run, std::initializer_list<int32> Frames, const int32 Player = INDEX_NONE)
	{
		FPlayCheckStillsRequest Request;
		Request.Run = Run;
		Request.Player = Player;
		Request.Selection.Frames = Frames;
		return Request;
	}

	FIntPoint ReadSizeField(const FJsonObject& Object, const TCHAR* const Field)
	{
		const TArray<TSharedPtr<FJsonValue>>* Size = nullptr;
		return Object.TryGetArrayField(Field, Size) && Size->Num() == 2
			? FIntPoint(static_cast<int32>((*Size)[0]->AsNumber()), static_cast<int32>((*Size)[1]->AsNumber())) : FIntPoint::ZeroValue;
	}

	// The frame_timings[] rows' "file" and "mp4_frame", checked to be FrameCount rows naming frames 0.. in order.
	void CheckRowsNameEveryFrame(FAutomationTestBase& Test, const FFilmedRun& Run, const int32 FrameCount)
	{
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (!Test.TestTrue(TEXT("the manifest holds frame_timings"), Run.Manifest->TryGetArrayField(TEXT("frame_timings"), Rows))
			|| !Test.TestEqual(TEXT("frame_timings[] keeps a row for every frame"), Rows->Num(), FrameCount))
		{
			return;
		}
		for (int32 Frame = 0; Frame < FrameCount; ++Frame)
		{
			const TSharedPtr<FJsonObject> Row = (*Rows)[Frame]->AsObject();
			double Mp4Frame = -1.0;
			Test.TestTrue(FString::Printf(TEXT("row %d names mp4 frame %d"), Frame, Frame), Row->TryGetNumberField(TEXT("mp4_frame"), Mp4Frame) && Mp4Frame == Frame);
			Test.TestEqual(FString::Printf(TEXT("row %d keeps its frame's name"), Frame), Row->GetStringField(TEXT("file")),
				FString::Printf(TEXT("%s_%s_frame_%04d.png"), *Run.Result.Tag, *Run.Result.RunTimestamp, Frame));
		}
	}

	// Each frame PNG of Run on disk shows its own number at Size.
	void CheckFramePngs(FAutomationTestBase& Test, const FFilmedRun& Run, const int32 FrameCount, const FIntPoint Size)
	{
		for (int32 Frame = 0; Frame < FrameCount; ++Frame)
		{
			const FString Name = FString::Printf(TEXT("%s_%s_frame_%04d.png"), *Run.Result.Tag, *Run.Result.RunTimestamp, Frame);
			TArray<FColor> Pixels;
			FIntPoint PngSize;
			Test.TestTrue(FString::Printf(TEXT("%s is on disk at %dx%d and shows frame %d"), *Name, Size.X, Size.Y, Frame),
				LoadPng(Run.Directory / Name, Pixels, PngSize) && PngSize == Size && ReadFrameNumber(Pixels, Size) == Frame);
		}
	}
}

// Any frame of an mp4 comes back by number, in any order, as the frame its pixels say it is; reading every frame in
// order costs one decode each and no seek.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsFrameSourceReadsByIndexTest,
	"PlayCheck.Stills.FrameSource.ReadsFramesByIndex", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsFrameSourceReadsByIndexTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	const FString Directory = MakeTestDirectory(TEXT("ReadsFramesByIndex"));
	const FString Mp4Path = Directory / TEXT("clip.mp4");
	if (!EncodeNumberedClip(*this, Mp4Path))
	{
		return false;
	}

	const TArray<int32> Scrambled = { 0, 39, 5, 5, 23, 22, 38, 10, 9, 0, 31, 30, 29 };
	const FReadFrames Read = ReadFramesOnWorker(Mp4Path, Scrambled);
	if (!TestTrue(FString::Printf(TEXT("the source opened (%s)"), *Read.OpenError), Read.OpenError.IsEmpty()))
	{
		return false;
	}
	TestEqual(TEXT("frames the source lists"), Read.FrameCount, ClipFrameCount);
	TestEqual(TEXT("frame size"), Read.FrameSize, FIntPoint(Width, Height));
	for (int32 Frame = 0; Frame < Read.FrameTimes.Num(); ++Frame)
	{
		TestTrue(FString::Printf(TEXT("frame %d is shown at %d/%d s (%.5f)"), Frame, Frame, Fps, Read.FrameTimes[Frame]),
			FMath::Abs(Read.FrameTimes[Frame] - static_cast<double>(Frame) / Fps) < 1.0e-4);
	}
	for (int32 ReadIndex = 0; ReadIndex < Scrambled.Num(); ++ReadIndex)
	{
		TestEqual(FString::Printf(TEXT("read %d asked for frame %d and its pixels are that frame's (%s)"), ReadIndex, Scrambled[ReadIndex], *Read.Errors[ReadIndex]),
			Read.Numbers[ReadIndex], Scrambled[ReadIndex]);
	}
	AddInfo(FString::Printf(TEXT("scrambled reads: %d decoded, %d seeks, %d restarts"), Read.Stats.FramesDecoded, Read.Stats.Seeks, Read.Stats.Restarts));

	TArray<int32> Ascending;
	for (int32 Frame = 0; Frame < ClipFrameCount; ++Frame)
	{
		Ascending.Add(Frame);
	}
	const FReadFrames InOrder = ReadFramesOnWorker(Mp4Path, Ascending);
	for (int32 Frame = 0; Frame < InOrder.Numbers.Num(); ++Frame)
	{
		TestEqual(FString::Printf(TEXT("frame %d read in order (%s)"), Frame, *InOrder.Errors[Frame]), InOrder.Numbers[Frame], Frame);
	}
	TestEqual(TEXT("frames decoded to read every frame in order"), InOrder.Stats.FramesDecoded, ClipFrameCount);
	TestEqual(TEXT("seeks to read every frame in order"), InOrder.Stats.Seeks, 0);
	TestEqual(TEXT("restarts to read every frame in order"), InOrder.Stats.Restarts, 0);

	const FReadFrames Beyond = ReadFramesOnWorker(Mp4Path, { ClipFrameCount, -1 });
	TestEqual(TEXT("a frame past the end is not read"), Beyond.Numbers[0], static_cast<int32>(INDEX_NONE));
	TestTrue(FString::Printf(TEXT("and the error names the frame and the range held (%s)"), *Beyond.Errors[0]),
		Beyond.Errors[0].Contains(TEXT("no frame 40")) && Beyond.Errors[0].Contains(TEXT("0..39")));
	TestTrue(FString::Printf(TEXT("a negative frame is refused (%s)"), *Beyond.Errors[1]), Beyond.Errors[1].Contains(TEXT("no frame -1")));

	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}

// An mp4 cut short inside a fragment, as a crash leaves it, yields every frame of the fragments before the cut, each
// its own, and no frame after them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsFrameSourceCutShortTest,
	"PlayCheck.Stills.FrameSource.CutShortYieldsWholeFragments", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsFrameSourceCutShortTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	const FString Directory = MakeTestDirectory(TEXT("CutShort"));
	const FString Mp4Path = Directory / TEXT("whole.mp4");
	if (!EncodeNumberedClip(*this, Mp4Path))
	{
		return false;
	}
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("the clip was read back"), FFileHelper::LoadFileToArray(Bytes, *Mp4Path)))
	{
		return false;
	}
	const TArray<int64> Fragments = FindTopLevelBoxes(Bytes, "moof");
	const TArray<int64> Payloads = FindTopLevelBoxes(Bytes, "mdat");
	if (!TestEqual(TEXT("fragments in the whole clip"), Fragments.Num(), ClipFrameCount / KeyframeInterval)
		|| !TestEqual(TEXT("one mdat per fragment"), Payloads.Num(), Fragments.Num()))
	{
		return false;
	}
	TestEqual(TEXT("samples the whole clip lists"), ReadPlayCheckMp4Samples(Mp4Path).Num(), ClipFrameCount);

	struct FCut
	{
		const TCHAR* Name;
		int64 Size;
		int32 ExpectedFrames;
	};
	const FCut Cuts[] =
	{
		// Half way through the third fragment's samples: two fragments are whole.
		{ TEXT("mid_mdat"), (Payloads[2] + Fragments[3]) / 2, 2 * KeyframeInterval },
		// Inside the fourth fragment's header: three are whole.
		{ TEXT("mid_moof"), Fragments[3] + 12, 3 * KeyframeInterval },
		// Exactly after the first fragment.
		{ TEXT("after_first"), Fragments[1], KeyframeInterval },
	};
	for (const FCut& Cut : Cuts)
	{
		const FString CutPath = Directory / FString::Printf(TEXT("clip.partial.%s.mp4"), Cut.Name);
		TArray<uint8> CutBytes(Bytes.GetData(), static_cast<int32>(Cut.Size));
		FFileHelper::SaveArrayToFile(CutBytes, *CutPath);
		TestEqual(FString::Printf(TEXT("%s: samples listed"), Cut.Name), ReadPlayCheckMp4Samples(CutPath).Num(), Cut.ExpectedFrames);

		TArray<int32> Frames;
		for (int32 Frame = 0; Frame <= Cut.ExpectedFrames; ++Frame)
		{
			Frames.Add(Frame);
		}
		const FReadFrames Read = ReadFramesOnWorker(CutPath, Frames);
		if (!TestTrue(FString::Printf(TEXT("%s: the source opened (%s)"), Cut.Name, *Read.OpenError), Read.OpenError.IsEmpty()))
		{
			continue;
		}
		TestEqual(FString::Printf(TEXT("%s: frames the source lists"), Cut.Name), Read.FrameCount, Cut.ExpectedFrames);
		for (int32 Frame = 0; Frame < Cut.ExpectedFrames; ++Frame)
		{
			TestEqual(FString::Printf(TEXT("%s: frame %d is its own (%s)"), Cut.Name, Frame, *Read.Errors[Frame]), Read.Numbers[Frame], Frame);
		}
		TestEqual(FString::Printf(TEXT("%s: no frame is handed back past the last whole fragment"), Cut.Name), Read.Numbers.Last(), static_cast<int32>(INDEX_NONE));
		TestTrue(FString::Printf(TEXT("%s: and the error says how far the file reaches (%s)"), Cut.Name, *Read.Errors.Last()),
			Read.Errors.Last().Contains(FString::Printf(TEXT("0..%d"), Cut.ExpectedFrames - 1)));
	}

	// A file cut inside its first fragment holds no frame to read, and says so.
	const FString EmptyPath = Directory / TEXT("clip.partial.first.mp4");
	TArray<uint8> EmptyBytes(Bytes.GetData(), static_cast<int32>((Payloads[0] + Fragments[1]) / 2));
	FFileHelper::SaveArrayToFile(EmptyBytes, *EmptyPath);
	const FReadFrames Empty = ReadFramesOnWorker(EmptyPath, { 0 });
	TestTrue(FString::Printf(TEXT("a file cut in its first fragment is refused (%s)"), *Empty.OpenError), Empty.OpenError.Contains(TEXT("no whole fragment")));

	// The stills call on a cut recording with no manifest: every whole fragment's frames, no rows.
	FPlayCheckStills Service;
	FPlayCheckStillsRequest Request;
	Request.Run = Directory / TEXT("clip.partial.mid_mdat.mp4");
	Request.Selection.Every = 1;
	const TFuture<FPlayCheckStillsResult> Future = Service.ExtractStills(Request);
	if (WaitForResult(*this, Service, Future, TEXT("the stills call on the cut recording")))
	{
		const FPlayCheckStillsResult& Result = Future.Get();
		TestTrue(FString::Printf(TEXT("it succeeded (%s)"), *Result.Error), Result.Error.IsEmpty());
		TestEqual(TEXT("stills written from the cut recording"), Result.Stills.Num(), 2 * KeyframeInterval);
		TestTrue(TEXT("the result says no manifest describes it"), Result.Source.bNoManifest);
		TestEqual(TEXT("frames the result says the recording holds"), Result.Source.Mp4FrameCount, 2 * KeyframeInterval);
		for (const FPlayCheckStill& Still : Result.Stills)
		{
			TArray<FColor> Pixels;
			FIntPoint Size;
			TestTrue(FString::Printf(TEXT("still %d was written and shows frame %d"), Still.Mp4Frame, Still.Mp4Frame),
				LoadPng(Still.PngPath, Pixels, Size) && ReadFrameNumber(Pixels) == Still.Mp4Frame);
			TestTrue(FString::Printf(TEXT("still %d carries no row"), Still.Mp4Frame), Still.RowJson.IsEmpty() && Still.EngineFrame == -1);
		}
	}
	Service.Shutdown();
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}

// Frame numbers, times and a stride over a range each pick the frames they name, once, in order; a selection naming
// no frame of the recording is refused with what the recording holds.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsSelectionTest,
	"PlayCheck.Stills.Selection", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsSelectionTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	const FFakeFrameSource Source(90);
	const auto Resolve = [&Source](const FPlayCheckFrameSelection& Selection, FString& OutError, const int32 MaxFrames = FPlayCheckStills::MaxStillsPerCall)
	{
		TArray<int32> Frames;
		const bool bResolved = ResolvePlayCheckFrameSelection(Selection, Source, MaxFrames, Frames, OutError);
		return bResolved ? Frames : TArray<int32>();
	};
	FString Error;

	FPlayCheckFrameSelection ByNumber;
	ByNumber.Frames = { 17, 3, 89, 3, 0 };
	TestEqual(TEXT("frame numbers come back ascending, each once"), Resolve(ByNumber, Error), TArray<int32>({ 0, 3, 17, 89 }));

	FPlayCheckFrameSelection ByTime;
	// 1.0 s is where frame 30 starts; a hair before it, as a rounded reading is, still names it; 1.02 s is inside it;
	// 1.0333 s has passed on to frame 31; the last frame is shown until 3.0 s.
	ByTime.Times = { 1.0, 1.0 - 1.0e-9, 1.02, 31.0 / Fps + 1.0e-4, 0.0, 2.999 };
	TestEqual(TEXT("each time names the frame shown at it"), Resolve(ByTime, Error), TArray<int32>({ 0, 30, 31, 89 }));

	FPlayCheckFrameSelection Stride;
	Stride.Every = 10;
	TestEqual(TEXT("every 10th frame of the whole recording"), Resolve(Stride, Error), TArray<int32>({ 0, 10, 20, 30, 40, 50, 60, 70, 80 }));
	Stride.FromSeconds = 0.5;
	Stride.ToSeconds = 1.5;
	TestEqual(TEXT("every 10th frame from the frame shown at 0.5 s to the one shown at 1.5 s"), Resolve(Stride, Error), TArray<int32>({ 15, 25, 35, 45 }));
	Stride.ToSeconds = 100.0;
	Stride.Every = 40;
	TestEqual(TEXT("a range reaching past the end stops at the last frame"), Resolve(Stride, Error), TArray<int32>({ 15, 55 }));

	FPlayCheckFrameSelection Range;
	Range.FromSeconds = 2.9;
	TestEqual(TEXT("a range with no stride takes every frame of it"), Resolve(Range, Error), TArray<int32>({ 87, 88, 89 }));

	FPlayCheckFrameSelection Mixed;
	Mixed.Frames = { 5 };
	Mixed.Times = { 0.0 };
	Mixed.Every = 30;
	TestEqual(TEXT("the selections add up"), Resolve(Mixed, Error), TArray<int32>({ 0, 5, 30, 60 }));

	FPlayCheckFrameSelection BadNumber;
	BadNumber.Frames = { 4, 90 };
	TestTrue(TEXT("a frame number past the end selects nothing"), Resolve(BadNumber, Error).IsEmpty());
	TestTrue(FString::Printf(TEXT("and the error names it and the frames held (%s)"), *Error), Error.Contains(TEXT("no frame 90")) && Error.Contains(TEXT("0..89")));

	FPlayCheckFrameSelection BadTime;
	BadTime.Times = { 3.0 };
	TestTrue(TEXT("the time the last frame ends at names no frame"), Resolve(BadTime, Error).IsEmpty());
	TestTrue(FString::Printf(TEXT("and the error names the time and where the recording ends (%s)"), *Error), Error.Contains(TEXT("at 3 s")) && Error.Contains(TEXT("3.000 s")));

	FPlayCheckFrameSelection BadRange;
	BadRange.Every = 1;
	BadRange.FromSeconds = 5.0;
	TestTrue(TEXT("a range starting past the end selects nothing"), Resolve(BadRange, Error).IsEmpty());
	TestTrue(FString::Printf(TEXT("and the error says where the recording ends (%s)"), *Error), Error.Contains(TEXT("starts at 5 s")));

	TestTrue(TEXT("an empty selection selects nothing"), Resolve(FPlayCheckFrameSelection(), Error).IsEmpty());
	TestTrue(FString::Printf(TEXT("and the error says what to give (%s)"), *Error), Error.Contains(TEXT("no frame is selected")));

	FPlayCheckFrameSelection TooMany;
	TooMany.Every = 1;
	TestTrue(TEXT("more stills than one call takes are refused"), Resolve(TooMany, Error, 50).IsEmpty());
	TestTrue(FString::Printf(TEXT("and the error counts them (%s)"), *Error), Error.Contains(TEXT("90 stills")) && Error.Contains(TEXT("50")));

	FPlayCheckFrameSelection Unusable;
	Unusable.Frames = { 1, -2 };
	TestTrue(TEXT("a negative frame number is refused"), Resolve(Unusable, Error).IsEmpty() && Error.Contains(TEXT("no frame -2")));
	Unusable.Frames = { 1 };
	Unusable.Times = { FMath::Sqrt(-1.0) };
	TestTrue(TEXT("a time that is not a number is refused"), Resolve(Unusable, Error).IsEmpty());
	Unusable.Times = { -0.5 };
	TestTrue(TEXT("a negative time is refused"), Resolve(Unusable, Error).IsEmpty() && Error.Contains(TEXT("at -0.5 s")));
	Unusable.Times.Reset();
	Unusable.Every = 2;
	Unusable.FromSeconds = 2.0;
	Unusable.ToSeconds = 1.0;
	TestTrue(TEXT("a range that ends before it starts is refused"), Resolve(Unusable, Error).IsEmpty() && Error.Contains(TEXT("the range 2..1 s holds no frame")));
	return true;
}

// A sheet's tiles are spread evenly over its range with both ends among them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsSheetFramesTest,
	"PlayCheck.Stills.SheetFrames", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsSheetFramesTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	const FFakeFrameSource Source(100);
	TArray<int32> Frames;
	FString Error;

	TestTrue(TEXT("twelve tiles over the whole recording"), ChoosePlayCheckSheetFrames(Source, TOptional<double>(), TOptional<double>(), 12, Frames, Error));
	TestEqual(TEXT("tiles chosen"), Frames.Num(), 12);
	TestEqual(TEXT("the first tile is the first frame"), Frames[0], 0);
	TestEqual(TEXT("the last tile is the last frame"), Frames.Last(), 99);
	for (int32 Tile = 1; Tile < Frames.Num(); ++Tile)
	{
		const int32 Step = Frames[Tile] - Frames[Tile - 1];
		TestTrue(FString::Printf(TEXT("tile %d is 9 frames after tile %d, give or take one (%d)"), Tile, Tile - 1, Step), Step == 8 || Step == 9 || Step == 10);
	}

	TestTrue(TEXT("a range of five frames under a grid of twelve"), ChoosePlayCheckSheetFrames(Source, 1.0, 1.0 + 4.5 / Fps, 12, Frames, Error));
	TestEqual(TEXT("every frame of a short range is a tile"), Frames, TArray<int32>({ 30, 31, 32, 33, 34 }));

	TestTrue(TEXT("four tiles over frames 10..40"), ChoosePlayCheckSheetFrames(Source, 10.0 / Fps, 40.0 / Fps, 4, Frames, Error));
	TestEqual(TEXT("four tiles over frames 10..40 are evenly spaced"), Frames, TArray<int32>({ 10, 20, 30, 40 }));

	TestTrue(TEXT("one tile"), ChoosePlayCheckSheetFrames(Source, 2.0, TOptional<double>(), 1, Frames, Error));
	TestEqual(TEXT("one tile is the range's first frame"), Frames, TArray<int32>({ 60 }));

	TestFalse(TEXT("a range past the end holds no tile"), ChoosePlayCheckSheetFrames(Source, 50.0, TOptional<double>(), 12, Frames, Error));
	TestTrue(FString::Printf(TEXT("and the error says where the recording ends (%s)"), *Error), Error.Contains(TEXT("starts at 50 s")));
	TestFalse(TEXT("a range that ends before it starts holds no tile"), ChoosePlayCheckSheetFrames(Source, 3.0, 2.0, 12, Frames, Error));
	return true;
}

// A still carries the row its run recorded for its mp4 frame: the Realtime index line with the same mp4 frame, or the
// Fixed frame_timings[] row; the stills folder's index lists the same rows; and a run of several players reads one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsManifestJoinTest,
	"PlayCheck.Stills.ManifestJoin", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsManifestJoinTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	const FString Directory = MakeTestDirectory(TEXT("ManifestJoin"));
	const FString RunDirectory = Directory / TEXT("run");
	const FString SourceMp4 = Directory / TEXT("clip.mp4");
	if (!EncodeNumberedClip(*this, SourceMp4))
	{
		return false;
	}
	// A run of two players: player 1 Realtime with a row per frame, player 2 Realtime whose index stops ten frames short.
	IFileManager& Files = IFileManager::Get();
	for (const int32 Player : { 1, 2 })
	{
		const FString ClientDirectory = RunDirectory / FString::Printf(TEXT("client_%d"), Player);
		Files.MakeDirectory(*ClientDirectory, true);
		Files.Copy(*(ClientDirectory / TEXT("clip.mp4")), *SourceMp4);
		WriteRealtimeRun(ClientDirectory, Player, Player == 1 ? ClipFrameCount : ClipFrameCount - 10);
	}
	FFileHelper::SaveStringToFile(TEXT("{\"manifest_kind\":\"multi_client\",\"tag\":\"clip\",\"clients\":[{\"number\":1,\"directory\":\"client_1\"},{\"number\":2,\"directory\":\"client_2\"}]}"),
		*(RunDirectory / TEXT("manifest.json")));
	const FString FixedDirectory = Directory / TEXT("fixed");
	Files.MakeDirectory(*FixedDirectory, true);
	Files.Copy(*(FixedDirectory / TEXT("clip.mp4")), *SourceMp4);
	WriteRun(FixedDirectory, /*bRealtime=*/false, MakeRows(/*bWithMp4Frame=*/false));
	const FString FixedSparseDirectory = Directory / TEXT("fixed_sparse");
	Files.MakeDirectory(*FixedSparseDirectory, true);
	Files.Copy(*(FixedSparseDirectory / TEXT("clip.mp4")), *SourceMp4);
	WriteRun(FixedSparseDirectory, /*bRealtime=*/false, MakeRows(/*bWithMp4Frame=*/true, /*bWithUnfilmedRow=*/true));
	// The run's own PNG of mp4 frame 12 (Realtime) and of frame 21 (Fixed) is on disk; no other frame's is.
	FFileHelper::SaveStringToFile(TEXT("png"), *(RunDirectory / TEXT("client_1") / RunFrameName(2)));
	FFileHelper::SaveStringToFile(TEXT("png"), *(FixedDirectory / RunFrameName(21)));
	// Rows listed last frame first, with three that join no frame: one without mp4_frame, one repeating frame 5's, one
	// for a frame past the mp4's end.
	const FString FixedShuffledDirectory = Directory / TEXT("fixed_shuffled");
	Files.MakeDirectory(*FixedShuffledDirectory, true);
	Files.Copy(*(FixedShuffledDirectory / TEXT("clip.mp4")), *SourceMp4);
	{
		TArray<FString> Rows;
		for (int32 Frame = ClipFrameCount - 1; Frame >= 0; --Frame)
		{
			Rows.Add(MakeRow(Frame, Frame));
		}
		Rows.Add(TEXT("{\"file\":\"unnumbered.png\",\"engine_frame\":1}"));
		Rows.Add(TEXT("{\"file\":\"repeat.png\",\"mp4_frame\":5,\"engine_frame\":2}"));
		Rows.Add(TEXT("{\"file\":\"beyond.png\",\"mp4_frame\":99,\"engine_frame\":3}"));
		WriteRun(FixedShuffledDirectory, /*bRealtime=*/false, Rows);
	}

	FPlayCheckStills Service;
	const auto Extract = [this, &Service](const FPlayCheckStillsRequest& Request, const TCHAR* const What) -> FPlayCheckStillsResult
	{
		const TFuture<FPlayCheckStillsResult> Future = Service.ExtractStills(Request);
		return WaitForResult(*this, Service, Future, What) ? Future.Get() : FPlayCheckStillsResult();
	};
	const auto CheckStill = [this](const FPlayCheckStill& Still, const TCHAR* const What)
	{
		TArray<FColor> Pixels;
		FIntPoint Size;
		TestTrue(FString::Printf(TEXT("%s: the PNG of frame %d shows frame %d"), What, Still.Mp4Frame, Still.Mp4Frame),
			LoadPng(Still.PngPath, Pixels, Size) && Size == FIntPoint(Width, Height) && ReadFrameNumber(Pixels) == Still.Mp4Frame);
		TestEqual(FString::Printf(TEXT("%s: frame %d's time"), What, Still.Mp4Frame), Still.Mp4TimeSeconds, static_cast<double>(Still.Mp4Frame) / Fps, 1.0e-4);
		TestEqual(FString::Printf(TEXT("%s: frame %d carries its own row's engine frame"), What, Still.Mp4Frame), Still.EngineFrame, RowEngineFrame(Still.Mp4Frame));
		TestEqual(FString::Printf(TEXT("%s: frame %d carries its own row's world time"), What, Still.Mp4Frame), Still.WorldElapsedTime, RowWorldElapsed(Still.Mp4Frame), 1.0e-6);
		TestEqual(FString::Printf(TEXT("%s: frame %d carries its own row's tick"), What, Still.Mp4Frame), Still.WorldTickCounter, 300 + Still.Mp4Frame);
		TestEqual(FString::Printf(TEXT("%s: frame %d carries its own row's wall clock"), What, Still.Mp4Frame), Still.WallClockSeconds, 5000.0 + Still.Mp4Frame, 1.0e-6);
		TestTrue(FString::Printf(TEXT("%s: frame %d's row text holds the row (%s)"), What, Still.Mp4Frame, *Still.RowJson),
			Still.RowJson.Contains(FString::Printf(TEXT("\"engine_frame\":%lld"), RowEngineFrame(Still.Mp4Frame))));
	};

	// Realtime, player 1 of the run directory.
	const FPlayCheckStillsResult Realtime = Extract(MakeFramesRequest(RunDirectory, { 12, 3, 0, 39 }, 1), TEXT("the Realtime stills call"));
	TestTrue(FString::Printf(TEXT("Realtime: it succeeded (%s)"), *Realtime.Error), Realtime.Error.IsEmpty());
	TestEqual(TEXT("Realtime: rows come from the index"), Realtime.Source.RowSource, FString(TEXT("mp4_frames")));
	TestEqual(TEXT("Realtime: the player read"), Realtime.Source.Player, 1);
	TestEqual(TEXT("Realtime: the timing mode"), Realtime.Source.TimingMode, FString(TEXT("realtime")));
	TestFalse(TEXT("Realtime: a manifest describes it"), Realtime.Source.bNoManifest);
	TestEqual(TEXT("Realtime: the pixel format is named"), Realtime.Source.PixelFormat, FString(TEXT("h264_420")));
	TestTrue(FString::Printf(TEXT("Realtime: no note (%s)"), *Realtime.Source.Note), Realtime.Source.Note.IsEmpty());
	if (TestEqual(TEXT("Realtime: stills written"), Realtime.Stills.Num(), 4))
	{
		const int32 Expected[] = { 0, 3, 12, 39 };
		for (int32 Index = 0; Index < 4; ++Index)
		{
			TestEqual(TEXT("Realtime: stills ascend by frame"), Realtime.Stills[Index].Mp4Frame, Expected[Index]);
			CheckStill(Realtime.Stills[Index], TEXT("Realtime"));
		}
		TestEqual(TEXT("Realtime: a still's file is named for the run and its mp4 frame"), FPaths::GetCleanFilename(Realtime.Stills[1].PngPath),
			FString(TEXT("clip_20260102-030405_mp4_00003.png")));
		TestEqual(TEXT("Realtime: stills land in the player's stills folder"), FPaths::GetPath(Realtime.Stills[1].PngPath), RunDirectory / TEXT("client_1") / TEXT("stills"));
		TestEqual(TEXT("Realtime: frame 12 names the run's own still of it"), Realtime.Stills[2].RunFrameFile, RunFrameName(2));
		TestTrue(TEXT("Realtime: frame 3 has no still of the run's"), Realtime.Stills[1].RunFrameFile.IsEmpty());
		TestTrue(FString::Printf(TEXT("Realtime: frame 0's row names a still that is not on disk, so the result names none (%s)"), *Realtime.Stills[0].RunFrameFile),
			Realtime.Stills[0].RunFrameFile.IsEmpty() && Realtime.Stills[0].RowJson.Contains(RunFrameName(0)));
	}
	// A second call replaces the index.
	const FPlayCheckStillsResult Second = Extract(MakeFramesRequest(RunDirectory, { 5, 3 }, 1), TEXT("the second Realtime stills call"));
	TestTrue(FString::Printf(TEXT("Realtime: the second call succeeded (%s)"), *Second.Error), Second.Error.IsEmpty());
	const TSharedPtr<FJsonObject> Index = LoadJson(Realtime.IndexPath);
	const TArray<TSharedPtr<FJsonValue>>* IndexStills = nullptr;
	// The pointer is tested here too: static analysis does not see that TestTrue returns its condition.
	if (TestTrue(TEXT("Realtime: the index is JSON with stills"), Index.IsValid() && Index->TryGetArrayField(TEXT("stills"), IndexStills))
		&& IndexStills != nullptr)
	{
		TArray<int32> IndexFrames;
		for (const TSharedPtr<FJsonValue>& Entry : *IndexStills)
		{
			const TSharedPtr<FJsonObject> Still = Entry->AsObject();
			const int32 Frame = static_cast<int32>(Still->GetNumberField(TEXT("mp4_frame")));
			IndexFrames.Add(Frame);
			const TSharedPtr<FJsonObject>* Row = nullptr;
			TestTrue(FString::Printf(TEXT("Realtime: the index entry of frame %d holds that frame's row"), Frame),
				Still->TryGetObjectField(TEXT("row"), Row) && static_cast<int64>((*Row)->GetNumberField(TEXT("engine_frame"))) == RowEngineFrame(Frame)
				&& static_cast<int32>((*Row)->GetNumberField(TEXT("mp4_frame"))) == Frame);
			TestEqual(FString::Printf(TEXT("Realtime: the index entry of frame %d names its file"), Frame), Still->GetStringField(TEXT("file")),
				FString::Printf(TEXT("clip_20260102-030405_mp4_%05d.png"), Frame));
		}
		TestEqual(TEXT("Realtime: the index lists the last call's stills, ascending"), IndexFrames, TArray<int32>({ 3, 5 }));
		TestEqual(TEXT("Realtime: the index names the lossy pixel format"), Index->GetStringField(TEXT("pixel_format")), FString(TEXT("h264_420")));
		TestEqual(TEXT("Realtime: the index names the mp4"), Index->GetStringField(TEXT("mp4")), FString(TEXT("clip.mp4")));
	}

	// The run directory needs a player; one it did not film is refused with those it did.
	const FPlayCheckStillsResult NoPlayer = Extract(MakeFramesRequest(RunDirectory, { 0 }), TEXT("the call naming no player"));
	TestTrue(FString::Printf(TEXT("a run of two players read without naming one is refused, naming both (%s)"), *NoPlayer.Error), NoPlayer.Error.Contains(TEXT("players 1, 2")));
	const FPlayCheckStillsResult WrongPlayer = Extract(MakeFramesRequest(RunDirectory, { 0 }, 3), TEXT("the call naming player 3"));
	TestTrue(FString::Printf(TEXT("a player the run did not film is refused (%s)"), *WrongPlayer.Error), WrongPlayer.Error.Contains(TEXT("not player 3")));
	const FPlayCheckStillsResult WrongFolder = Extract(MakeFramesRequest(RunDirectory / TEXT("client_2"), { 0 }, 1), TEXT("the call naming another player's folder"));
	TestTrue(FString::Printf(TEXT("a folder of another player is refused (%s)"), *WrongFolder.Error), WrongFolder.Error.Contains(TEXT("player 2's recording, not player 1's")));

	// Player 2's index is ten lines short: its first thirty frames keep their rows, the rest have none, and a note says so.
	const FPlayCheckStillsResult Short = Extract(MakeFramesRequest(RunDirectory / TEXT("client_2"), { 29, 30 }), TEXT("the call on the short index"));
	TestTrue(FString::Printf(TEXT("short index: it succeeded (%s)"), *Short.Error), Short.Error.IsEmpty());
	TestEqual(TEXT("short index: the player comes from the manifest"), Short.Source.Player, 2);
	TestTrue(FString::Printf(TEXT("short index: the note counts the frames without a row (%s)"), *Short.Source.Note),
		Short.Source.Note.Contains(TEXT("10 of the mp4's 40 frames have no row")));
	if (TestEqual(TEXT("short index: stills written"), Short.Stills.Num(), 2))
	{
		CheckStill(Short.Stills[0], TEXT("short index"));
		TestTrue(TEXT("short index: a frame past the index carries no row"), Short.Stills[1].RowJson.IsEmpty() && Short.Stills[1].EngineFrame == -1);
	}

	// Fixed: the row is the frame_timings[] row at the mp4 frame's place.
	const FPlayCheckStillsResult Fixed = Extract(MakeFramesRequest(FixedDirectory, { 7, 21 }), TEXT("the Fixed stills call"));
	TestTrue(FString::Printf(TEXT("Fixed: it succeeded (%s)"), *Fixed.Error), Fixed.Error.IsEmpty());
	TestEqual(TEXT("Fixed: rows come from the manifest"), Fixed.Source.RowSource, FString(TEXT("frame_timings")));
	TestTrue(FString::Printf(TEXT("Fixed: rows without mp4_frame are joined in the order listed, and the note says so (%s)"), *Fixed.Source.Note),
		Fixed.Source.Note.Contains(TEXT("carry no mp4_frame, so they are joined to the mp4's frames in the order listed")));
	if (TestEqual(TEXT("Fixed: stills written"), Fixed.Stills.Num(), 2))
	{
		CheckStill(Fixed.Stills[0], TEXT("Fixed"));
		CheckStill(Fixed.Stills[1], TEXT("Fixed"));
		TestTrue(TEXT("Fixed: frame 7's own PNG is not on disk, so the result names none"), Fixed.Stills[0].RunFrameFile.IsEmpty());
		TestEqual(TEXT("Fixed: a still names the run's own frame of it"), Fixed.Stills[1].RunFrameFile, RunFrameName(21));
	}
	// A row whose frame never reached the mp4 does not shift the rows after it.
	const FPlayCheckStillsResult Sparse = Extract(MakeFramesRequest(FixedSparseDirectory, { 1, 2, 3 }), TEXT("the Fixed call past an unfilmed row"));
	TestTrue(FString::Printf(TEXT("Fixed with an unfilmed row: it succeeded (%s)"), *Sparse.Error), Sparse.Error.IsEmpty() && Sparse.Source.Note.IsEmpty());
	TestEqual(TEXT("Fixed with an unfilmed row: stills written"), Sparse.Stills.Num(), 3);
	for (const FPlayCheckStill& Still : Sparse.Stills)
	{
		CheckStill(Still, TEXT("Fixed with an unfilmed row"));
	}
	// Rows join by the mp4 frame each names, whatever order they are listed in.
	const FPlayCheckStillsResult Shuffled = Extract(MakeFramesRequest(FixedShuffledDirectory, { 0, 5, 17, 39 }), TEXT("the Fixed call on rows listed backwards"));
	TestTrue(FString::Printf(TEXT("rows listed backwards: it succeeded (%s)"), *Shuffled.Error), Shuffled.Error.IsEmpty());
	TestEqual(TEXT("rows listed backwards: stills written"), Shuffled.Stills.Num(), 4);
	for (const FPlayCheckStill& Still : Shuffled.Stills)
	{
		CheckStill(Still, TEXT("rows listed backwards"));
	}
	TestTrue(FString::Printf(TEXT("rows listed backwards: the note counts the rows that join no frame (%s)"), *Shuffled.Source.Note),
		Shuffled.Source.Note.Contains(TEXT("3 row(s) are left out")) && !Shuffled.Source.Note.Contains(TEXT("have no row")));

	// An mp4 named on its own beside a manifest that names it reads as the run does; a copy under another name has no rows.
	const FPlayCheckStillsResult Named = Extract(MakeFramesRequest(FixedDirectory / TEXT("clip.mp4"), { 4 }), TEXT("the call naming the run's mp4"));
	TestTrue(FString::Printf(TEXT("the run's mp4 named on its own keeps its rows (%s)"), *Named.Error),
		Named.Error.IsEmpty() && Named.Stills.Num() == 1 && Named.Stills[0].EngineFrame == RowEngineFrame(4));
	Files.Copy(*(FixedDirectory / TEXT("other.mp4")), *SourceMp4);
	const FPlayCheckStillsResult Other = Extract(MakeFramesRequest(FixedDirectory / TEXT("other.mp4"), { 4 }), TEXT("the call naming another mp4"));
	TestTrue(FString::Printf(TEXT("another mp4 in the folder gets none of the manifest's rows (%s)"), *Other.Error),
		Other.Error.IsEmpty() && Other.Stills.Num() == 1 && Other.Stills[0].RowJson.IsEmpty() && Other.Source.bNoManifest);
	TestEqual(TEXT("and its still is named for the mp4"), Other.Stills.IsEmpty() ? FString() : FPaths::GetCleanFilename(Other.Stills[0].PngPath), FString(TEXT("other_mp4_00004.png")));
	TestEqual(TEXT("with an index of its own"), FPaths::GetCleanFilename(Other.IndexPath), FString(TEXT("other_index.json")));
	const TSharedPtr<FJsonObject> RunIndex = LoadJson(Fixed.IndexPath);
	TestTrue(TEXT("which leaves the run's index naming the run's mp4"), RunIndex.IsValid() && RunIndex->GetStringField(TEXT("mp4")) == TEXT("clip.mp4"));

	// A frame the recording does not hold fails the call with what it holds, and writes nothing.
	const FPlayCheckStillsResult Beyond = Extract(MakeFramesRequest(FixedDirectory, { 40 }), TEXT("the call for a frame past the end"));
	TestTrue(FString::Printf(TEXT("a frame past the end fails the call (%s)"), *Beyond.Error), Beyond.Error.Contains(TEXT("no frame 40")) && Beyond.Stills.IsEmpty());

	// What a path can be refused for.
	const FPlayCheckStillsResult Missing = Extract(MakeFramesRequest(Directory / TEXT("absent"), { 0 }), TEXT("the call on a missing path"));
	TestTrue(FString::Printf(TEXT("a path that does not exist is refused (%s)"), *Missing.Error), Missing.Error.Contains(TEXT("does not exist")));
	const FPlayCheckStillsResult NotMp4 = Extract(MakeFramesRequest(FixedDirectory / TEXT("manifest.json"), { 0 }), TEXT("the call on a file that is no mp4"));
	TestTrue(FString::Printf(TEXT("a file that is no mp4 is refused (%s)"), *NotMp4.Error), NotMp4.Error.Contains(TEXT("not an .mp4")));
	const FString EmptyDirectory = Directory / TEXT("empty");
	Files.MakeDirectory(*EmptyDirectory, true);
	Files.Copy(*(EmptyDirectory / TEXT("a.partial.mp4")), *SourceMp4);
	const FPlayCheckStillsResult NoManifest = Extract(MakeFramesRequest(EmptyDirectory, { 0 }), TEXT("the call on a folder with no manifest"));
	TestTrue(FString::Printf(TEXT("a folder with no manifest is refused, though it holds an mp4 (%s)"), *NoManifest.Error),
		NoManifest.Error.Contains(TEXT("no manifest.json; name the .mp4")));

	Service.Shutdown();
	Files.DeleteDirectory(*Directory, false, true);
	return true;
}

// A contact sheet holds the frames it says it holds, in the grid it says, each tile at its place with its label.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsContactSheetTest,
	"PlayCheck.Stills.ContactSheet", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsContactSheetTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	const FString Directory = MakeTestDirectory(TEXT("ContactSheet"));
	if (!EncodeNumberedClip(*this, Directory / TEXT("clip.mp4")))
	{
		return false;
	}
	WriteRealtimeRun(Directory, 1, ClipFrameCount);

	FPlayCheckStills Service;
	const auto MakeSheet = [this, &Service](const FPlayCheckContactSheetRequest& Request, const TCHAR* const What) -> FPlayCheckContactSheetResult
	{
		const TFuture<FPlayCheckContactSheetResult> Future = Service.MakeContactSheet(Request);
		return WaitForResult(*this, Service, Future, What) ? Future.Get() : FPlayCheckContactSheetResult();
	};

	// 3 x 2 tiles over frames 6..36: every tile's pixels are its frame's, but for its label.
	FPlayCheckContactSheetRequest Request;
	Request.Run = Directory;
	Request.Columns = 3;
	Request.Rows = 2;
	Request.FromSeconds = 6.0 / Fps;
	Request.ToSeconds = 36.0 / Fps;
	const FPlayCheckContactSheetResult Labelled = MakeSheet(Request, TEXT("the sheet"));
	if (!TestTrue(FString::Printf(TEXT("the sheet was made (%s)"), *Labelled.Error), Labelled.Error.IsEmpty()))
	{
		Service.Shutdown();
		return false;
	}
	// A 320x180 frame fills the 480x270 box a tile is fitted into.
	const FIntPoint TileSize(480, 270);
	TestEqual(TEXT("tile size"), Labelled.TileSize, TileSize);
	TestEqual(TEXT("sheet size"), Labelled.Size, FIntPoint(3 * TileSize.X, 2 * TileSize.Y));
	TestEqual(TEXT("columns"), Labelled.Columns, 3);
	TestEqual(TEXT("rows"), Labelled.Rows, 2);
	TestEqual(TEXT("the sheet's file is named for its frames and grid"), FPaths::GetCleanFilename(Labelled.PngPath), FString(TEXT("clip_20260102-030405_mp4_sheet_00006-00036_3x2.png")));
	TArray<FColor> SheetPixels;
	FIntPoint SheetSize;
	if (TestTrue(TEXT("the sheet PNG reads back at the size reported"), LoadPng(Labelled.PngPath, SheetPixels, SheetSize) && SheetSize == Labelled.Size)
		&& TestEqual(TEXT("tiles"), Labelled.Tiles.Num(), 6))
	{
		const int32 Expected[] = { 6, 12, 18, 24, 30, 36 };
		for (int32 Tile = 0; Tile < 6; ++Tile)
		{
			const FIntPoint Origin((Tile % 3) * TileSize.X, (Tile / 3) * TileSize.Y);
			TestEqual(FString::Printf(TEXT("tile %d's frame"), Tile), Labelled.Tiles[Tile].Mp4Frame, Expected[Tile]);
			TestEqual(FString::Printf(TEXT("tile %d's pixels, at column %d row %d, are its frame's"), Tile, Tile % 3, Tile / 3),
				ReadFrameNumber(SheetPixels, SheetSize.X, Origin.X, Origin.Y, TileSize.X, TileSize.Y), Expected[Tile]);
			TestEqual(FString::Printf(TEXT("tile %d carries its frame's row"), Tile), Labelled.Tiles[Tile].EngineFrame, RowEngineFrame(Expected[Tile]));
			TestTrue(FString::Printf(TEXT("tile %d names no PNG of its own"), Tile), Labelled.Tiles[Tile].PngPath.IsEmpty());

			// A numbered frame is one grey along each row of pixels, so a label is where a pixel differs from the one at
			// the tile's right in its row: the top left of the tile.
			int32 ChangedInLabel = 0;
			int32 ChangedElsewhere = 0;
			for (int32 Row = 0; Row < TileSize.Y; ++Row)
			{
				const int32 RowStart = (Origin.Y + Row) * SheetSize.X + Origin.X;
				for (int32 Column = 0; Column < TileSize.X; ++Column)
				{
					const bool bChanged = FMath::Abs(SheetPixels[RowStart + Column].G - SheetPixels[RowStart + TileSize.X * 3 / 4].G) > 40;
					// Two lines of text at scale 3 end within 72 rows; a line of 13 characters within 270 columns.
					(Row < 72 && Column < 270 ? ChangedInLabel : ChangedElsewhere) += bChanged ? 1 : 0;
				}
			}
			TestTrue(FString::Printf(TEXT("tile %d has a label drawn at its top left (%d pixels changed)"), Tile, ChangedInLabel), ChangedInLabel > 100);
			TestEqual(FString::Printf(TEXT("tile %d is untouched outside its label"), Tile), ChangedElsewhere, 0);
		}
	}

	// The index lists the sheet with its tiles' rows.
	const TSharedPtr<FJsonObject> Index = LoadJson(Labelled.IndexPath);
	const TArray<TSharedPtr<FJsonValue>>* Sheets = nullptr;
	// The pointer is tested here too: static analysis does not see that TestTrue returns its condition.
	if (TestTrue(TEXT("the index lists its sheets"), Index.IsValid() && Index->TryGetArrayField(TEXT("contact_sheets"), Sheets))
		&& Sheets != nullptr && TestEqual(TEXT("sheets in the index"), Sheets->Num(), 1))
	{
		const TSharedPtr<FJsonObject> SheetEntry = (*Sheets)[0]->AsObject();
		const TArray<TSharedPtr<FJsonValue>>* Tiles = nullptr;
		TestEqual(TEXT("the index names the sheet's file"), SheetEntry->GetStringField(TEXT("file")), FPaths::GetCleanFilename(Labelled.PngPath));
		if (TestTrue(TEXT("the sheet is in the index with its tiles"), SheetEntry->TryGetArrayField(TEXT("tiles"), Tiles)) && TestEqual(TEXT("tiles in the index"), Tiles->Num(), 6))
		{
			const TSharedPtr<FJsonObject> Third = (*Tiles)[2]->AsObject();
			TestEqual(TEXT("the index's third tile is frame 18"), static_cast<int32>(Third->GetNumberField(TEXT("mp4_frame"))), 18);
			TestEqual(TEXT("with frame 18's row"), static_cast<int64>(Third->GetObjectField(TEXT("row"))->GetNumberField(TEXT("engine_frame"))), RowEngineFrame(18));
		}
	}

	// A time read off a tile's label, three decimals, names that tile's frame.
	FPlayCheckStillsRequest ByLabel;
	ByLabel.Run = Directory;
	TArray<int32> TileFrames;
	for (const FPlayCheckStill& Tile : Labelled.Tiles)
	{
		ByLabel.Selection.Times.Add(FCString::Atod(*FString::Printf(TEXT("%.3f"), Tile.Mp4TimeSeconds)));
		TileFrames.Add(Tile.Mp4Frame);
	}
	const TFuture<FPlayCheckStillsResult> ByLabelFuture = Service.ExtractStills(ByLabel);
	if (WaitForResult(*this, Service, ByLabelFuture, TEXT("the stills call by label times")))
	{
		TArray<int32> StillFrames;
		for (const FPlayCheckStill& Still : ByLabelFuture.Get().Stills)
		{
			StillFrames.Add(Still.Mp4Frame);
		}
		TestTrue(FString::Printf(TEXT("the stills call by label times succeeded (%s)"), *ByLabelFuture.Get().Error), ByLabelFuture.Get().Error.IsEmpty());
		TestEqual(TEXT("the times on a sheet's labels name the sheet's frames"), StillFrames, TileFrames);
	}

	// A grid larger than the range draws only the rows it fills.
	FPlayCheckContactSheetRequest Small;
	Small.Run = Directory;
	Small.Columns = 4;
	Small.Rows = 3;
	Small.FromSeconds = 0.0;
	Small.ToSeconds = 4.5 / Fps;
	const FPlayCheckContactSheetResult Short = MakeSheet(Small, TEXT("the sheet of five frames"));
	TestTrue(FString::Printf(TEXT("the sheet of five frames was made (%s)"), *Short.Error), Short.Error.IsEmpty());
	TestEqual(TEXT("five frames fill two rows of four"), Short.Rows, 2);
	TestEqual(TEXT("and the sheet is two rows high"), Short.Size, FIntPoint(4 * TileSize.X, 2 * TileSize.Y));
	TestEqual(TEXT("with one tile per frame"), Short.Tiles.Num(), 5);

	Service.Shutdown();
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}

// A grid out of range fails its call, a call past the most that may wait is refused at once, and a service shut down
// completes what waits and refuses what follows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsServiceTest,
	"PlayCheck.Stills.Service", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsServiceTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	const FString Directory = MakeTestDirectory(TEXT("Service"));
	FPlayCheckStills Service;

	FPlayCheckContactSheetRequest BadGrid;
	BadGrid.Run = Directory;
	BadGrid.Rows = 0;
	const TFuture<FPlayCheckContactSheetResult> NoRows = Service.MakeContactSheet(BadGrid);
	BadGrid.Rows = FPlayCheckStills::MaxGridSide + 1;
	const TFuture<FPlayCheckContactSheetResult> TooManyRows = Service.MakeContactSheet(BadGrid);
	if (WaitForResult(*this, Service, TooManyRows, TEXT("the sheet calls with a grid out of range")))
	{
		TestTrue(TEXT("a sheet with no rows fails with the reason"), NoRows.IsReady() && NoRows.Get().Error.Contains(TEXT("4x0 grid")));
		TestTrue(TEXT("a sheet with too many rows fails with the reason"), TooManyRows.Get().Error.Contains(TEXT("4x17 grid")));
	}
	TestEqual(TEXT("and nothing waits"), Service.GetPendingCount(), 0);

	// Calls on a folder holding nothing fail on the worker, each with its own future, and no more than MaxPending wait.
	TArray<TFuture<FPlayCheckStillsResult>> Futures;
	for (int32 Call = 0; Call < FPlayCheckStills::MaxPending + 1; ++Call)
	{
		Futures.Add(Service.ExtractStills(MakeFramesRequest(Directory, { 0 })));
	}
	TestTrue(TEXT("the call past the most that may wait is refused at once"), Futures.Last().IsReady() && Futures.Last().Get().Error.Contains(TEXT("already waiting")));
	Service.Shutdown();
	for (int32 Call = 0; Call < FPlayCheckStills::MaxPending; ++Call)
	{
		TestTrue(FString::Printf(TEXT("call %d has its result once the service is shut down"), Call), Futures[Call].IsReady());
		if (Futures[Call].IsReady())
		{
			const FString& Error = Futures[Call].Get().Error;
			TestTrue(FString::Printf(TEXT("call %d failed for the folder or the shutdown (%s)"), Call, *Error),
				Error.Contains(TEXT("no manifest.json; name the .mp4")) || Error.Contains(TEXT("shutting down")));
		}
	}
	TestEqual(TEXT("nothing waits after the shutdown"), Service.GetPendingCount(), 0);
	const TFuture<FPlayCheckStillsResult> Late = Service.ExtractStills(MakeFramesRequest(Directory, { 0 }));
	TestTrue(TEXT("a request after the shutdown is refused at once"), Late.IsReady() && Late.Get().Error.Contains(TEXT("shutting down")));

	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}

// A run that kept no frame PNG gets them back from its mp4 when it is postprocessed: each frame under the name its row
// carries, showing its own mp4 frame, with sheets and an overview cut from them, and the mp4 as filmed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsPostprocessFromMp4Test,
	"PlayCheck.Stills.PostprocessWritesFramesFromMp4", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsPostprocessFromMp4Test::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	const FString Directory = MakeTestDirectory(TEXT("PostprocessFromMp4"));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString RunDirectory = Directory / TEXT("run");
	if (!TestTrue(TEXT("the run was written"), WriteRunWithoutFramePngs(*this, RunDirectory, /*bRealtime=*/false, TEXT("none"))))
	{
		return false;
	}
	TArray<uint8> Mp4Before;
	FFileHelper::LoadFileToArray(Mp4Before, *(RunDirectory / TEXT("clip.mp4")));

	FPlayCheckBurstManager& Manager = FPlayCheckModule::Get();
	if (!Manager.IsIdle())
	{
		AddError(TEXT("a capture is in flight -- run this with no capture running"));
		return false;
	}
	// Compose re-encodes frame PNGs, so it refuses the run as filmed and names what gives it its frames.
	const FString ReelPath = Directory / TEXT("reel.mp4");
	AddExpectedErrorPlain(TEXT("FPlayCheckBurstManager::Compose: refused"), EAutomationExpectedErrorFlags::Contains, 1);
	const FPlayCheckComposeResult Refused = Manager.Compose({ RunDirectory, RunDirectory }, TEXT("reel"), ReelPath);
	TestTrue(FString::Printf(TEXT("compose refuses a run with no frame PNG and says what writes them (%s)"), *Refused.FailureReason),
		!Refused.bSuccess && Refused.FailureReason.Contains(TEXT("stills=none")) && Refused.FailureReason.Contains(TEXT("Postprocess")));

	FPlayCheckBurstResult Result;
	if (!RunPostprocess(*this, RunDirectory, Result))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("the backfill succeeded (%s)"), *Result.FailureReason), Result.bSuccess);
	TestEqual(TEXT("frames the backfill reports"), Result.FrameCount, ClipFrameCount);
	TestEqual(TEXT("the mp4 is republished as filmed"), Result.Mp4Status, FString(TEXT("ok")));
	TArray<uint8> Mp4After;
	FFileHelper::LoadFileToArray(Mp4After, *(RunDirectory / TEXT("clip.mp4")));
	TestTrue(TEXT("the mp4 is the file that was filmed, byte for byte"), !Mp4Before.IsEmpty() && Mp4After == Mp4Before);

	for (int32 Frame = 0; Frame < ClipFrameCount; ++Frame)
	{
		TArray<FColor> Pixels;
		FIntPoint Size;
		TestTrue(FString::Printf(TEXT("%s was written and shows mp4 frame %d"), *RunFrameName(Frame), Frame),
			LoadPng(RunDirectory / RunFrameName(Frame), Pixels, Size) && Size == FIntPoint(Width, Height) && ReadFrameNumber(Pixels) == Frame);
	}
	// The default grid is 4 x 3: 40 frames fill three sheets and start a fourth.
	TestEqual(TEXT("contact sheets composed from the frames"), Result.ContactSheetPaths.Num(), 4);
	for (const FString& SheetPath : Result.ContactSheetPaths)
	{
		TestTrue(FString::Printf(TEXT("%s is on disk"), *SheetPath), IFileManager::Get().FileExists(*SheetPath));
	}
	TestTrue(TEXT("the overview is on disk"), !Result.OverviewSheetPath.IsEmpty() && IFileManager::Get().FileExists(*Result.OverviewSheetPath));

	const TSharedPtr<FJsonObject> Manifest = LoadJson(RunDirectory / TEXT("manifest.json"));
	const TArray<TSharedPtr<FJsonValue>>* Frames = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	// The pointers are tested here too: static analysis does not see that TestTrue returns its condition.
	if (TestTrue(TEXT("the manifest reads back with frames and rows"), Manifest.IsValid() && Manifest->TryGetArrayField(TEXT("frames"), Frames)
		&& Manifest->TryGetArrayField(TEXT("frame_timings"), Rows))
		&& Frames != nullptr && Rows != nullptr)
	{
		TestEqual(TEXT("frames[] lists every frame written"), Frames->Num(), ClipFrameCount);
		TestEqual(TEXT("frames[] names them as the rows do"), Frames->Num() > 7 ? (*Frames)[7]->AsString() : FString(), RunFrameName(7));
		TestEqual(TEXT("stills is republished as filmed"), Manifest->GetStringField(TEXT("stills")), FString(TEXT("none")));
		TestEqual(TEXT("stills_pixels says the frames were decoded from the mp4"), Manifest->GetStringField(TEXT("stills_pixels")), FString(TEXT("mp4")));
		TestEqual(TEXT("the mp4 keeps its codec"), Manifest->GetStringField(TEXT("mp4_codec_used")), FString(TEXT("h264_mf")));
		double FilmedInterval = 0.0;
		TestTrue(TEXT("and the keyframe interval it was filmed with"), Manifest->TryGetNumberField(TEXT("mp4_keyframe_interval_frames"), FilmedInterval) && FilmedInterval == 10.0);
		if (TestEqual(TEXT("frame_timings[] keeps every row"), Rows->Num(), ClipFrameCount))
		{
			const TSharedPtr<FJsonObject> Row = (*Rows)[23]->AsObject();
			TestEqual(TEXT("row 23 is frame 23's"), Row->GetStringField(TEXT("file")), RunFrameName(23));
			TestEqual(TEXT("row 23 keeps its mp4 frame"), static_cast<int32>(Row->GetNumberField(TEXT("mp4_frame"))), 23);
			TestEqual(TEXT("row 23 keeps its engine frame"), static_cast<int64>(Row->GetNumberField(TEXT("engine_frame"))), RowEngineFrame(23));
		}
	}

	const FPlayCheckComposeResult Reel = Manager.Compose({ RunDirectory, RunDirectory }, TEXT("reel"), ReelPath);
	TestTrue(FString::Printf(TEXT("compose takes the run once its frames are back (%s)"), *Reel.FailureReason), Reel.bSuccess && Reel.FrameCount == 2 * ClipFrameCount);

	// A second backfill finds the frames on disk, and still keeps the mp4 they came from: encoding them again would
	// replace the footage as filmed with a copy of a copy.
	FPlayCheckBurstResult SecondResult;
	if (RunPostprocess(*this, RunDirectory, SecondResult))
	{
		TestTrue(FString::Printf(TEXT("the second backfill succeeded (%s)"), *SecondResult.FailureReason), SecondResult.bSuccess && SecondResult.FrameCount == ClipFrameCount);
		const TSharedPtr<FJsonObject> SecondManifest = LoadJson(RunDirectory / TEXT("manifest.json"));
		TestTrue(TEXT("and still says its frames came from the mp4"), SecondManifest.IsValid() && SecondManifest->GetStringField(TEXT("stills_pixels")) == TEXT("mp4"));
		TArray<uint8> Mp4AfterSecond;
		FFileHelper::LoadFileToArray(Mp4AfterSecond, *(RunDirectory / TEXT("clip.mp4")));
		TestTrue(TEXT("and the mp4 is still the file that was filmed, byte for byte"), Mp4AfterSecond == Mp4Before);
	}

	// Without the mp4 there is nothing to write the frames from, and the refusal says so.
	AddExpectedMessagePlain(TEXT("Postprocess: refused"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FString NoMp4Directory = Directory / TEXT("no_mp4");
	TestTrue(TEXT("the run without its mp4 was written"), WriteRunWithoutFramePngs(*this, NoMp4Directory, /*bRealtime=*/false, TEXT("none"), /*bWithMp4=*/false));
	FString Error;
	const uint64 RefusedToken = Manager.Postprocess(NoMp4Directory, FPlayCheckBurstOptions(), Error);
	TestEqual(TEXT("a run with neither frame PNGs nor its mp4 is refused"), RefusedToken, uint64(0));
	TestTrue(FString::Printf(TEXT("and the refusal names what is missing (%s)"), *Error),
		Error.Contains(TEXT("keeps no PNG of 40 of its 40 frames")) && Error.Contains(TEXT("clip.mp4")) && Error.Contains(TEXT("is missing")));
	TestTrue(TEXT("the manager is idle after the refusal"), Manager.IsIdle());
	return true;
}

// A Realtime run filmed with stills sheets keeps a row for every sampled mp4 frame and no PNG: a backfill writes row k's
// PNG from the mp4 frame the row names, not from mp4 frame k, and leaves the mp4 and its frame index as filmed. Filmed
// with stills none it has no row, and the refusal says what reads it instead.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsPostprocessRealtimeTest,
	"PlayCheck.Stills.PostprocessRealtimeRunWithoutStills", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsPostprocessRealtimeTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	FPlayCheckBurstManager& Manager = FPlayCheckModule::Get();
	if (!Manager.IsIdle())
	{
		AddError(TEXT("a capture is in flight -- run this with no capture running"));
		return false;
	}
	const FString Directory = MakeTestDirectory(TEXT("PostprocessRealtime"));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString RunDirectory = Directory / TEXT("sheets");
	if (!TestTrue(TEXT("the run was written"), WriteRunWithoutFramePngs(*this, RunDirectory, /*bRealtime=*/true, TEXT("sheets"))))
	{
		return false;
	}
	TArray<uint8> Mp4Before;
	TArray<uint8> IndexBefore;
	FFileHelper::LoadFileToArray(Mp4Before, *(RunDirectory / TEXT("clip.mp4")));
	FFileHelper::LoadFileToArray(IndexBefore, *(RunDirectory / TEXT("mp4_frames.jsonl")));

	FPlayCheckBurstResult Result;
	if (!RunPostprocess(*this, RunDirectory, Result))
	{
		return false;
	}
	const int32 StillCount = (ClipFrameCount + SheetsStride - 1) / SheetsStride;
	TestTrue(FString::Printf(TEXT("the backfill succeeded (%s)"), *Result.FailureReason), Result.bSuccess);
	TestEqual(TEXT("frames the backfill reports"), Result.FrameCount, StillCount);
	for (int32 Still = 0; Still < StillCount; ++Still)
	{
		TArray<FColor> Pixels;
		FIntPoint Size;
		TestTrue(FString::Printf(TEXT("%s was written and shows mp4 frame %d"), *RunFrameName(Still), Still * SheetsStride),
			LoadPng(RunDirectory / RunFrameName(Still), Pixels, Size) && Size == FIntPoint(Width, Height) && ReadFrameNumber(Pixels) == Still * SheetsStride);
	}
	TestFalse(TEXT("no PNG is written past the rows"), IFileManager::Get().FileExists(*(RunDirectory / RunFrameName(StillCount))));
	TestTrue(TEXT("one contact sheet holds them all"), Result.ContactSheetPaths.Num() == 1 && IFileManager::Get().FileExists(*Result.ContactSheetPaths[0]));

	TArray<uint8> Mp4After;
	TArray<uint8> IndexAfter;
	FFileHelper::LoadFileToArray(Mp4After, *(RunDirectory / TEXT("clip.mp4")));
	FFileHelper::LoadFileToArray(IndexAfter, *(RunDirectory / TEXT("mp4_frames.jsonl")));
	TestTrue(TEXT("the mp4 is the file that was filmed, byte for byte"), !Mp4Before.IsEmpty() && Mp4After == Mp4Before);
	TestTrue(TEXT("mp4_frames.jsonl is the file that was filmed, byte for byte"), !IndexBefore.IsEmpty() && IndexAfter == IndexBefore);

	const TSharedPtr<FJsonObject> Manifest = LoadJson(RunDirectory / TEXT("manifest.json"));
	const TArray<TSharedPtr<FJsonValue>>* Frames = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	// The pointers are tested here too: static analysis does not see that TestTrue returns its condition.
	if (TestTrue(TEXT("the manifest reads back with frames and rows"), Manifest.IsValid() && Manifest->TryGetArrayField(TEXT("frames"), Frames)
		&& Manifest->TryGetArrayField(TEXT("frame_timings"), Rows))
		&& Frames != nullptr && Rows != nullptr)
	{
		TestEqual(TEXT("frames[] lists every frame written"), Frames->Num(), StillCount);
		TestEqual(TEXT("timing_mode is republished"), Manifest->GetStringField(TEXT("timing_mode")), FString(TEXT("realtime")));
		TestEqual(TEXT("stills is republished as filmed"), Manifest->GetStringField(TEXT("stills")), FString(TEXT("sheets")));
		TestEqual(TEXT("stills_pixels says the frames were decoded from the mp4"), Manifest->GetStringField(TEXT("stills_pixels")), FString(TEXT("mp4")));
		TestEqual(TEXT("the frame index is still named"), Manifest->GetStringField(TEXT("mp4_frames_path")), FString(TEXT("mp4_frames.jsonl")));
		if (TestEqual(TEXT("frame_timings[] keeps every row"), Rows->Num(), StillCount))
		{
			const TSharedPtr<FJsonObject> Row = (*Rows)[3]->AsObject();
			TestEqual(TEXT("row 3 is still 3's"), Row->GetStringField(TEXT("file")), RunFrameName(3));
			TestEqual(TEXT("row 3 keeps its mp4 frame"), static_cast<int32>(Row->GetNumberField(TEXT("mp4_frame"))), 3 * SheetsStride);
			TestEqual(TEXT("row 3 keeps its engine frame"), static_cast<int64>(Row->GetNumberField(TEXT("engine_frame"))), RowEngineFrame(3 * SheetsStride));
		}
	}

	AddExpectedMessagePlain(TEXT("Postprocess: refused"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FString NoneDirectory = Directory / TEXT("none");
	TestTrue(TEXT("the run filmed with stills none was written"), WriteRunWithoutFramePngs(*this, NoneDirectory, /*bRealtime=*/true, TEXT("none")));
	FString Error;
	TestEqual(TEXT("a run with no row to compose from is refused"), Manager.Postprocess(NoneDirectory, FPlayCheckBurstOptions(), Error), uint64(0));
	TestTrue(FString::Printf(TEXT("and the refusal names the setting and what reads the mp4 (%s)"), *Error),
		Error.Contains(TEXT("stills=none")) && Error.Contains(TEXT("MakeContactSheet")));
	TestTrue(TEXT("the manager is idle after the refusal"), Manager.IsIdle());
	return true;
}

// The frames of an mp4's last fragment are reached without decoding the file from its start a second time, though
// Media Foundation takes no seek to that fragment when the file's index ends before it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsFrameSourceLastFragmentTest,
	"PlayCheck.Stills.FrameSource.LastFragmentNeedsNoRestart", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsFrameSourceLastFragmentTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	const FString Directory = MakeTestDirectory(TEXT("LastFragment"));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Mp4Path = Directory / TEXT("clip.mp4");
	// Five fragments of ten frames: the last starts at 40/30 s, which no whole millisecond is.
	FClipSpec Spec;
	Spec.FrameCount = 50;
	if (!EncodeClip(*this, Mp4Path, Spec))
	{
		return false;
	}

	struct FCase
	{
		const TCHAR* Name;
		TArray<int32> Frames;
		// With the last fragment's start refused: from the keyframe before each read.
		int32 MostDecoded;
	};
	const FCase Cases[] =
	{
		{ TEXT("the first frame then the last"), { 0, 49 }, 1 + 20 },
		{ TEXT("the last frame alone"), { 49 }, 20 },
		{ TEXT("the fragment before the last, then the last"), { 35, 45 }, 6 + 16 },
		{ TEXT("forward through the last fragment, then back in it"), { 45, 47, 49, 41 }, 16 + 2 + 2 + 12 },
		{ TEXT("every 7th frame"), { 0, 7, 14, 21, 28, 35, 42, 49 }, 50 },
	};
	int32 SeeksRefused = 0;
	for (const FCase& Case : Cases)
	{
		const FReadFrames Read = ReadFramesOnWorker(Mp4Path, Case.Frames);
		if (!TestTrue(FString::Printf(TEXT("%s: the source opened (%s)"), Case.Name, *Read.OpenError), Read.OpenError.IsEmpty()))
		{
			continue;
		}
		for (int32 ReadIndex = 0; ReadIndex < Case.Frames.Num(); ++ReadIndex)
		{
			TestEqual(FString::Printf(TEXT("%s: read %d is frame %d (%s)"), Case.Name, ReadIndex, Case.Frames[ReadIndex], *Read.Errors[ReadIndex]),
				Read.Numbers[ReadIndex], Case.Frames[ReadIndex]);
		}
		TestEqual(FString::Printf(TEXT("%s: times the file was decoded from its start again"), Case.Name), Read.Stats.Restarts, 0);
		TestTrue(FString::Printf(TEXT("%s: %d frames decoded, at most %d"), Case.Name, Read.Stats.FramesDecoded, Case.MostDecoded),
			Read.Stats.FramesDecoded <= Case.MostDecoded);
		AddInfo(FString::Printf(TEXT("%s: %d decoded, %d seeks of which %d refused, %d restarts"), Case.Name, Read.Stats.FramesDecoded, Read.Stats.Seeks,
			Read.Stats.SeeksRefused, Read.Stats.Restarts));
		SeeksRefused += Read.Stats.SeeksRefused;
	}
	if (SeeksRefused == 0)
	{
		AddWarning(TEXT("Media Foundation took every seek to the last fragment on this machine: the refused-seek path was not checked"));
	}
	return true;
}

// A clip of an odd size with frames of uneven length hands back the size that was filmed, each frame its own, at the
// times it was written with. One whose first frame is not at 0 is refused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsFrameSourceOddClipTest,
	"PlayCheck.Stills.FrameSource.OddSizeAndUnevenTimes", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsFrameSourceOddClipTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	const FString Directory = MakeTestDirectory(TEXT("OddClip"));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Mp4Path = Directory / TEXT("clip.mp4");
	FClipSpec Spec;
	Spec.Size = FIntPoint(321, 181);
	Spec.bUnevenTimes = true;
	if (!EncodeClip(*this, Mp4Path, Spec))
	{
		return false;
	}

	const TArray<int32> Scrambled = { 0, 39, 5, 23, 22, 38, 10, 30, 29 };
	const FReadFrames Read = ReadFramesOnWorker(Mp4Path, Scrambled, Spec.Size);
	if (!TestTrue(FString::Printf(TEXT("the source opened (%s)"), *Read.OpenError), Read.OpenError.IsEmpty()))
	{
		return false;
	}
	TestEqual(TEXT("frames listed"), Read.FrameCount, Spec.FrameCount);
	TestEqual(TEXT("a frame is the size that was filmed, the encoder's padding cut away"), Read.FrameSize, Spec.Size);
	for (int32 ReadIndex = 0; ReadIndex < Scrambled.Num(); ++ReadIndex)
	{
		TestEqual(FString::Printf(TEXT("read %d is frame %d (%s)"), ReadIndex, Scrambled[ReadIndex], *Read.Errors[ReadIndex]), Read.Numbers[ReadIndex], Scrambled[ReadIndex]);
	}
	TestEqual(TEXT("times the file was decoded from its start again"), Read.Stats.Restarts, 0);
	if (Read.FrameTimes.Num() == Spec.FrameCount)
	{
		for (int32 Frame = 0; Frame < Spec.FrameCount; ++Frame)
		{
			const double Expected = static_cast<double>(GetClipFrameTimeHns(Spec, Frame)) / 1.0e7;
			TestTrue(FString::Printf(TEXT("frame %d starts at %.4f s (%.4f)"), Frame, Expected, Read.FrameTimes[Frame]),
				FMath::Abs(Read.FrameTimes[Frame] - Expected) < 1.0e-4);
		}
	}

	const FReadFrames Padded = ReadFramesOnWorker(Mp4Path, { 17 });
	TestEqual(TEXT("with no picture size given, a frame is the mp4's own padded size"), Padded.FrameSize, FIntPoint(322, 182));
	TestEqual(TEXT("and still its own frame"), Padded.Numbers.IsEmpty() ? static_cast<int32>(INDEX_NONE) : Padded.Numbers[0], 17);
	const FReadFrames Other = ReadFramesOnWorker(Mp4Path, { 17 }, FIntPoint(300, 181));
	TestEqual(TEXT("a picture size the mp4 is not the padding of is not cut to"), Other.FrameSize, FIntPoint(322, 182));

	// Written from 0.5 s on: its index, or its first fragment, is timed from there.
	const FString LatePath = Directory / TEXT("late.mp4");
	FClipSpec LateSpec;
	LateSpec.FirstTimeHns = 5000000;
	if (!EncodeClip(*this, LatePath, LateSpec))
	{
		return false;
	}
	const FReadFrames Late = ReadFramesOnWorker(LatePath, Scrambled);
	TestTrue(FString::Printf(TEXT("starting at 0.5 s: refused when opened (%s)"), *Late.OpenError), Late.OpenError.Contains(TEXT("a recording timed from 0")));
	return true;
}

// A file that is no recording is refused with a reason, whatever it holds: a fragment that lists more frames than the
// file has bytes, nothing at all, a recording's first bytes, text, or an index that times a fragment apart from where
// its fragments place it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsFrameSourceRefusalsTest,
	"PlayCheck.Stills.FrameSource.RefusesWhatIsNoRecording", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsFrameSourceRefusalsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	const FString Directory = MakeTestDirectory(TEXT("Refusals"));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };

	// moof { traf { trun: no per-sample field, SampleCount samples } ... }: a few bytes that name any number of frames.
	const auto MakeFragment = [](const TArray<uint32>& SampleCounts)
	{
		const uint8 RunBytes = static_cast<uint8>(16 * SampleCounts.Num());
		TArray<uint8> Bytes = { 0, 0, 0, static_cast<uint8>(16 + RunBytes), 'm', 'o', 'o', 'f', 0, 0, 0, static_cast<uint8>(8 + RunBytes), 't', 'r', 'a', 'f' };
		for (const uint32 SampleCount : SampleCounts)
		{
			Bytes.Append({ 0, 0, 0, 16, 't', 'r', 'u', 'n', 0, 0, 0, 0, static_cast<uint8>(SampleCount >> 24), static_cast<uint8>(SampleCount >> 16),
				static_cast<uint8>(SampleCount >> 8), static_cast<uint8>(SampleCount) });
		}
		return Bytes;
	};
	const FString HugePath = Directory / TEXT("huge.mp4");
	FFileHelper::SaveArrayToFile(MakeFragment({ 0x7fffffffu }), *HugePath);
	FString Refusal;
	TestTrue(TEXT("a fragment naming two billion frames lists none"), ReadPlayCheckMp4Samples(HugePath, &Refusal).IsEmpty());
	TestTrue(FString::Printf(TEXT("and the refusal counts the bytes the file has (%s)"), *Refusal),
		Refusal.Contains(TEXT("more than 32 frames")) && Refusal.Contains(TEXT("32-byte recording")));
	// Each run alone would fit the file; together they name more frames than it has bytes.
	const FString SummedPath = Directory / TEXT("summed.mp4");
	FFileHelper::SaveArrayToFile(MakeFragment({ 30, 30 }), *SummedPath);
	TestTrue(TEXT("runs that together name more frames than the file has bytes list none"), ReadPlayCheckMp4Samples(SummedPath, &Refusal).IsEmpty());
	TestTrue(FString::Printf(TEXT("and are refused as a whole (%s)"), *Refusal), Refusal.Contains(TEXT("more than 48 frames")));
	const FString FitsPath = Directory / TEXT("fits.mp4");
	FFileHelper::SaveArrayToFile(MakeFragment({ 20, 20 }), *FitsPath);
	ReadPlayCheckMp4Samples(FitsPath, &Refusal);
	TestTrue(FString::Printf(TEXT("runs a file of that size could hold are not refused for their count (%s)"), *Refusal), Refusal.IsEmpty());
	// Five fragments with no mdat after them, each dropped as it is read: 200 frames named in 160 bytes.
	TArray<uint8> Dropped;
	for (int32 Fragment = 0; Fragment < 5; ++Fragment)
	{
		Dropped.Append(MakeFragment({ 40 }));
	}
	const FString DroppedPath = Directory / TEXT("dropped.mp4");
	FFileHelper::SaveArrayToFile(Dropped, *DroppedPath);
	TestTrue(TEXT("fragments without their mdat that together name more frames than the file has bytes list none"),
		ReadPlayCheckMp4Samples(DroppedPath, &Refusal).IsEmpty());
	TestTrue(FString::Printf(TEXT("and are refused as a whole, each counted though none is kept (%s)"), *Refusal),
		Refusal.Contains(TEXT("more than 160 frames")));

	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(TEXT("Media Foundation is not installed on this machine: only the frame count bound was checked"));
		return true;
	}
	// The decoder logs each file it cannot open as an error: the frame count bound, and the files that are no mp4.
	AddExpectedMessagePlain(TEXT("its fragment boxes list more than"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);
	AddExpectedMessagePlain(TEXT("MFCreateSourceReaderFromURL"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);
	const FReadFrames Huge = ReadFramesOnWorker(HugePath, { 0 });
	TestTrue(FString::Printf(TEXT("opening the fragment naming two billion frames fails with that refusal (%s)"), *Huge.OpenError),
		Huge.OpenError.Contains(TEXT("more than 32 frames")));

	const FString WholePath = Directory / TEXT("whole.mp4");
	if (!EncodeNumberedClip(*this, WholePath))
	{
		return false;
	}
	TArray<uint8> Whole;
	FFileHelper::LoadFileToArray(Whole, *WholePath);
	const FString EmptyPath = Directory / TEXT("empty.mp4");
	FFileHelper::SaveArrayToFile(TArray<uint8>(), *EmptyPath);
	const FString HeaderPath = Directory / TEXT("header.mp4");
	FFileHelper::SaveArrayToFile(TArray<uint8>(Whole.GetData(), 20), *HeaderPath);
	const FString TextPath = Directory / TEXT("text.mp4");
	FFileHelper::SaveStringToFile(TEXT("this is not an mp4, though it is named as one\n"), *TextPath);
	for (const FString& Path : { EmptyPath, HeaderPath, TextPath })
	{
		const FReadFrames Read = ReadFramesOnWorker(Path, { 0 });
		TestTrue(FString::Printf(TEXT("%s is refused with a reason (%s)"), *FPaths::GetCleanFilename(Path), *Read.OpenError), !Read.OpenError.IsEmpty() && Read.FrameCount == 0);
	}

	// A whole recording whose index starts half a second late: Media Foundation would time the first fragment's frames
	// by it, the samples by the fragments.
	const TArray<int64> Indexes = FindTopLevelBoxes(Whole, "mfra");
	// The mfra box holds a tfra first: its header, version and flags, track, entry lengths, entry count, then entries
	// that each start with a time, 64-bit in a version 1 box.
	const int64 Index = Indexes.Num() == 1 ? Indexes[0] + 8 : 0;
	if (TestTrue(TEXT("the clip ends in a fragment index"), Index > 0 && Index + 40 <= Whole.Num() && FMemory::Memcmp(Whole.GetData() + Index + 4, "tfra", 4) == 0))
	{
		TArray<uint8> Mistimed = Whole;
		const int64 FirstTimeEnd = Index + 8 + 16 + (Mistimed[Index + 8] == 1 ? 8 : 4);
		// 15000 of the clip's 30000 ticks a second.
		Mistimed[FirstTimeEnd - 2] = 0x3a;
		Mistimed[FirstTimeEnd - 1] = 0x98;
		const FString MistimedPath = Directory / TEXT("mistimed.mp4");
		FFileHelper::SaveArrayToFile(Mistimed, *MistimedPath);
		TestTrue(TEXT("a recording whose index and fragments disagree lists no sample"), ReadPlayCheckMp4Samples(MistimedPath, &Refusal).IsEmpty());
		TestTrue(FString::Printf(TEXT("and says where they part (%s)"), *Refusal),
			Refusal.Contains(TEXT("at 0.5000 s where the fragments before it end at 0.0000 s")));
		const FReadFrames Read = ReadFramesOnWorker(MistimedPath, { 0 });
		TestTrue(FString::Printf(TEXT("and is refused with that reason (%s)"), *Read.OpenError), !Refusal.IsEmpty() && Read.OpenError == Refusal);
	}

	// A run whose frame index is gone, or is not JSON lines, still gives its frames, without rows, and says why.
	FPlayCheckStills Service;
	for (const bool bMalformed : { false, true })
	{
		const FString RunDirectory = Directory / (bMalformed ? TEXT("malformed_index") : TEXT("missing_index"));
		IFileManager::Get().MakeDirectory(*RunDirectory, true);
		IFileManager::Get().Copy(*(RunDirectory / TEXT("clip.mp4")), *WholePath);
		WriteRealtimeRun(RunDirectory, 1, ClipFrameCount);
		if (bMalformed)
		{
			FFileHelper::SaveStringToFile(TEXT("{\"mp4_frame\":0}\nnot json\n"), *(RunDirectory / TEXT("mp4_frames.jsonl")));
		}
		else
		{
			IFileManager::Get().Delete(*(RunDirectory / TEXT("mp4_frames.jsonl")));
		}
		const TFuture<FPlayCheckStillsResult> Future = Service.ExtractStills(MakeFramesRequest(RunDirectory, { 3 }));
		if (WaitForResult(*this, Service, Future, TEXT("the stills call on a run without a readable frame index")))
		{
			const FPlayCheckStillsResult& Result = Future.Get();
			const TCHAR* const What = bMalformed ? TEXT("malformed index") : TEXT("missing index");
			TestTrue(FString::Printf(TEXT("%s: the still is written (%s)"), What, *Result.Error), Result.Error.IsEmpty() && Result.Stills.Num() == 1);
			TestTrue(FString::Printf(TEXT("%s: without a row"), What), Result.Stills.Num() == 1 && Result.Stills[0].RowJson.IsEmpty());
			TestTrue(FString::Printf(TEXT("%s: and the note says there are no rows and why (%s)"), What, *Result.Source.Note), Result.Source.Note.Contains(TEXT("no rows")));
		}
	}
	Service.Shutdown();
	return true;
}

// A source that failed to decode a frame fails every later read with that first error; a frame number the recording
// does not hold fails its own read alone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsFrameSourceSpentTest,
	"PlayCheck.Stills.FrameSource.FailedSourceStaysFailed", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsFrameSourceSpentTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	const FString Directory = MakeTestDirectory(TEXT("SpentSource"));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Mp4Path = Directory / TEXT("clip.mp4");
	if (!EncodeNumberedClip(*this, Mp4Path))
	{
		return false;
	}
	// The third fragment's samples are overwritten in place: its boxes still list ten frames that no longer decode.
	TArray<uint8> Bytes;
	FFileHelper::LoadFileToArray(Bytes, *Mp4Path);
	const TArray<int64> Fragments = FindTopLevelBoxes(Bytes, "moof");
	const TArray<int64> Payloads = FindTopLevelBoxes(Bytes, "mdat");
	if (!TestTrue(TEXT("the clip has four fragments"), Fragments.Num() == 4 && Payloads.Num() == 4))
	{
		return false;
	}
	for (int64 Offset = Payloads[2] + 8; Offset < Fragments[3]; ++Offset)
	{
		Bytes[Offset] = 0xff;
	}
	FFileHelper::SaveArrayToFile(Bytes, *Mp4Path);

	const FReadFrames Read = ReadFramesOnWorker(Mp4Path, { 0, ClipFrameCount, 5, 25, 5, 0, 39 });
	if (!TestTrue(FString::Printf(TEXT("the source opened (%s)"), *Read.OpenError), Read.OpenError.IsEmpty()))
	{
		return false;
	}
	TestEqual(TEXT("a frame before the damage is read"), Read.Numbers[0], 0);
	TestTrue(FString::Printf(TEXT("a frame number past the end fails its own read (%s)"), *Read.Errors[1]), Read.Errors[1].Contains(TEXT("no frame 40")));
	TestEqual(TEXT("and the read after it succeeds"), Read.Numbers[2], 5);
	if (Read.Errors[3].IsEmpty())
	{
		AddWarning(TEXT("Media Foundation decoded the overwritten fragment without an error on this machine: a failed source was not checked"));
		return true;
	}
	TestEqual(TEXT("a frame in the damage is not handed back"), Read.Numbers[3], static_cast<int32>(INDEX_NONE));
	for (const int32 Later : { 4, 5, 6 })
	{
		TestEqual(FString::Printf(TEXT("read %d, after the failure, fails with the first error"), Later), Read.Errors[Later], Read.Errors[3]);
		TestEqual(FString::Printf(TEXT("read %d hands back no frame"), Later), Read.Numbers[Later], static_cast<int32>(INDEX_NONE));
	}
	AddInfo(FString::Printf(TEXT("the first error: %s"), *Read.Errors[3]));
	return true;
}

// A recording still being written is refused, and its writer finishes it as if it had not been asked for.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsFrameSourceBeingWrittenTest,
	"PlayCheck.Stills.FrameSource.RefusesARecordingBeingWritten", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsFrameSourceBeingWrittenTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	const FString Directory = MakeTestDirectory(TEXT("BeingWritten"));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Mp4Path = Directory / TEXT("clip.mp4");

	struct FOutcome
	{
		FString EncodeError;
		FString PartialPath;
		bool bOpenedWhileWritten = false;
		FString RefusalWhileWritten;
	};
	const FOutcome Outcome = RunOnWorker<FOutcome>([Mp4Path]()
	{
		FOutcome Result;
		const FClipSpec Spec;
		FPlayCheckMp4Encoder Encoder;
		if (!Encoder.Initialize(Mp4Path, Spec.Size.X, Spec.Size.Y, Fps, KeyframeInterval))
		{
			Result.EncodeError = Encoder.GetLastError();
			Encoder.Abandon();
			return Result;
		}
		Result.PartialPath = Encoder.GetPartialPath();
		Result.EncodeError = WriteClipFrames(Encoder, Spec, 0, 25);
		if (Result.EncodeError.IsEmpty())
		{
			FString Note;
			Result.bOpenedWhileWritten = OpenPlayCheckMp4FrameSource(Result.PartialPath, TArray<TSharedPtr<FJsonObject>>(), FIntPoint::ZeroValue, Note,
				Result.RefusalWhileWritten).IsValid();
			Result.EncodeError = WriteClipFrames(Encoder, Spec, 25, Spec.FrameCount);
		}
		if (Result.EncodeError.IsEmpty() && !Encoder.Finalize())
		{
			Result.EncodeError = Encoder.GetLastError();
		}
		if (!Result.EncodeError.IsEmpty())
		{
			Encoder.Abandon();
		}
		return Result;
	});
	TestFalse(TEXT("the file being written is not opened"), Outcome.bOpenedWhileWritten);
	TestTrue(FString::Printf(TEXT("and the refusal says it is being written (%s)"), *Outcome.RefusalWhileWritten),
		Outcome.RefusalWhileWritten.Contains(TEXT("open for writing")) && Outcome.RefusalWhileWritten.Contains(FPaths::GetCleanFilename(Outcome.PartialPath)));
	TestTrue(FString::Printf(TEXT("the writer finished its file (%s)"), *Outcome.EncodeError), Outcome.EncodeError.IsEmpty());
	const FReadFrames Read = ReadFramesOnWorker(Mp4Path, { 39, 0 });
	TestTrue(FString::Printf(TEXT("which then opens (%s)"), *Read.OpenError), Read.OpenError.IsEmpty());
	TestEqual(TEXT("with every frame"), Read.FrameCount, ClipFrameCount);
	TestTrue(TEXT("each its own"), Read.Numbers.Num() == 2 && Read.Numbers[0] == 39 && Read.Numbers[1] == 0);
	return true;
}

// A time printed to the millisecond, as a sheet's label prints a frame's start, names that frame, at any frame rate a
// capture records at and with frames of uneven length; and the last frame is found at its own start even when its
// length is not known.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsLabelTimesTest,
	"PlayCheck.Stills.LabelTimesNameTheirFrames", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsLabelTimesTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	const auto CountMisnamed = [](const IPlayCheckFrameSource& Source)
	{
		int32 Misnamed = 0;
		for (const FPlayCheckSourceFrame& Frame : Source.GetFrames())
		{
			const double Label = FCString::Atod(*FString::Printf(TEXT("%.3f"), Frame.TimeSeconds));
			Misnamed += Source.FindFrameAt(Label) != Frame.Index ? 1 : 0;
		}
		return Misnamed;
	};
	for (const int32 FramesPerSecond : { 24, 30, 60, 120, 240 })
	{
		const FFakeFrameSource Source(600, FramesPerSecond);
		TestEqual(FString::Printf(TEXT("frames at %d fps whose label time names another frame"), FramesPerSecond), CountMisnamed(Source), 0);
	}
	TArray<double> Uneven;
	double Start = 0.5;
	for (int32 Frame = 0; Frame < 300; ++Frame)
	{
		Uneven.Add(Start);
		Start += 0.0041 + 0.0137 * (Frame % 4);
	}
	const FFakeFrameSource UnevenSource(Uneven, 0.0);
	TestEqual(TEXT("frames of uneven length whose label time names another frame"), CountMisnamed(UnevenSource), 0);

	// The last frame's length is 0 here: it is found at its start, and for the millisecond a label may be off by.
	const int32 Last = Uneven.Num() - 1;
	TestEqual(TEXT("the last frame is found at its own start"), UnevenSource.FindFrameAt(Uneven[Last]), Last);
	TestEqual(TEXT("and a rounding after it"), UnevenSource.FindFrameAt(Uneven[Last] + 0.0004), Last);
	TestEqual(TEXT("and not a frame's length later"), UnevenSource.FindFrameAt(Uneven[Last] + 0.02), static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("no frame is shown before the first"), UnevenSource.FindFrameAt(0.4), static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("the first frame is found a rounding before its start"), UnevenSource.FindFrameAt(0.4996), 0);

	const FFakeFrameSource Thirty(90);
	TestEqual(TEXT("0.133 s, the label of frame 4 at 30 fps, names frame 4"), Thirty.FindFrameAt(0.133), 4);
	TestEqual(TEXT("a time well inside frame 3 still names frame 3"), Thirty.FindFrameAt(0.12), 3);
	FPlayCheckFrameSelection ByLabel;
	ByLabel.Times = { 0.133, 0.967, 2.967 };
	TArray<int32> Frames;
	FString Error;
	TestTrue(TEXT("label times select"), ResolvePlayCheckFrameSelection(ByLabel, Thirty, FPlayCheckStills::MaxStillsPerCall, Frames, Error));
	TestEqual(TEXT("label times select their frames"), Frames, TArray<int32>({ 4, 29, 89 }));
	return true;
}

// A manifest's names are joined to its run's folder, so one that is no plain file or folder name is refused, naming
// the field, and nothing is read or written outside the folder.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsManifestNamesTest,
	"PlayCheck.Stills.ManifestNamesStayInTheRunFolder", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsManifestNamesTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	TestTrue(TEXT("a file name is a run file name"), IsPlayCheckRunFileName(TEXT("clip_20260102-030405_frame_0001.png")));
	TestTrue(TEXT("a folder name is a run file name"), IsPlayCheckRunFileName(TEXT("client_1")));
	TestTrue(TEXT("spaces and dots inside a name are allowed"), IsPlayCheckRunFileName(TEXT("my clip v1.2.mp4")));
	for (const TCHAR* const Bad : { TEXT(""), TEXT("."), TEXT(".."), TEXT("a/b"), TEXT("a\\b"), TEXT("../x"), TEXT("C:x"), TEXT("x?"), TEXT("a%b"), TEXT("a\tb"), TEXT("a|b"), TEXT("a*") })
	{
		TestFalse(FString::Printf(TEXT("\"%s\" is no run file name"), Bad), IsPlayCheckRunFileName(Bad));
	}
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(TEXT("Media Foundation is not installed on this machine: only the name rule was checked"));
		return true;
	}

	const FString Directory = MakeTestDirectory(TEXT("ManifestNames"));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	// A tag names the stills written beside the recording: this one would put them two folders up.
	const FString RunDirectory = Directory / TEXT("runs") / TEXT("tag");
	IFileManager::Get().MakeDirectory(*RunDirectory, true);
	if (!EncodeNumberedClip(*this, RunDirectory / TEXT("clip.mp4")))
	{
		return false;
	}
	FFileHelper::SaveStringToFile(TEXT("{\"manifest_version\":8,\"manifest_kind\":\"single_client\",\"timing_mode\":\"fixed\",\"filmed_player\":{\"number\":1},\"mp4_status\":\"ok\",\"frames\":[],\"frame_timings\":[],")
		TEXT("\"tag\":\"../../escaped\",\"run_timestamp\":\"20260102-030405\",\"mp4_path\":\"clip.mp4\",\"mp4_frames_path\":null}"), *(RunDirectory / TEXT("manifest.json")));
	const TArray<FString> FilesBefore = ListFiles(Directory);

	FPlayCheckStills Service;
	const TFuture<FPlayCheckStillsResult> Stills = Service.ExtractStills(MakeFramesRequest(RunDirectory, { 0 }));
	if (WaitForResult(*this, Service, Stills, TEXT("the stills call on a hostile manifest")))
	{
		const FString& Error = Stills.Get().Error;
		TestTrue(FString::Printf(TEXT("the stills call is refused, naming the field (%s)"), *Error),
			Error.Contains(TEXT("manifest.json's tag")) && Error.Contains(TEXT("not a single file or folder name")));
		TestTrue(TEXT("and writes no still"), Stills.Get().Stills.IsEmpty());
	}
	FPlayCheckContactSheetRequest SheetRequest;
	SheetRequest.Run = RunDirectory;
	const TFuture<FPlayCheckContactSheetResult> Sheet = Service.MakeContactSheet(SheetRequest);
	if (WaitForResult(*this, Service, Sheet, TEXT("the sheet call on a hostile manifest")))
	{
		TestTrue(FString::Printf(TEXT("the sheet call is refused the same way (%s)"), *Sheet.Get().Error),
			Sheet.Get().Error.Contains(TEXT("manifest.json's tag")) && Sheet.Get().PngPath.IsEmpty());
	}
	Service.Shutdown();
	TestEqual(TEXT("the files on disk are the ones the test wrote: no still, sheet or index anywhere"), ListFiles(Directory), FilesBefore);
	return true;
}

// A shutdown stops the call that is decoding at its next frame, and the calls waiting behind it before they open their
// recording; every future completes, and what the stopped call wrote is what it lists.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsShutdownTest,
	"PlayCheck.Stills.ShutdownStopsTheCallInFlight", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsShutdownTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	const FString Directory = MakeTestDirectory(TEXT("Shutdown"));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Mp4Path = Directory / TEXT("clip.mp4");
	// Long and large enough that the call is still decoding when the shutdown lands.
	FClipSpec Spec;
	Spec.FrameCount = MaxNumberedFrames;
	Spec.Size = FIntPoint(960, 540);
	if (!EncodeClip(*this, Mp4Path, Spec))
	{
		return false;
	}

	FPlayCheckStills Service;
	FPlayCheckStillsRequest Every;
	Every.Run = Mp4Path;
	Every.Selection.Every = 1;
	const TFuture<FPlayCheckStillsResult> InFlight = Service.ExtractStills(Every);
	const TFuture<FPlayCheckStillsResult> Waiting = Service.ExtractStills(MakeFramesRequest(Mp4Path, { 0 }));
	FPlayCheckContactSheetRequest SheetRequest;
	SheetRequest.Run = Mp4Path;
	const TFuture<FPlayCheckContactSheetResult> WaitingSheet = Service.MakeContactSheet(SheetRequest);

	const FString StillsDirectory = Directory / TEXT("stills");
	const FString FirstStill = StillsDirectory / TEXT("clip_mp4_00000.png");
	const double DeadlineSeconds = FPlatformTime::Seconds() + 60.0;
	while (!IFileManager::Get().FileExists(*FirstStill) && !InFlight.IsReady() && FPlatformTime::Seconds() < DeadlineSeconds)
	{
		FPlatformProcess::Sleep(0.001f);
	}
	const double ShutdownStartSeconds = FPlatformTime::Seconds();
	Service.Shutdown();
	const double ShutdownSeconds = FPlatformTime::Seconds() - ShutdownStartSeconds;

	if (TestTrue(TEXT("the call in flight has its result once the service is shut down"), InFlight.IsReady()))
	{
		const FPlayCheckStillsResult& Result = InFlight.Get();
		TestTrue(FString::Printf(TEXT("it was stopped by the shutdown (%s)"), *Result.Error), Result.Error.Contains(TEXT("shutting down")));
		TestTrue(FString::Printf(TEXT("after its first still and before its last (%d of %d)"), Result.Stills.Num(), Spec.FrameCount),
			Result.Stills.Num() > 0 && Result.Stills.Num() < Spec.FrameCount);
		TArray<FString> Listed;
		for (const FPlayCheckStill& Still : Result.Stills)
		{
			Listed.Add(FPaths::GetCleanFilename(Still.PngPath));
		}
		Listed.Sort();
		TArray<FString> OnDisk = ListFiles(StillsDirectory).FilterByPredicate([](const FString& Path) { return Path.EndsWith(TEXT(".png")); });
		TestEqual(TEXT("the stills it lists are the PNGs on disk"), OnDisk, Listed);
		AddInfo(FString::Printf(TEXT("the shutdown took %.1f ms with %d of %d stills written"), ShutdownSeconds * 1000.0, Result.Stills.Num(), Spec.FrameCount));
	}
	if (TestTrue(TEXT("the stills call waiting behind it has its result"), Waiting.IsReady()))
	{
		const FPlayCheckStillsResult& Result = Waiting.Get();
		TestTrue(FString::Printf(TEXT("it was refused for the shutdown (%s)"), *Result.Error), Result.Error.Contains(TEXT("shutting down")));
		TestTrue(TEXT("without opening its recording"), Result.Source.Mp4FrameCount == 0 && Result.Stills.IsEmpty());
	}
	if (TestTrue(TEXT("the sheet call waiting behind it has its result"), WaitingSheet.IsReady()))
	{
		const FPlayCheckContactSheetResult& Result = WaitingSheet.Get();
		TestTrue(FString::Printf(TEXT("it was refused for the shutdown (%s)"), *Result.Error), Result.Error.Contains(TEXT("shutting down")));
		TestTrue(TEXT("without opening its recording"), Result.Source.Mp4FrameCount == 0 && Result.PngPath.IsEmpty());
	}
	TestEqual(TEXT("nothing waits after the shutdown"), Service.GetPendingCount(), 0);
	return true;
}

// The pass that writes a run's frames from its mp4 writes nothing once cancelled, and otherwise loses only the frames
// it could not decode or write, each counted by its place.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsFramePngsTest,
	"PlayCheck.Stills.FramePngsPassCountsWhatItLost", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsFramePngsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	AddExpectedMessagePlain(TEXT("FPlayCheckStills: could not write"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FString Directory = MakeTestDirectory(TEXT("FramePngs"));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Mp4Path = Directory / TEXT("clip.mp4");
	if (!EncodeNumberedClip(*this, Mp4Path))
	{
		return false;
	}
	struct FPass
	{
		FString OpenError;
		FPlayCheckFramePngsOutcome Outcome;
	};
	IImageWrapperModule* const ImageWrapperModule = &FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	const auto Write = [&Mp4Path, ImageWrapperModule](const TArray<int32>& Frames, const TArray<FString>& Paths, const bool bCancelled)
	{
		return RunOnWorker<FPass>([Mp4Path, ImageWrapperModule, Frames, Paths, bCancelled]()
		{
			FPass Pass;
			FString Note;
			const TUniquePtr<IPlayCheckFrameSource> Source = OpenPlayCheckMp4FrameSource(Mp4Path, TArray<TSharedPtr<FJsonObject>>(), FIntPoint::ZeroValue, Note, Pass.OpenError);
			if (Source.IsValid())
			{
				const std::atomic<bool> bCancel(bCancelled);
				WritePlayCheckFramePngs(*Source, Frames, Paths, *ImageWrapperModule, &bCancel, Pass.Outcome);
			}
			return Pass;
		});
	};
	const auto MakePaths = [&Directory](const TCHAR* const Folder, const TArray<int32>& Frames)
	{
		TArray<FString> Paths;
		for (const int32 Frame : Frames)
		{
			Paths.Add(Directory / Folder / FString::Printf(TEXT("frame_%02d.png"), Frame));
		}
		return Paths;
	};
	const auto ShowsFrame = [](const FString& Path, const int32 Frame)
	{
		TArray<FColor> Pixels;
		FIntPoint Size;
		return LoadPng(Path, Pixels, Size) && ReadFrameNumber(Pixels) == Frame;
	};

	const TArray<int32> Ten = { 0, 4, 8, 12, 16, 20, 24, 28, 32, 36 };
	const FPass Cancelled = Write(Ten, MakePaths(TEXT("cancelled"), Ten), /*bCancelled=*/true);
	TestTrue(FString::Printf(TEXT("cancelled: the source opened (%s)"), *Cancelled.OpenError), Cancelled.OpenError.IsEmpty());
	TestTrue(TEXT("cancelled: the pass says it was stopped before its first frame"), Cancelled.Outcome.bCancelled && Cancelled.Outcome.FirstNotReached == 0);
	TestEqual(TEXT("cancelled: files written"), ListFiles(Directory / TEXT("cancelled")).Num(), 0);

	// What a task cancelled before it started runs, here on the thread that waits for it: nothing is opened. The file is
	// no mp4, and opening it is logged as an error, expected only once the cancelled call has been judged.
	const FString NoMp4Path = Directory / TEXT("no_mp4.mp4");
	FFileHelper::SaveStringToFile(TEXT("this is not an mp4, though it is named as one\n"), *NoMp4Path);
	const TArray<FString> NotStartedPaths = MakePaths(TEXT("not_started"), Ten);
	const std::atomic<bool> bCancelledBeforeStart(true);
	const FPlayCheckMp4StillsOutcome NotStarted = WritePlayCheckMp4Stills(NoMp4Path, Ten, NotStartedPaths, FIntPoint::ZeroValue, *ImageWrapperModule,
		bCancelledBeforeStart);
	TestTrue(TEXT("cancelled before it started: the pass says it was stopped before its first frame"),
		NotStarted.Pngs.bCancelled && NotStarted.Pngs.FirstNotReached == 0);
	TestTrue(FString::Printf(TEXT("cancelled before it started: the mp4 was not opened (%s)"), *NotStarted.OpenError),
		NotStarted.OpenError.IsEmpty() && NotStarted.FrameSize == FIntPoint::ZeroValue && NotStarted.Stats.FramesDecoded == 0);
	TestEqual(TEXT("cancelled before it started: files written"), ListFiles(Directory / TEXT("not_started")).Num(), 0);
	AddExpectedMessagePlain(TEXT("MFCreateSourceReaderFromURL"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
	const FPlayCheckMp4StillsOutcome Started = RunOnWorker<FPlayCheckMp4StillsOutcome>([NoMp4Path, Ten, NotStartedPaths, ImageWrapperModule]()
	{
		const std::atomic<bool> bCancel(false);
		return WritePlayCheckMp4Stills(NoMp4Path, Ten, NotStartedPaths, FIntPoint::ZeroValue, *ImageWrapperModule, bCancel);
	});
	TestTrue(FString::Printf(TEXT("not cancelled: the same file is opened, and refused (%s)"), *Started.OpenError),
		!Started.OpenError.IsEmpty() && !Started.Pngs.bCancelled);

	const FPass Whole = Write(Ten, MakePaths(TEXT("whole"), Ten), /*bCancelled=*/false);
	TestTrue(TEXT("whole: nothing was lost"), !Whole.Outcome.bCancelled && Whole.Outcome.NotDecoded.IsEmpty() && Whole.Outcome.NotWritten.IsEmpty());
	for (const int32 Frame : Ten)
	{
		TestTrue(FString::Printf(TEXT("whole: frame %d's PNG shows it"), Frame), ShowsFrame(Directory / TEXT("whole") / FString::Printf(TEXT("frame_%02d.png"), Frame), Frame));
	}

	// A folder already has the name of the third frame's PNG.
	const TArray<FString> BlockedPaths = MakePaths(TEXT("blocked"), Ten);
	IFileManager::Get().MakeDirectory(*BlockedPaths[2], /*Tree=*/true);
	const FPass Blocked = Write(Ten, BlockedPaths, /*bCancelled=*/false);
	TestEqual(TEXT("blocked: the frame whose PNG could not be written is counted by its place"), Blocked.Outcome.NotWritten, TArray<int32>({ 2 }));
	TestTrue(FString::Printf(TEXT("blocked: and the error names its path (%s)"), *Blocked.Outcome.WriteError), Blocked.Outcome.WriteError.Contains(TEXT("frame_08.png")));
	TestTrue(TEXT("blocked: no frame went undecoded"), Blocked.Outcome.NotDecoded.IsEmpty() && !Blocked.Outcome.bCancelled);
	for (int32 Place = 0; Place < Ten.Num(); ++Place)
	{
		if (Place != 2)
		{
			TestTrue(FString::Printf(TEXT("blocked: frame %d's PNG is written all the same"), Ten[Place]), ShowsFrame(BlockedPaths[Place], Ten[Place]));
		}
	}

	// A frame the mp4 does not hold is lost alone.
	const TArray<int32> PastEnd = { 0, 4, ClipFrameCount + 5 };
	const TArray<FString> PastEndPaths = MakePaths(TEXT("past_end"), PastEnd);
	const FPass Beyond = Write(PastEnd, PastEndPaths, /*bCancelled=*/false);
	TestEqual(TEXT("past the end: the frame that could not be decoded is counted by its place"), Beyond.Outcome.NotDecoded, TArray<int32>({ 2 }));
	TestTrue(FString::Printf(TEXT("past the end: and the error says what the mp4 holds (%s)"), *Beyond.Outcome.DecodeError), Beyond.Outcome.DecodeError.Contains(TEXT("no frame 45")));
	TestTrue(TEXT("past the end: the frames before it are written"), ShowsFrame(PastEndPaths[0], 0) && ShowsFrame(PastEndPaths[1], 4));
	TestFalse(TEXT("past the end: and it has no PNG"), IFileManager::Get().FileExists(*PastEndPaths[2]));
	return true;
}

// A backfill stopped while it writes a run's frames back from the mp4, or that could not write one of them or its
// manifest, leaves the run as it was filmed: no frame PNG, the manifest untouched, so a later backfill starts from the
// same run.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsPostprocessLeavesRunAsFilmedTest,
	"PlayCheck.Stills.PostprocessStoppedOrFailedLeavesTheRunAsFilmed", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsPostprocessLeavesRunAsFilmedTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	FPlayCheckBurstManager& Manager = FPlayCheckModule::Get();
	if (!Manager.IsIdle())
	{
		AddError(TEXT("a capture is in flight -- run this with no capture running"));
		return false;
	}
	const FString Directory = MakeTestDirectory(TEXT("PostprocessAsFilmed"));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };

	// Stopped while the frames are written.
	AddExpectedMessagePlain(TEXT("while stills were written from the mp4"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("stopping the in-flight run"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("reason=module_shutdown"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
	const FString StoppedDirectory = Directory / TEXT("stopped");
	if (!TestTrue(TEXT("the run to stop was written"), WriteRunWithoutFramePngs(*this, StoppedDirectory, /*bRealtime=*/false, TEXT("none"))))
	{
		return false;
	}
	const TArray<FString> StoppedFilesBefore = ListFiles(StoppedDirectory);
	TArray<uint8> StoppedManifestBefore;
	FFileHelper::LoadFileToArray(StoppedManifestBefore, *(StoppedDirectory / TEXT("manifest.json")));
	FString Error;
	const uint64 StoppedToken = Manager.Postprocess(StoppedDirectory, FPlayCheckBurstOptions(), Error);
	if (!TestNotEqual(FString::Printf(TEXT("the backfill to stop starts (%s)"), *Error), StoppedToken, uint64(0)))
	{
		return false;
	}
	// The first tick of the backfill's compose stage starts the pass; the stop lands while it opens the mp4.
	Manager.Tick(1.0f / 60.0f);
	Manager.Tick(1.0f / 60.0f);
	Manager.AbortForShutdown();
	FPlayCheckBurstResult Stopped;
	TestTrue(TEXT("the stopped backfill's result is served"), Manager.TryConsumeResult(StoppedToken, Stopped));
	TestFalse(TEXT("the stopped backfill failed"), Stopped.bSuccess);
	TestEqual(TEXT("stopped: the files in the run's folder are those it was filmed with"), ListFiles(StoppedDirectory), StoppedFilesBefore);
	TArray<uint8> StoppedManifestAfter;
	FFileHelper::LoadFileToArray(StoppedManifestAfter, *(StoppedDirectory / TEXT("manifest.json")));
	TestTrue(TEXT("stopped: the manifest is the one that was filmed, byte for byte"), !StoppedManifestBefore.IsEmpty() && StoppedManifestAfter == StoppedManifestBefore);
	TestTrue(TEXT("the manager is idle after the stop"), Manager.IsIdle());

	// One frame's PNG cannot be written: a folder has its name.
	AddExpectedMessagePlain(TEXT("FPlayCheckStills: could not write"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("could not all be written back from its mp4"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("reason=stills_from_mp4_failed"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
	const FString BlockedDirectory = Directory / TEXT("blocked");
	if (!TestTrue(TEXT("the run with a blocked frame was written"), WriteRunWithoutFramePngs(*this, BlockedDirectory, /*bRealtime=*/false, TEXT("none"))))
	{
		return false;
	}
	IFileManager::Get().MakeDirectory(*(BlockedDirectory / RunFrameName(7)), /*Tree=*/true);
	const TArray<FString> BlockedFilesBefore = ListFiles(BlockedDirectory);
	TArray<uint8> BlockedManifestBefore;
	FFileHelper::LoadFileToArray(BlockedManifestBefore, *(BlockedDirectory / TEXT("manifest.json")));
	FPlayCheckBurstResult Blocked;
	if (!RunPostprocess(*this, BlockedDirectory, Blocked))
	{
		return false;
	}
	TestFalse(TEXT("blocked: the backfill failed"), Blocked.bSuccess);
	TestEqual(TEXT("blocked: with the reason for a frame the mp4 did not give"), Blocked.FailureReason, FString(TEXT("stills_from_mp4_failed")));
	TestTrue(FString::Printf(TEXT("blocked: the cause counts the frames lost and names the first (%s)"), *Blocked.FailureCause),
		Blocked.FailureCause.Contains(TEXT("1 of 40 stills could not be written")) && Blocked.FailureCause.Contains(RunFrameName(7)));
	TestEqual(TEXT("blocked: the 39 frames it did write are deleted again, so the folder holds what was filmed"), ListFiles(BlockedDirectory), BlockedFilesBefore);
	TArray<uint8> BlockedManifestAfter;
	FFileHelper::LoadFileToArray(BlockedManifestAfter, *(BlockedDirectory / TEXT("manifest.json")));
	TestTrue(TEXT("blocked: the manifest is the one that was filmed, byte for byte"), !BlockedManifestBefore.IsEmpty() && BlockedManifestAfter == BlockedManifestBefore);

	// With the folder out of the way the same run backfills whole.
	IFileManager::Get().DeleteDirectory(*(BlockedDirectory / RunFrameName(7)), false, true);
	FPlayCheckBurstResult Retried;
	if (RunPostprocess(*this, BlockedDirectory, Retried))
	{
		TestTrue(FString::Printf(TEXT("retried: the backfill succeeds (%s)"), *Retried.FailureReason), Retried.bSuccess && Retried.FrameCount == ClipFrameCount);
		TArray<FColor> Pixels;
		FIntPoint Size;
		TestTrue(TEXT("retried: the frame that was blocked is written and is its own"), LoadPng(BlockedDirectory / RunFrameName(7), Pixels, Size) && ReadFrameNumber(Pixels) == 7);
	}

	// The manifest cannot be written: a folder has its .tmp's name. The frames written back are in no manifest, so they go.
	AddExpectedMessagePlain(TEXT("manifest.json.tmp -- is the run directory writable?"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("reason=manifest_write_failed"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
	const FString UnwrittenDirectory = Directory / TEXT("unwritten");
	if (!TestTrue(TEXT("the run with a blocked manifest was written"), WriteRunWithoutFramePngs(*this, UnwrittenDirectory, /*bRealtime=*/false, TEXT("none"))))
	{
		return false;
	}
	IFileManager::Get().MakeDirectory(*(UnwrittenDirectory / TEXT("manifest.json.tmp")), /*Tree=*/true);
	TArray<uint8> UnwrittenManifestBefore;
	FFileHelper::LoadFileToArray(UnwrittenManifestBefore, *(UnwrittenDirectory / TEXT("manifest.json")));
	TArray<uint8> UnwrittenMp4Before;
	FFileHelper::LoadFileToArray(UnwrittenMp4Before, *(UnwrittenDirectory / TEXT("clip.mp4")));
	FPlayCheckBurstResult Unwritten;
	if (!RunPostprocess(*this, UnwrittenDirectory, Unwritten))
	{
		return false;
	}
	TestEqual(TEXT("unwritten: the backfill failed on its manifest"), Unwritten.FailureReason, FString(TEXT("manifest_write_failed")));
	TestFalse(TEXT("unwritten: the frames it wrote back are deleted again"),
		ListFiles(UnwrittenDirectory).ContainsByPredicate([](const FString& Name) { return Name.Contains(TEXT("_frame_")); }));
	TArray<uint8> UnwrittenManifestAfter;
	FFileHelper::LoadFileToArray(UnwrittenManifestAfter, *(UnwrittenDirectory / TEXT("manifest.json")));
	TestTrue(TEXT("unwritten: the manifest is the one that was filmed, byte for byte"), !UnwrittenManifestBefore.IsEmpty() && UnwrittenManifestAfter == UnwrittenManifestBefore);

	// With the folder out of the way the same run backfills from its mp4 again, and the mp4 is not encoded anew.
	IFileManager::Get().DeleteDirectory(*(UnwrittenDirectory / TEXT("manifest.json.tmp")), false, true);
	FPlayCheckBurstResult Rewritten;
	if (RunPostprocess(*this, UnwrittenDirectory, Rewritten))
	{
		TestTrue(FString::Printf(TEXT("rewritten: the backfill succeeds (%s)"), *Rewritten.FailureReason), Rewritten.bSuccess && Rewritten.FrameCount == ClipFrameCount);
		TArray<uint8> RewrittenMp4;
		FFileHelper::LoadFileToArray(RewrittenMp4, *(UnwrittenDirectory / TEXT("clip.mp4")));
		TestTrue(TEXT("rewritten: the mp4 is the file that was filmed, byte for byte"), !UnwrittenMp4Before.IsEmpty() && RewrittenMp4 == UnwrittenMp4Before);
	}
	return true;
}

// A Fixed run filmed with stills sheets keeps its sheets and no frame PNG: its manifest lists no frame, keeps a row for
// every frame with the mp4 frame that shows it, and a backfill writes each frame back as its own.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsCaptureSheetsTest,
	"PlayCheck.Stills.Capture.SheetsKeepsNoFramePng", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsCaptureSheetsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	AddExpectedMessagePlain(TEXT("which has no game viewport"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FString Tag = TEXT("playcheck_stills_sheets_test");
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*(FPaths::ProjectSavedDir() / TEXT("Capture") / Tag), false, true); };
	constexpr int32 FrameCount = 24;
	const FIntPoint Size(Width, Height);
	FFilmedRun Run;
	if (!FilmNumberedRun(*this, Tag, EPlayCheckBurstStills::Sheets, Size, FrameCount, [](const FString&) {}, Run))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("the run succeeded (%s)"), *Run.Result.FailureReason), Run.Result.bSuccess);
	TestEqual(TEXT("the mp4 holds the footage"), Run.Result.Mp4Status, FString(TEXT("ok")));
	TestEqual(TEXT("frames the run delivered"), Run.Result.FrameCount, FrameCount);
	TestEqual(TEXT("frame PNGs left in the run's folder"), ListFramePngs(Run.Directory).Num(), 0);
	TestEqual(TEXT("two sheets of twelve tiles"), Run.Result.ContactSheetPaths.Num(), 2);
	for (const FString& SheetPath : Run.Result.ContactSheetPaths)
	{
		TestTrue(FString::Printf(TEXT("%s is on disk"), *SheetPath), IFileManager::Get().FileExists(*SheetPath));
	}
	// The sheets were cut from the frames before they were deleted: a tile shows its frame.
	TArray<FColor> SheetPixels;
	FIntPoint SheetSize;
	if (Run.Result.ContactSheetPaths.Num() == 2 && TestTrue(TEXT("the second sheet reads back"), LoadPng(Run.Result.ContactSheetPaths[1], SheetPixels, SheetSize))
		&& TestEqual(TEXT("at four tiles by three"), SheetSize, FIntPoint(4 * 160, 3 * 90)))
	{
		TestEqual(TEXT("the second sheet's sixth tile is frame 17"), ReadFrameNumber(SheetPixels, SheetSize.X, 160, 90, 160, 90), 17);
	}

	const TArray<TSharedPtr<FJsonValue>>* Frames = nullptr;
	TestTrue(TEXT("frames[] is empty"), Run.Manifest->TryGetArrayField(TEXT("frames"), Frames) && Frames->IsEmpty());
	TestEqual(TEXT("stills is as asked"), Run.Manifest->GetStringField(TEXT("stills")), FString(TEXT("sheets")));
	TestEqual(TEXT("stills_pixels says the sheets were cut from the capture's frames"), Run.Manifest->GetStringField(TEXT("stills_pixels")), FString(TEXT("capture")));
	TestEqual(TEXT("frame_size"), ReadSizeField(*Run.Manifest, TEXT("frame_size")), Size);
	TestEqual(TEXT("capture_frame_size"), ReadSizeField(*Run.Manifest, TEXT("capture_frame_size")), Size);
	TestEqual(TEXT("mp4_size"), ReadSizeField(*Run.Manifest, TEXT("mp4_size")), Size);
	CheckRowsNameEveryFrame(*this, Run, FrameCount);
	const TArray<TSharedPtr<FJsonValue>>* Sheets = nullptr;
	if (TestTrue(TEXT("the manifest lists the sheets"), Run.Manifest->TryGetArrayField(TEXT("contact_sheets"), Sheets) && Sheets->Num() == 2))
	{
		const TSharedPtr<FJsonObject> Second = (*Sheets)[1]->AsObject();
		TestTrue(TEXT("the second sheet's frame indices count frame_timings[] rows"),
			static_cast<int32>(Second->GetNumberField(TEXT("frame_first"))) == 12 && static_cast<int32>(Second->GetNumberField(TEXT("frame_last"))) == 23);
	}

	// The stills call reads the run as filmed: each frame its own, with its row, and no PNG of the run's to name.
	FPlayCheckStills Service;
	const TFuture<FPlayCheckStillsResult> Future = Service.ExtractStills(MakeFramesRequest(Run.Directory, { 0, 11, 23 }));
	if (WaitForResult(*this, Service, Future, TEXT("the stills call on the run")))
	{
		const FPlayCheckStillsResult& Result = Future.Get();
		TestTrue(FString::Printf(TEXT("the stills call succeeded (%s; note %s)"), *Result.Error, *Result.Source.Note), Result.Error.IsEmpty() && Result.Source.Note.IsEmpty());
		for (const FPlayCheckStill& Still : Result.Stills)
		{
			TArray<FColor> Pixels;
			FIntPoint StillSize;
			TestTrue(FString::Printf(TEXT("the still of mp4 frame %d shows frame %d"), Still.Mp4Frame, Still.Mp4Frame),
				LoadPng(Still.PngPath, Pixels, StillSize) && StillSize == Size && ReadFrameNumber(Pixels) == Still.Mp4Frame);
			TestTrue(FString::Printf(TEXT("the still of mp4 frame %d carries that frame's row"), Still.Mp4Frame),
				Still.RowJson.Contains(FString::Printf(TEXT("_frame_%04d.png"), Still.Mp4Frame)));
			TestTrue(FString::Printf(TEXT("the still of mp4 frame %d names no PNG of the run's, as none is kept"), Still.Mp4Frame), Still.RunFrameFile.IsEmpty());
		}
	}
	Service.Shutdown();

	FPlayCheckBurstResult Backfill;
	if (RunPostprocess(*this, FPaths::GetPath(Run.Result.ManifestPath), Backfill))
	{
		TestTrue(FString::Printf(TEXT("the backfill succeeded (%s)"), *Backfill.FailureReason), Backfill.bSuccess && Backfill.FrameCount == FrameCount);
		CheckFramePngs(*this, Run, FrameCount, Size);
		const TSharedPtr<FJsonObject> After = LoadJson(Run.Result.ManifestPath);
		const TArray<TSharedPtr<FJsonValue>>* FramesAfter = nullptr;
		TestTrue(TEXT("the backfilled manifest lists every frame"), After.IsValid() && After->TryGetArrayField(TEXT("frames"), FramesAfter) && FramesAfter->Num() == FrameCount);
		TestTrue(TEXT("and says they were decoded from the mp4"), After.IsValid() && After->GetStringField(TEXT("stills_pixels")) == TEXT("mp4"));
	}
	return true;
}

// Filmed with stills none, a Fixed run keeps its mp4 and its rows alone, at an odd size too: the frames a backfill writes
// back are the size that was filmed, not the mp4's padded one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsCaptureNoneTest,
	"PlayCheck.Stills.Capture.NoneKeepsOnlyTheMp4AndItsRows", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsCaptureNoneTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	AddExpectedMessagePlain(TEXT("which has no game viewport"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FString Tag = TEXT("playcheck_stills_none_test");
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*(FPaths::ProjectSavedDir() / TEXT("Capture") / Tag), false, true); };
	constexpr int32 FrameCount = 15;
	const FIntPoint Size(321, 181);
	const FIntPoint PaddedSize(322, 182);
	FFilmedRun Run;
	if (!FilmNumberedRun(*this, Tag, EPlayCheckBurstStills::None, Size, FrameCount, [](const FString&) {}, Run))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("the run succeeded (%s)"), *Run.Result.FailureReason), Run.Result.bSuccess);
	TestEqual(TEXT("the mp4 holds the footage"), Run.Result.Mp4Status, FString(TEXT("ok")));
	TestEqual(TEXT("frame PNGs left in the run's folder"), ListFramePngs(Run.Directory).Num(), 0);
	TestEqual(TEXT("contact sheets"), Run.Result.ContactSheetPaths.Num(), 0);
	TestTrue(TEXT("and no overview"), Run.Result.OverviewSheetPath.IsEmpty());
	TestEqual(TEXT("PNGs of any kind in the run's folder"), ListFiles(Run.Directory).FilterByPredicate([](const FString& Path) { return Path.EndsWith(TEXT(".png")); }).Num(), 0);

	const TArray<TSharedPtr<FJsonValue>>* Frames = nullptr;
	TestTrue(TEXT("frames[] is empty"), Run.Manifest->TryGetArrayField(TEXT("frames"), Frames) && Frames->IsEmpty());
	TestEqual(TEXT("stills is as asked"), Run.Manifest->GetStringField(TEXT("stills")), FString(TEXT("none")));
	TestTrue(TEXT("stills_pixels is null: the manifest publishes no frame and no sheet"), Run.Manifest->HasTypedField<EJson::Null>(TEXT("stills_pixels")));
	TestEqual(TEXT("frame_size is the size filmed"), ReadSizeField(*Run.Manifest, TEXT("frame_size")), Size);
	TestEqual(TEXT("capture_frame_size is the size filmed"), ReadSizeField(*Run.Manifest, TEXT("capture_frame_size")), Size);
	TestEqual(TEXT("mp4_size is the size filmed padded to even sides"), ReadSizeField(*Run.Manifest, TEXT("mp4_size")), PaddedSize);
	CheckRowsNameEveryFrame(*this, Run, FrameCount);

	FPlayCheckBurstResult Backfill;
	if (RunPostprocess(*this, FPaths::GetPath(Run.Result.ManifestPath), Backfill))
	{
		TestTrue(FString::Printf(TEXT("the backfill succeeded (%s)"), *Backfill.FailureReason), Backfill.bSuccess && Backfill.FrameCount == FrameCount);
		CheckFramePngs(*this, Run, FrameCount, Size);
		const TSharedPtr<FJsonObject> After = LoadJson(Run.Result.ManifestPath);
		if (TestTrue(TEXT("the backfilled manifest reads back"), After.IsValid()))
		{
			TestEqual(TEXT("backfilled: frame_size is still the size filmed"), ReadSizeField(*After, TEXT("frame_size")), Size);
			TestEqual(TEXT("backfilled: capture_frame_size is still the size filmed"), ReadSizeField(*After, TEXT("capture_frame_size")), Size);
			TestEqual(TEXT("backfilled: mp4_size is unchanged"), ReadSizeField(*After, TEXT("mp4_size")), PaddedSize);
			TestEqual(TEXT("backfilled: stills_pixels says the frames were decoded from the mp4"), After->GetStringField(TEXT("stills_pixels")), FString(TEXT("mp4")));
			TestEqual(TEXT("backfilled: stills is republished as filmed"), After->GetStringField(TEXT("stills")), FString(TEXT("none")));
		}
		TestTrue(TEXT("backfilled: sheets are composed from the frames written back"), !Backfill.ContactSheetPaths.IsEmpty());
	}
	return true;
}

// Stills auto keeps every frame PNG; and stills sheets keeps them too when the mp4 did not come out whole, since they
// are then the only footage.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsCaptureKeepsFramesTest,
	"PlayCheck.Stills.Capture.FramePngsStayWithAutoOrWithoutAnOkMp4", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsCaptureKeepsFramesTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddWarning(SkippedWithoutMediaFoundation);
		return true;
	}
	AddExpectedMessagePlain(TEXT("which has no game viewport"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	const FString AutoTag = TEXT("playcheck_stills_auto_test");
	const FString BlockedTag = TEXT("playcheck_stills_blocked_mp4_test");
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*(FPaths::ProjectSavedDir() / TEXT("Capture") / AutoTag), false, true);
		IFileManager::Get().DeleteDirectory(*(FPaths::ProjectSavedDir() / TEXT("Capture") / BlockedTag), false, true);
	};
	constexpr int32 FrameCount = 12;
	const FIntPoint Size(Width, Height);

	FFilmedRun Auto;
	if (!FilmNumberedRun(*this, AutoTag, EPlayCheckBurstStills::Auto, Size, FrameCount, [](const FString&) {}, Auto))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("auto: the run succeeded (%s)"), *Auto.Result.FailureReason), Auto.Result.bSuccess && Auto.Result.Mp4Status == TEXT("ok"));
	const TArray<TSharedPtr<FJsonValue>>* AutoFrames = nullptr;
	TestTrue(TEXT("auto: frames[] lists every frame"), Auto.Manifest->TryGetArrayField(TEXT("frames"), AutoFrames) && AutoFrames->Num() == FrameCount);
	TestEqual(TEXT("auto: stills_pixels"), Auto.Manifest->GetStringField(TEXT("stills_pixels")), FString(TEXT("capture")));
	CheckFramePngs(*this, Auto, FrameCount, Size);
	CheckRowsNameEveryFrame(*this, Auto, FrameCount);

	// A folder has the name the mp4 is published under, so the encode cannot finish.
	AddExpectedMessagePlain(TEXT("MoveFile was unable to move"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
	AddExpectedMessagePlain(TEXT("Error moving file"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("could not move the finished encode over"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
	AddExpectedMessagePlain(TEXT("kept the finished but unpublished"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	FFilmedRun Blocked;
	const auto BlockMp4 = [&BlockedTag](const FString& Directory)
	{
		IFileManager::Get().MakeDirectory(*(Directory / (BlockedTag + TEXT(".mp4"))), /*Tree=*/true);
	};
	if (!FilmNumberedRun(*this, BlockedTag, EPlayCheckBurstStills::Sheets, Size, FrameCount, BlockMp4, Blocked))
	{
		return false;
	}
	TestNotEqual(TEXT("blocked: the mp4 did not come out whole"), Blocked.Result.Mp4Status, FString(TEXT("ok")));
	const TArray<TSharedPtr<FJsonValue>>* BlockedFrames = nullptr;
	TestTrue(TEXT("blocked: frames[] lists every frame though stills sheets was asked for"),
		Blocked.Manifest->TryGetArrayField(TEXT("frames"), BlockedFrames) && BlockedFrames->Num() == FrameCount);
	TestEqual(TEXT("blocked: stills is as asked"), Blocked.Manifest->GetStringField(TEXT("stills")), FString(TEXT("sheets")));
	TestEqual(TEXT("blocked: stills_pixels"), Blocked.Manifest->GetStringField(TEXT("stills_pixels")), FString(TEXT("capture")));
	CheckFramePngs(*this, Blocked, FrameCount, Size);
	return true;
}

// A Realtime run that samples no still lists its frames from its mp4: every sample_every-th mp4 frame, named as a
// recorder names its stills, each with the readings of the mp4 frame it shows and none of its neighbour's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStillsRealtimeRowsTest,
	"PlayCheck.Stills.Capture.RealtimeRowsComeFromTheMp4", PlayCheckStillsTest::Flags)

bool FPlayCheckStillsRealtimeRowsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStillsTest;
	IConsoleVariable* const FromMp4 = IConsoleManager::Get().FindConsoleVariable(TEXT("capture.StillsFromMp4"));
	if (!TestNotNull(TEXT("capture.StillsFromMp4 exists"), FromMp4))
	{
		return false;
	}
	const int32 FromMp4Before = FromMp4->GetInt();
	ON_SCOPE_EXIT { FromMp4->Set(FromMp4Before, ECVF_SetByCode); };
	FromMp4->Set(0, ECVF_SetByCode);
	TestTrue(TEXT("stills sheets takes its rows from the mp4"), FPlayCheckBurstManager::TakesRealtimeStillsFromMp4(EPlayCheckBurstStills::Sheets));
	TestFalse(TEXT("stills none takes no rows"), FPlayCheckBurstManager::TakesRealtimeStillsFromMp4(EPlayCheckBurstStills::None));
	TestFalse(TEXT("stills auto samples its stills while recording"), FPlayCheckBurstManager::TakesRealtimeStillsFromMp4(EPlayCheckBurstStills::Auto));
	FromMp4->Set(1, ECVF_SetByCode);
	TestTrue(TEXT("stills auto under capture.StillsFromMp4 takes its rows from the mp4"), FPlayCheckBurstManager::TakesRealtimeStillsFromMp4(EPlayCheckBurstStills::Auto));
	TestFalse(TEXT("which leaves stills none as it is"), FPlayCheckBurstManager::TakesRealtimeStillsFromMp4(EPlayCheckBurstStills::None));

	// Forty mp4 frames; frame 6 has no readings, frame 12 no engine frame, frame 18 no present clock.
	FPlayCheckFilmedClient Client;
	for (int32 Frame = 0; Frame < ClipFrameCount; ++Frame)
	{
		FPlayCheckMp4Frame& Mp4Frame = Client.RealtimeMp4Frames.AddDefaulted_GetRef();
		Mp4Frame.TimeHns = static_cast<int64>(Frame) * 10000000 / Fps;
		Mp4Frame.DurationHns = 10000000 / Fps;
		Mp4Frame.EngineFrame = Frame == 12 ? -1 : RowEngineFrame(Frame);
		Mp4Frame.WallClockSeconds = Frame == 18 ? -1.0 : 5000.0 + Frame;
		if (Frame != 6)
		{
			FPlayCheckFrameReadings Readings;
			Readings.WorldElapsedTime = RowWorldElapsed(Frame);
			Readings.WorldTickCounter = 300 + Frame;
			Readings.EngineClock.EngineFrame = RowEngineFrame(Frame);
			Mp4Frame.Readings = Readings;
		}
	}
	// What a recorder that sampled stills would have left is replaced.
	Client.CapturedFrameFilenames = { TEXT("stale.png") };
	FPlayCheckBurstManager::ListRealtimeStillsFromMp4(Client, TEXT("clip"), TEXT("20260102-030405"), SheetsStride);

	const int32 StillCount = (ClipFrameCount + SheetsStride - 1) / SheetsStride;
	TestTrue(TEXT("the client's stills are marked as the mp4's"), Client.bStillsFromMp4);
	TestFalse(TEXT("and as not yet written"), Client.bMp4StillsWritten);
	TestEqual(TEXT("frames the client delivered"), Client.DeliveredFrameCount, StillCount);
	if (TestEqual(TEXT("stills to write from the mp4"), Client.Mp4Stills.Num(), StillCount) && TestEqual(TEXT("frames listed"), Client.CapturedFrameFilenames.Num(), StillCount))
	{
		for (int32 Still = 0; Still < StillCount; ++Still)
		{
			const int32 Frame = Still * SheetsStride;
			const FString Name = RunFrameName(Still);
			TestEqual(FString::Printf(TEXT("still %d is named as a recorder names it"), Still), Client.Mp4Stills[Still].Filename, Name);
			TestEqual(FString::Printf(TEXT("still %d is mp4 frame %d"), Still, Frame), Client.Mp4Stills[Still].Mp4Frame, Frame);
			TestEqual(FString::Printf(TEXT("frame %d listed is still %d"), Still, Still), Client.CapturedFrameFilenames[Still], Name);
			const TPair<double, int32>* const Timing = Client.CapturedFrameTimingsByFilename.Find(Name);
			const double* const WallClock = Client.CapturedFrameWallClockByFilename.Find(Name);
			const int64* const EngineFrame = Client.RealtimeStillEngineFrameByFilename.Find(Name);
			if (Frame == 6)
			{
				TestTrue(TEXT("the still of the frame without readings keeps its sentinels"), Timing == nullptr && !Client.CapturedFrameEngineClockByFilename.Contains(Name));
			}
			else
			{
				TestTrue(FString::Printf(TEXT("still %d carries mp4 frame %d's world clock"), Still, Frame),
					Timing != nullptr && FMath::IsNearlyEqual(Timing->Key, RowWorldElapsed(Frame), 1.0e-9) && Timing->Value == 300 + Frame);
			}
			TestTrue(FString::Printf(TEXT("still %d carries mp4 frame %d's present clock, or none where it has none"), Still, Frame),
				Frame == 18 ? WallClock == nullptr : WallClock != nullptr && *WallClock == 5000.0 + Frame);
			TestTrue(FString::Printf(TEXT("still %d carries mp4 frame %d's engine frame, or none where it has none"), Still, Frame),
				Frame == 12 ? EngineFrame == nullptr : EngineFrame != nullptr && *EngineFrame == RowEngineFrame(Frame));
		}
	}

	FPlayCheckFilmedClient EveryFrame;
	EveryFrame.RealtimeMp4Frames.SetNum(5);
	FPlayCheckBurstManager::ListRealtimeStillsFromMp4(EveryFrame, TEXT("clip"), TEXT("20260102-030405"), 0);
	TestEqual(TEXT("a sample_every below 1 takes every frame"), EveryFrame.Mp4Stills.Num(), 5);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

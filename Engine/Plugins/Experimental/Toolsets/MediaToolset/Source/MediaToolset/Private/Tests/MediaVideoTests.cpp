// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "MediaTestUtils.h"
#include "MediaToolset.h"
#include "MediaToolsetInternal.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Tasks/Task.h"
#include "ToolsetRegistry/ToolCallAsyncResultImageArray.h"
#include "UObject/StrongObjectPtr.h"
#include "Video/VideoFrameReader.h"
#include "Video/VideoInternal.h"

#if WITH_EDITOR
#include "FileSystemToolset.h"
#endif

#if MEDIATOOLSET_WITH_MEDIA_FOUNDATION
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <mfapi.h>
#include <mfidl.h>
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"
#include "Microsoft/COMPointer.h"
#endif

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MediaToolset::Tests
{
	struct FReaderState
	{
		int32 Created = 0;
		int32 Destroyed = 0;
		int32 Opens = 0;
		int32 Decodes = 0;
		bool bFailOpen = false;
		bool bFailDecode = false;
		bool bDuplicateTimes = false;
		FString OpenedPath;
	};

	class FFakeVideoReader final : public Private::IVideoFrameReader
	{
	public:
		explicit FFakeVideoReader(const TSharedRef<FReaderState>& InState)
			: State(InState)
		{
			++State->Created;
			Info.DurationSeconds = 6;
			Info.Dimensions = FIntPoint(2, 2);
			Info.FrameRate = 30;
			Info.FrameCount = 180;
		}

		virtual ~FFakeVideoReader() override
		{
			++State->Destroyed;
		}

		virtual bool Open(const FString& Path, FString& OutError) override
		{
			++State->Opens;
			State->OpenedPath = Path;
			if (State->bFailOpen)
			{
				OutError = TEXT("Test open failure.");
				return false;
			}
			return true;
		}

		virtual const Private::FVideoFileInfo& GetInfo() const override
		{
			return Info;
		}

		virtual bool ReadFrameAt(
			double Time,
			FImage& OutImage,
			double& OutActualTime,
			FString& OutError) override
		{
			++State->Decodes;
			if (State->bFailDecode)
			{
				OutError = TEXT("Test decode failure.");
				return false;
			}
			OutActualTime = State->bDuplicateTimes ? 0.0 : Time;
			OutImage.Init(2, 2, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
			for (uint8& Byte : OutImage.RawData)
			{
				Byte = 255;
			}
			return true;
		}

	private:
		TSharedRef<FReaderState> State;
		Private::FVideoFileInfo Info;
	};
}

BEGIN_DEFINE_SPEC(FMediaVideoRequestSpec, "AIAssistant.Toolsets.MediaToolset.Requests",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::ProductFilter)
	TSharedPtr<UE::MediaToolset::Tests::FReaderState> State;
END_DEFINE_SPEC(FMediaVideoRequestSpec)

void FMediaVideoRequestSpec::Define()
{
	BeforeEach([this]()
	{
		TestTrue(TEXT("Initially idle"), UE::MediaToolset::Private::AreRequestsIdle());
		State = MakeShared<UE::MediaToolset::Tests::FReaderState>();
		UE::MediaToolset::Private::SetVideoReaderFactoryForTesting([State = State.ToSharedRef()]() -> TUniquePtr<UE::MediaToolset::Private::IVideoFrameReader>
		{
			return MakeUnique<UE::MediaToolset::Tests::FFakeVideoReader>(State);
		});
	});
	AfterEach([this]()
	{
		TestTrue(TEXT("No recurring work"), UE::MediaToolset::Private::AreRequestsIdle());
		TestEqual(TEXT("All readers destroyed"), State->Destroyed, State->Created);
		UE::MediaToolset::Private::SetVideoReaderFactoryForTesting({});
		State.Reset();
	});

	It("Does no video work on dispatch and decodes at most one frame per ticker callback.", [this]()
	{
		TStrongObjectPtr<UToolCallAsyncResultImageArray> Result(UMediaToolset::SkimVideo(TEXT("example.mp4"), 3));
		TestEqual(TEXT("No eager reader"), State->Created, 0);
		TestFalse(TEXT("Pending"), Result->bIsComplete);
		FTSTicker::GetCoreTicker().Tick(0.01f);
		TestEqual(TEXT("One reader opened"), State->Opens, 1);
		TestEqual(TEXT("Opening does not decode"), State->Decodes, 0);
		// No render frame or GFrameCounter progression is required.
		for (int32 Index = 1; Index <= 3; ++Index)
		{
			FTSTicker::GetCoreTicker().Tick(0.01f);
			TestEqual(TEXT("One decode per tick"), State->Decodes, Index);
			TestFalse(TEXT("Cleanup still pending"), Result->bIsComplete);
		}
		FTSTicker::GetCoreTicker().Tick(0.01f);
		TestTrue(TEXT("Complete"), Result->bIsComplete);
		TestTrue(TEXT("Successful"), Result->Error.IsEmpty());
		TestEqual(TEXT("Three images"), Result->Value.Num(), 3);
		TestEqual(TEXT("Reader destroyed before completion"), State->Destroyed, 1);
		FTSTicker::GetCoreTicker().Tick(0.01f);
		TestEqual(TEXT("No idle decodes"), State->Decodes, 3);
	});

	It("Rejects concurrent videos and releases admission on completion.", [this]()
	{
		TStrongObjectPtr<UToolCallAsyncResultMediaVideoInfo> First(UMediaToolset::GetVideoInfo(TEXT("first.mp4")));
		TStrongObjectPtr<UToolCallAsyncResultMediaVideoInfo> Busy(UMediaToolset::GetVideoInfo(TEXT("second.mp4")));
		TestTrue(TEXT("Busy completes immediately"), Busy->bIsComplete);
		TestTrue(TEXT("Busy error"), Busy->Error.Contains(TEXT("already running")));
		if (!UE::MediaToolset::Tests::WaitForCompletion(*this, First.Get()))
		{
			return;
		}
		TestEqual(TEXT("Metadata width"), First->Value.Width, 2);
		TestEqual(TEXT("No metadata decode"), State->Decodes, 0);
		TStrongObjectPtr<UToolCallAsyncResultMediaVideoInfo> Next(UMediaToolset::GetVideoInfo(TEXT("second.mp4")));
		UE::MediaToolset::Tests::WaitForCompletion(*this, Next.Get());
		TestTrue(TEXT("Follow-up succeeds"), Next->Error.IsEmpty());
		TestEqual(TEXT("Fresh reader for follow-up"), State->Created, 2);
	});

#if WITH_EDITOR
	It("Captures the legacy working directory before the first video tick.", [this]()
	{
		const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
		TStrongObjectPtr<UToolCallAsyncResultMediaVideoInfo> Result;
		{
			UE::FileSystemToolset::FScopedWorkingDirectory Scope(Directory);
			Result.Reset(UMediaToolset::GetVideoInfo(TEXT("example.mp4")));
		}
		UE::MediaToolset::Tests::WaitForCompletion(*this, Result.Get());
		TestTrue(TEXT("Captured absolute path"), FPaths::IsSamePath(State->OpenedPath, FPaths::Combine(Directory, TEXT("example.mp4"))));
	});

#endif

	It("Deduplicates consecutive presentation times.", [this]()
	{
		State->bDuplicateTimes = true;
		TStrongObjectPtr<UToolCallAsyncResultImageArray> Result(UMediaToolset::SampleFrames(TEXT("example.mp4"), 0, 6, 3));
		UE::MediaToolset::Tests::WaitForCompletion(*this, Result.Get());
		TestEqual(TEXT("All requested times decoded"), State->Decodes, 3);
		TestEqual(TEXT("One image returned"), Result->Value.Num(), 1);
		if (!Result->Value.IsEmpty())
		{
			TestEqual(TEXT("Actual time label"), Result->Value[0].Label.Get(FString()), FString(TEXT("t=0.000s")));
		}
	});

	It("Destroys an active reader and publishes cancellation during shutdown.", [this]()
	{
		TStrongObjectPtr<UToolCallAsyncResultImageArray> Result(UMediaToolset::SkimVideo(TEXT("example.mp4"), 3));
		FTSTicker::GetCoreTicker().Tick(0.01f);
		TestEqual(TEXT("Reader open"), State->Opens, 1);
		UE::MediaToolset::Private::ShutdownRequests();
		ON_SCOPE_EXIT
		{
			UE::MediaToolset::Private::InitializeRequests();
		};
		TestTrue(TEXT("Canceled result published"), Result->bIsComplete && Result->Error.Contains(TEXT("canceled")));
		TestEqual(TEXT("Reader destroyed"), State->Destroyed, 1);
		TestEqual(TEXT("No decode after shutdown"), State->Decodes, 0);
	});

	for (bool bCancelBeforeOpen : {true, false})
	{
		It(bCancelBeforeOpen ? TEXT("Cancels without creating a reader.") : TEXT("Cancels between frame steps."), [this, bCancelBeforeOpen]()
		{
			TStrongObjectPtr<UToolCallAsyncResultImageArray> Result(UMediaToolset::SkimVideo(TEXT("example.mp4"), 3));
			UE::AsyncFunctionResult::FAsyncFunctionResultContext Context;
			TSharedRef<UE::Tasks::FCancellationToken> Cancellation = MakeShared<UE::Tasks::FCancellationToken>();
			Context.CancellationToken = Cancellation;
			Result->SetToolCallContext(Context);
			if (!bCancelBeforeOpen)
			{
				FTSTicker::GetCoreTicker().Tick(0.01f);
				FTSTicker::GetCoreTicker().Tick(0.01f);
			}
			Cancellation->Cancel();
			UE::MediaToolset::Tests::WaitForCompletion(*this, Result.Get());
			TestTrue(TEXT("Cancellation error"), Result->Error.Contains(TEXT("canceled")));
			TestEqual(TEXT("No extra decodes"), State->Decodes, bCancelBeforeOpen ? 0 : 1);
			TestTrue(TEXT("No partial results"), Result->Value.IsEmpty());
		});
	}

	for (bool bFailOpen : {true, false})
	{
		It(bFailOpen ? TEXT("Cleans up an open failure.") : TEXT("Cleans up a decode failure."), [this, bFailOpen]()
		{
			State->bFailOpen = bFailOpen;
			State->bFailDecode = !bFailOpen;
			TStrongObjectPtr<UToolCallAsyncResultImageArray> Result(UMediaToolset::SkimVideo(TEXT("example.mp4"), 3));
			UE::MediaToolset::Tests::WaitForCompletion(*this, Result.Get());
			TestTrue(TEXT("Original error"), Result->Error.Contains(bFailOpen ? TEXT("open failure") : TEXT("decode failure")));
			TestEqual(TEXT("Reader released"), State->Destroyed, 1);
		});
	}
}

BEGIN_DEFINE_SPEC(FVideoSamplingSpec, "AIAssistant.Toolsets.MediaToolset.Sampling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::ProductFilter)
END_DEFINE_SPEC(FVideoSamplingSpec)

void FVideoSamplingSpec::Define()
{
	It("Uses midpoint spacing and clamps counts.", [this]()
	{
		TArray<double> Times;
		FString Error;
		TestTrue(TEXT("Valid range"), UE::MediaToolset::Private::MakeSampleTimes(0, 6, 6, 30, 3, Times, Error));
		TestEqual(TEXT("Midpoints"), Times, TArray<double>({1, 3, 5}));
		TestTrue(TEXT("Large count"), UE::MediaToolset::Private::MakeSampleTimes(0, 6, 6, 30, 100, Times, Error));
		TestEqual(TEXT("Count capped"), Times.Num(), 30);
		TestTrue(TEXT("Small count"), UE::MediaToolset::Private::MakeSampleTimes(0, 6, 6, 30, 0, Times, Error));
		TestEqual(TEXT("At least one frame"), Times, TArray<double>({3}));
	});

	It("Clamps time ranges and limits short clips to touched frames.", [this]()
	{
		TArray<double> Times;
		FString Error;
		TestTrue(TEXT("Clamped range"), UE::MediaToolset::Private::MakeSampleTimes(-2, 9, 6, 30, 3, Times, Error));
		TestEqual(TEXT("Clamped midpoints"), Times, TArray<double>({1, 3, 5}));
		TestTrue(TEXT("Sub-frame range"), UE::MediaToolset::Private::MakeSampleTimes(0.01, 0.02, 6, 30, 12, Times, Error));
		TestEqual(TEXT("Single frame"), Times.Num(), 1);
		TestTrue(TEXT("Unknown metadata"), UE::MediaToolset::Private::MakeSampleTimes(0, 6, 0, 0, 3, Times, Error));
		TestEqual(TEXT("Unknown rate retains count"), Times.Num(), 3);
	});

	It("Rejects empty, reversed, outside and non-finite ranges.", [this]()
	{
		TArray<double> Times;
		FString Error;
		for (const TPair<double, double>& Range : TArray<TPair<double, double>>{
			{2, 2}, {3, 2}, {7, 8}, {-2, -1}, {0, std::numeric_limits<double>::infinity()},
			{std::numeric_limits<double>::quiet_NaN(), 2}})
		{
			TestFalse(TEXT("Invalid range"), UE::MediaToolset::Private::MakeSampleTimes(Range.Key, Range.Value, 6, 30, 3, Times, Error));
			TestFalse(TEXT("Error supplied"), Error.IsEmpty());
			TestTrue(TEXT("No sample times"), Times.IsEmpty());
		}
		TestFalse(TEXT("Timestamp overflow"), UE::MediaToolset::Private::MakeSampleTimes(0, 1e15, 0, 0, 3, Times, Error));
	});

	It("Checks the accessed span rather than a packed image size.", [this]()
	{
		using UE::MediaToolset::Private::IsFrameBufferRangeValid;
		TestTrue(TEXT("Packed"), IsFrameBufferRangeValid(16, 0, 8, FIntPoint(2, 2)));
		TestTrue(TEXT("Padded"), IsFrameBufferRangeValid(24, 0, 16, FIntPoint(2, 2)));
		TestTrue(TEXT("Bottom up"), IsFrameBufferRangeValid(24, 16, -16, FIntPoint(2, 2)));
		TestTrue(TEXT("Offset scanline"), IsFrameBufferRangeValid(28, 4, 16, FIntPoint(2, 2)));
		TestFalse(TEXT("Padded short"), IsFrameBufferRangeValid(16, 0, 16, FIntPoint(2, 2)));
		TestFalse(TEXT("Bottom up short"), IsFrameBufferRangeValid(24, 8, -16, FIntPoint(2, 2)));
		TestFalse(TEXT("Negative dimensions"), IsFrameBufferRangeValid(16, 0, 8, FIntPoint(-1, 2)));
		TestFalse(TEXT("Offset beyond end"), IsFrameBufferRangeValid(16, 17, 8, FIntPoint(2, 2)));
		TestFalse(TEXT("Overlapping rows"), IsFrameBufferRangeValid(16, 0, 4, FIntPoint(2, 2)));
		TestFalse(TEXT("Pitch minimum"), IsFrameBufferRangeValid(16, 0, MIN_int32, FIntPoint(2, 2)));
		TestTrue(TEXT("No final-row padding needed"), IsFrameBufferRangeValid(8, 0, 16, FIntPoint(2, 1)));
	});
}

BEGIN_DEFINE_SPEC(FMp4EditListSpec, "AIAssistant.Toolsets.MediaToolset.EditList",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::ProductFilter)
	FString TemporaryDirectory;

	FString WriteFixture(const TCHAR* Name, const TArray<uint8>& Bytes)
	{
		const FString Path = FPaths::Combine(TemporaryDirectory, Name);
		TestTrue(TEXT("Fixture written"), FFileHelper::SaveArrayToFile(Bytes, *Path));
		return Path;
	}
END_DEFINE_SPEC(FMp4EditListSpec)

void FMp4EditListSpec::Define()
{
	BeforeEach([this]()
	{
		TemporaryDirectory = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Temp"), FGuid::NewGuid().ToString()));
		TestTrue(TEXT("Temporary directory"), IFileManager::Get().MakeDirectory(*TemporaryDirectory, true));
	});
	AfterEach([this]()
	{
		IFileManager::Get().DeleteDirectory(*TemporaryDirectory, false, true);
	});

	It("Reads the reordering delay the authored fixture declares.", [this]()
	{
		// The fixture is encoded with B-frames, so its composition times start a
		// couple of frames in and an edit list carries presentation back to zero.
		const FString Path = WriteFixture(TEXT("five.mp4"), UE::MediaToolset::Tests::GetFiveColorVideo());
		TestEqual(TEXT("Offset"),
			UE::MediaToolset::Private::ReadMp4VideoPresentationOffsetSeconds(Path), 0.4, 0.0005);
	});

	It("Reports no offset for input it cannot take one from.", [this]()
	{
		// Each of these must answer zero rather than fail: the caller applies the
		// result unconditionally, so a guess would introduce the skew it removes.
		TestEqual(TEXT("Missing file"),
			UE::MediaToolset::Private::ReadMp4VideoPresentationOffsetSeconds(
				FPaths::Combine(TemporaryDirectory, TEXT("absent.mp4"))), 0.0);

		const FString EmptyPath = WriteFixture(TEXT("empty.mp4"), TArray<uint8>());
		TestEqual(TEXT("Empty file"),
			UE::MediaToolset::Private::ReadMp4VideoPresentationOffsetSeconds(EmptyPath), 0.0);

		const FString NotMediaPath = WriteFixture(TEXT("notmedia.txt"),
			TArray<uint8>({'h', 'e', 'l', 'l', 'o', ' ', 'w', 'o', 'r', 'l', 'd'}));
		TestEqual(TEXT("Not a container"),
			UE::MediaToolset::Private::ReadMp4VideoPresentationOffsetSeconds(NotMediaPath), 0.0);

		const FString CorruptPath = WriteFixture(TEXT("corrupt.mp4"), UE::MediaToolset::Tests::GetCorruptVideo());
		TestEqual(TEXT("Corrupt container"),
			UE::MediaToolset::Private::ReadMp4VideoPresentationOffsetSeconds(CorruptPath), 0.0);
	});

	It("Does not walk past a box that claims more bytes than it has.", [this]()
	{
		// A truncated moov is the shape a malformed file most often takes, and the
		// parser has to refuse it rather than read a length out of neighbouring bytes.
		TArray<uint8> Truncated = UE::MediaToolset::Tests::GetFiveColorVideo();

		// The cut has to land inside moov so its header survives claiming more bytes than
		// remain, which is the bounds check under test. Halving the fixture instead lands in
		// mdat and drops moov entirely, which the parser refuses for the unrelated reason
		// that there is nothing left to find.
		int32 MoovHeaderStart = INDEX_NONE;
		for (int32 Index = 4; Index + 4 <= Truncated.Num(); ++Index)
		{
			if (Truncated[Index] == 'm' && Truncated[Index + 1] == 'o'
				&& Truncated[Index + 2] == 'o' && Truncated[Index + 3] == 'v')
			{
				MoovHeaderStart = Index - 4;
				break;
			}
		}
		if (!TestTrue(TEXT("Fixture carries a moov box"), MoovHeaderStart != INDEX_NONE))
		{
			return;
		}
		Truncated.SetNum(MoovHeaderStart + 16);
		const FString Path = WriteFixture(TEXT("truncated.mp4"), Truncated);
		TestEqual(TEXT("Offset"),
			UE::MediaToolset::Private::ReadMp4VideoPresentationOffsetSeconds(Path), 0.0);
	});
}

BEGIN_DEFINE_SPEC(FWindowsVideoFrameReaderSpec, "AIAssistant.Toolsets.MediaToolset.WindowsVideo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::ProductFilter)
	FString TemporaryDirectory;
	FString FiveColorPath;
END_DEFINE_SPEC(FWindowsVideoFrameReaderSpec)

void FWindowsVideoFrameReaderSpec::Define()
{
#if !MEDIATOOLSET_WITH_MEDIA_FOUNDATION
	It("Skips Media Foundation tests on non-Windows hosts.", [this]()
	{
		AddInfo(TEXT("Skipped: video decoding requires Windows Media Foundation."));
	});
#else
	BeforeEach([this]()
	{
		TemporaryDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Temp"), FGuid::NewGuid().ToString()));
		TestTrue(TEXT("Temporary directory"), IFileManager::Get().MakeDirectory(*TemporaryDirectory, true));
		FiveColorPath = FPaths::Combine(TemporaryDirectory, TEXT("five.mp4"));
		TestTrue(TEXT("Fixture written"), FFileHelper::SaveArrayToFile(UE::MediaToolset::Tests::GetFiveColorVideo(), *FiveColorPath));
	});
	AfterEach([this]()
	{
		IFileManager::Get().DeleteDirectory(*TemporaryDirectory, false, true);
	});

	It("Reports metadata and audio presence.", [this]()
	{
		TStrongObjectPtr<UToolCallAsyncResultMediaVideoInfo> Result(UMediaToolset::GetVideoInfo(FiveColorPath));
		if (UE::MediaToolset::Tests::WaitForCompletion(*this, Result.Get()))
		{
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestEqual(TEXT("Width"), Result->Value.Width, 256);
			TestEqual(TEXT("Height"), Result->Value.Height, 144);
			TestEqual(TEXT("Duration"), Result->Value.DurationSeconds, 5.0, 0.1);
			TestEqual(TEXT("FPS"), Result->Value.FrameRate, 5.0, 0.1);
			TestEqual(TEXT("Frame count"), Result->Value.FrameCount, int64(25));
			TestFalse(TEXT("No audio"), Result->Value.bHasAudio);
			TestTrue(TEXT("H264"), Result->Value.VideoCodec.Contains(TEXT("264")));
		}
		const FString AudioPath = FPaths::Combine(TemporaryDirectory, TEXT("audio.mp4"));
		TestTrue(TEXT("Audio fixture written"), FFileHelper::SaveArrayToFile(UE::MediaToolset::Tests::GetVideoWithAudio(), *AudioPath));
		Result.Reset(UMediaToolset::GetVideoInfo(AudioPath));
		if (UE::MediaToolset::Tests::WaitForCompletion(*this, Result.Get()))
		{
			TestEqual(TEXT("No audio error"), Result->Error, FString());
			TestTrue(TEXT("Audio present"), Result->Value.bHasAudio);
		}
	});

	It("Selects the covering frame for forward and backward seeks.", [this]()
	{
		TUniquePtr<UE::MediaToolset::Private::IVideoFrameReader> Reader = UE::MediaToolset::Private::IVideoFrameReader::Create();
		FString Error;
		if (!TestTrue(TEXT("Reader opened"), Reader->Open(FiveColorPath, Error)))
		{
			AddError(Error);
			return;
		}
		// Probed rather than assumed to be zero: a file whose leading frames are spent
		// priming the decoder delivers nothing before this, and which frame that is
		// belongs to the decoder, not the fixture.
		FImage FirstImage;
		double FirstFrameTime = 0;
		if (!TestTrue(TEXT("First frame decoded"), Reader->ReadFrameAt(0.0, FirstImage, FirstFrameTime, Error)))
		{
			AddError(Error);
			return;
		}

		const FColor Colors[] = {FColor::Red, FColor::Green, FColor::Blue, FColor::Yellow, FColor::White};
		for (double Time : {0.15, 0.95, 1.01, 2.5, 4.99, 1.95, -1.0, 99.0})
		{
			FImage Image;
			double ActualTime = 0;
			if (!TestTrue(TEXT("Frame decoded"), Reader->ReadFrameAt(Time, Image, ActualTime, Error)))
			{
				AddError(Error);
				continue;
			}
			TestEqual(TEXT("Decoded dimensions"), FIntPoint(Image.SizeX, Image.SizeY), FIntPoint(256, 144));
			const double ClampedTime = FMath::Clamp(Time, 0.0, 4.999);
			if (ClampedTime < FirstFrameTime)
			{
				TestEqual(TEXT("Answers an early request with the first frame"), ActualTime, FirstFrameTime, 0.001);
			}
			else
			{
				TestTrue(TEXT("Covers request"), ActualTime <= ClampedTime + 0.001 && ClampedTime - ActualTime < 0.201);
			}
			// Keyed off the frame returned rather than the time asked for: the bands are
			// a second wide, so the two disagree whenever the answer is not covering.
			// Keyed off the frame returned rather than the time asked for: the bands are a
			// second wide, and indexing from the first delivered frame cancels any offset.
			const FColor Pixel = Image.AsBGRA8()[Image.SizeX * Image.SizeY / 2];
			const FColor Expected = Colors[FMath::Clamp(FMath::FloorToInt32(ActualTime - FirstFrameTime), 0, 4)];
			TestTrue(TEXT("Frame color"), FMath::Abs(int32(Pixel.R) - Expected.R) <= 8 && FMath::Abs(int32(Pixel.G) - Expected.G) <= 8 && FMath::Abs(int32(Pixel.B) - Expected.B) <= 8);
			TestEqual(TEXT("Opaque alpha"), Pixel.A, uint8(255));
		}
	});

	It("Opens literal filenames containing URL-reserved characters.", [this]()
	{
		for (const TCHAR* Name : {TEXT("take #2.mp4"), TEXT("take 100%.mp4"), TEXT("take %23.mp4")})
		{
			const FString Path = FPaths::Combine(TemporaryDirectory, Name);
			TestTrue(TEXT("Fixture written"), FFileHelper::SaveArrayToFile(UE::MediaToolset::Tests::GetFiveColorVideo(), *Path));
			TStrongObjectPtr<UToolCallAsyncResultImageArray> Result(UMediaToolset::SampleFrames(Path, 0, 1, 1));
			if (UE::MediaToolset::Tests::WaitForCompletion(*this, Result.Get()))
			{
				TestEqual(TEXT("No error"), Result->Error, FString());
				TestEqual(TEXT("Frame returned"), Result->Value.Num(), 1);
			}
		}
	});

	It("Samples JPEGs without upscaling and clamps output edge limits.", [this]()
	{
		IImageWrapperModule& ImageWrapper = FModuleManager::LoadModuleChecked<IImageWrapperModule>("ImageWrapper");
		for (const TPair<int32, FIntPoint>& Case : TArray<TPair<int32, FIntPoint>>{
			{1, FIntPoint(64, 36)}, {128, FIntPoint(128, 72)}, {1024, FIntPoint(256, 144)}})
		{
			TStrongObjectPtr<UToolCallAsyncResultImageArray> Result(UMediaToolset::SampleFrames(FiveColorPath, 0, 1, 1, Case.Key));
			if (!UE::MediaToolset::Tests::WaitForCompletion(*this, Result.Get()) || !TestEqual(TEXT("One frame"), Result->Value.Num(), 1))
			{
				continue;
			}
			TArray<uint8> Bytes;
			TestTrue(TEXT("Base64"), FBase64::Decode(Result->Value[0].Data, Bytes));
			FImage Image;
			if (TestTrue(TEXT("JPEG"), ImageWrapper.DecompressImage(Bytes.GetData(), Bytes.Num(), Image)))
			{
				TestEqual(TEXT("Dimensions"), FIntPoint(Image.SizeX, Image.SizeY), Case.Value);
			}
		}
	});

	It("Skims the full duration with presentation-time labels.", [this]()
	{
		TStrongObjectPtr<UToolCallAsyncResultImageArray> Result(UMediaToolset::SkimVideo(FiveColorPath, 5));
		if (UE::MediaToolset::Tests::WaitForCompletion(*this, Result.Get()) && TestEqual(TEXT("Five frames"), Result->Value.Num(), 5))
		{
			for (int32 Index = 0; Index < 5; ++Index)
			{
				TestEqual(TEXT("JPEG type"), Result->Value[Index].MimeType, FString(TEXT("image/jpeg")));
				TestEqual(TEXT("Covering timestamp"), Result->Value[Index].Label.Get(FString()), FString::Printf(TEXT("t=%d.400s"), Index));
			}
		}
	});

	It("Spends one ticker callback per decoded frame rather than batching them.", [this]()
	{
		// Counted against Media Foundation rather than the injected reader the Requests
		// specs use. The per-tick contract is what stops a skim freezing the host for its
		// whole duration, so the real decoder's stepping is what has to honour it.
		auto TicksToComplete = [this](int32 MaxFrames)
		{
			TStrongObjectPtr<UToolCallAsyncResultImageArray> Result(UMediaToolset::SkimVideo(FiveColorPath, MaxFrames));
			int32 Ticks = 0;
			const double Deadline = FPlatformTime::Seconds() + 30.0;
			while (!Result->bIsComplete && FPlatformTime::Seconds() < Deadline)
			{
				FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
				FTSTicker::GetCoreTicker().Tick(0.01f);
				++Ticks;
			}
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("Frames returned"), Result->Value.Num(), MaxFrames);
			return Ticks;
		};

		const int32 FewTicks = TicksToComplete(3);
		const int32 ManyTicks = TicksToComplete(12);
		AddInfo(FString::Printf(TEXT("Ticker callbacks: %d for three frames, %d for twelve."), FewTicks, ManyTicks));

		// Opening is a step of its own, so a request always costs at least one callback
		// more than the frames it decodes.
		TestTrue(TEXT("Three frames span more than three callbacks"), FewTicks > 3);
		TestTrue(TEXT("Twelve frames span more than twelve callbacks"), ManyTicks > 12);
		TestTrue(TEXT("Callbacks scale with the frames decoded"), ManyTicks - FewTicks >= 9);
	});

	It("Returns errors for corrupt, non-video and missing files.", [this]()
	{
		const FString CorruptPath = FPaths::Combine(TemporaryDirectory, TEXT("corrupt.mp4"));
		const FString TextPath = FPaths::Combine(TemporaryDirectory, TEXT("notes.txt"));
		TestTrue(TEXT("Corrupt fixture"), FFileHelper::SaveArrayToFile(UE::MediaToolset::Tests::GetCorruptVideo(), *CorruptPath));
		TestTrue(TEXT("Text fixture"), FFileHelper::SaveStringToFile(TEXT("Not a video"), *TextPath));
		for (const FString& Path : TArray<FString>{CorruptPath, TextPath, FPaths::Combine(TemporaryDirectory, TEXT("missing.mp4"))})
		{
			TStrongObjectPtr<UToolCallAsyncResultMediaVideoInfo> Result(UMediaToolset::GetVideoInfo(Path));
			if (UE::MediaToolset::Tests::WaitForCompletion(*this, Result.Get()))
			{
				TestFalse(TEXT("Metadata error"), Result->Error.IsEmpty());
			}
			TStrongObjectPtr<UToolCallAsyncResultImageArray> Skim(UMediaToolset::SkimVideo(Path));
			if (UE::MediaToolset::Tests::WaitForCompletion(*this, Skim.Get()))
			{
				TestFalse(TEXT("Skim error"), Skim->Error.IsEmpty());
				TestTrue(TEXT("No frames"), Skim->Value.IsEmpty());
			}
		}
	});
#endif
}

#if MEDIATOOLSET_WITH_MEDIA_FOUNDATION
namespace UE::MediaToolset::Tests
{
	// Hide IMF2DBuffer2 to exercise the packed fallback on current Windows versions.
	class FLegacyBuffer final : public IMFMediaBuffer, public IMF2DBuffer
	{
	public:
		FLegacyBuffer(IMFMediaBuffer* InBuffer, bool bInFailLength)
			: Buffer(InBuffer), bFailLength(bInFailLength)
		{
			Buffer2D.FromQueryInterface(IID_IMF2DBuffer, Buffer);
		}

		STDMETHODIMP QueryInterface(REFIID Id, void** OutObject) override
		{
			*OutObject = nullptr;
			if (Id == IID_IUnknown || Id == IID_IMFMediaBuffer)
			{
				*OutObject = static_cast<IMFMediaBuffer*>(this);
			}
			else if (Id == IID_IMF2DBuffer)
			{
				*OutObject = static_cast<IMF2DBuffer*>(this);
			}
			if (!*OutObject)
			{
				return E_NOINTERFACE;
			}
			AddRef();
			return S_OK;
		}

		STDMETHODIMP_(ULONG) AddRef() override
		{
			return ++References;
		}

		STDMETHODIMP_(ULONG) Release() override
		{
			const ULONG Remaining = --References;
			if (Remaining == 0)
			{
				delete this;
			}
			return Remaining;
		}

		STDMETHODIMP Lock(BYTE** Bytes, DWORD* MaximumLength, DWORD* CurrentLength) override
		{
			return Buffer->Lock(Bytes, MaximumLength, CurrentLength);
		}

		STDMETHODIMP Unlock() override
		{
			return Buffer->Unlock();
		}

		STDMETHODIMP GetCurrentLength(DWORD* Length) override
		{
			return Buffer->GetCurrentLength(Length);
		}

		STDMETHODIMP SetCurrentLength(DWORD Length) override
		{
			return Buffer->SetCurrentLength(Length);
		}

		STDMETHODIMP GetMaxLength(DWORD* Length) override
		{
			return Buffer->GetMaxLength(Length);
		}

		STDMETHODIMP Lock2D(BYTE** Scanline, LONG* Pitch) override
		{
			const HRESULT Result = Buffer2D->Lock2D(Scanline, Pitch);
			if (SUCCEEDED(Result))
			{
				++Locks;
			}
			return Result;
		}

		STDMETHODIMP Unlock2D() override
		{
			--Locks;
			return Buffer2D->Unlock2D();
		}

		STDMETHODIMP GetScanline0AndPitch(BYTE** Scanline, LONG* Pitch) override
		{
			return Buffer2D->GetScanline0AndPitch(Scanline, Pitch);
		}

		STDMETHODIMP IsContiguousFormat(BOOL* IsContiguous) override
		{
			return Buffer2D->IsContiguousFormat(IsContiguous);
		}

		STDMETHODIMP GetContiguousLength(DWORD* Length) override
		{
			return bFailLength ? E_FAIL : Buffer2D->GetContiguousLength(Length);
		}

		STDMETHODIMP ContiguousCopyTo(BYTE* Destination, DWORD Length) override
		{
			return Buffer2D->ContiguousCopyTo(Destination, Length);
		}

		STDMETHODIMP ContiguousCopyFrom(const BYTE* Source, DWORD Length) override
		{
			return Buffer2D->ContiguousCopyFrom(Source, Length);
		}

		int32 Locks = 0;

	private:
		ULONG References = 0;
		TComPtr<IMFMediaBuffer> Buffer;
		TComPtr<IMF2DBuffer> Buffer2D;
		bool bFailLength;
	};
}
#endif

BEGIN_DEFINE_SPEC(FVideoFrameCopySpec, "AIAssistant.Toolsets.MediaToolset.FrameCopy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::ProductFilter)
END_DEFINE_SPEC(FVideoFrameCopySpec)

void FVideoFrameCopySpec::Define()
{
#if !MEDIATOOLSET_WITH_MEDIA_FOUNDATION
	It("Skips Media Foundation buffer tests on non-Windows hosts.", [this]()
	{
		AddInfo(TEXT("Skipped: buffer-copy tests require Windows Media Foundation."));
	});
#else
	for (bool bBottomUp : {false, true})
	{
		for (bool bLegacy : {false, true})
		{
			It(FString::Printf(TEXT("Copies %s %s buffers without flipping rows."), bLegacy ? TEXT("legacy") : TEXT("bounded"), bBottomUp ? TEXT("bottom-up") : TEXT("top-down")), [this, bBottomUp, bLegacy]()
			{
				FString MediaFoundationError;
				if (!UE::MediaToolset::Private::IsMediaFoundationInstalled(MediaFoundationError))
				{
					AddInfo(MediaFoundationError);
					return;
				}
				if (!TestTrue(TEXT("MF startup"), SUCCEEDED(MFStartup(MF_VERSION))))
				{
					return;
				}
				ON_SCOPE_EXIT
				{
					MFShutdown();
				};
				TComPtr<IMFMediaBuffer> Buffer;
				if (!TestTrue(TEXT("2D buffer"), SUCCEEDED(MFCreate2DMediaBuffer(2, 2, MFVideoFormat_RGB32.Data1, bBottomUp, &Buffer))))
				{
					return;
				}
				TComPtr<IMF2DBuffer> Buffer2D;
				Buffer2D.FromQueryInterface(IID_IMF2DBuffer, Buffer);
				BYTE* Scanline = nullptr;
				LONG Pitch = 0;
				if (!TestTrue(TEXT("Lock"), SUCCEEDED(Buffer2D->Lock2D(&Scanline, &Pitch))))
				{
					return;
				}
				const FColor Top = FColor::Red;
				const FColor Bottom = FColor::Blue;
				FMemory::Memcpy(Scanline, &Top, sizeof(Top));
				FMemory::Memcpy(Scanline + Pitch, &Bottom, sizeof(Bottom));
				TestTrue(TEXT("Unlock"), SUCCEEDED(Buffer2D->Unlock2D()));
				if (bLegacy)
				{
					Buffer = new UE::MediaToolset::Tests::FLegacyBuffer(Buffer, false);
				}
				TComPtr<IMFSample> Sample;
				if (!TestTrue(TEXT("Sample"), SUCCEEDED(MFCreateSample(&Sample))))
				{
					return;
				}
				TestTrue(TEXT("Sample buffer"), SUCCEEDED(Sample->AddBuffer(Buffer)));
				FImage Image;
				FString Error;
				if (TestTrue(TEXT("Copy"), UE::MediaToolset::Private::CopyVideoSampleForTesting(*Sample, FIntPoint(2, 2), Pitch, Image, Error)))
				{
					TestEqual(TEXT("Top row"), Image.AsBGRA8()[0], Top);
					TestEqual(TEXT("Bottom row"), Image.AsBGRA8()[2], Bottom);
				}
				else
				{
					AddError(Error);
				}
			});
		}
	}

	It("Fails closed on short buffers and failed legacy length queries, releasing every lock.", [this]()
	{
		FString MediaFoundationError;
		if (!UE::MediaToolset::Private::IsMediaFoundationInstalled(MediaFoundationError))
		{
			AddInfo(MediaFoundationError);
			return;
		}
		if (!TestTrue(TEXT("MF startup"), SUCCEEDED(MFStartup(MF_VERSION))))
		{
			return;
		}
		ON_SCOPE_EXIT
		{
			MFShutdown();
		};
		for (bool bLegacy : {false, true})
		{
			TComPtr<IMFMediaBuffer> Buffer;
			if (!TestTrue(TEXT("Buffer"), SUCCEEDED(MFCreate2DMediaBuffer(2, 2, MFVideoFormat_RGB32.Data1, false, &Buffer))))
			{
				return;
			}
			TComPtr<IMF2DBuffer> Buffer2D;
			Buffer2D.FromQueryInterface(IID_IMF2DBuffer, Buffer);
			UE::MediaToolset::Tests::FLegacyBuffer* Legacy = nullptr;
			if (bLegacy)
			{
				Legacy = new UE::MediaToolset::Tests::FLegacyBuffer(Buffer, true);
				Buffer = Legacy;
			}
			TComPtr<IMFSample> Sample;
			if (!TestTrue(TEXT("Sample"), SUCCEEDED(MFCreateSample(&Sample))))
			{
				return;
			}
			TestTrue(TEXT("Sample buffer"), SUCCEEDED(Sample->AddBuffer(Buffer)));
			FImage Image;
			FString Error;
			TestFalse(TEXT("Unsafe copy rejected"), UE::MediaToolset::Private::CopyVideoSampleForTesting(*Sample, FIntPoint(2, bLegacy ? 2 : 100), 8, Image, Error));
			TestFalse(TEXT("Error supplied"), Error.IsEmpty());
			if (Legacy)
			{
				TestEqual(TEXT("Legacy lock balanced"), Legacy->Locks, 0);
			}
			BYTE* Scanline = nullptr;
			LONG Pitch = 0;
			if (TestTrue(TEXT("Buffer remains lockable"), SUCCEEDED(Buffer2D->Lock2D(&Scanline, &Pitch))))
			{
				Buffer2D->Unlock2D();
			}
		}
	});
#endif
}

#endif

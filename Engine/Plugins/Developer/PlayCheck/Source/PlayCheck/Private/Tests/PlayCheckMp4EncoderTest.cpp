// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include <atomic>
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tasks/Task.h"
#include "PlayCheckBurstManager.h"
#include "PlayCheckModule.h"
#include "PlayCheckMp4Encoder.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace PlayCheckMp4EncoderTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
	constexpr int32 OddWidth = 321;
	constexpr int32 OddHeight = 181;
	constexpr int32 FrameCount = 12;
	constexpr int32 Fps = 30;
	constexpr int32 KeyframeInterval = 10;

	// These tests encode through Media Foundation, which Windows N and Server installs can lack; there they
	// say so rather than fail for the machine.
	bool SkipWithoutMediaFoundation(FAutomationTestBase& Test)
	{
		if (IsPlayCheckMediaFoundationAvailable())
		{
			return false;
		}
		Test.AddWarning(TEXT("skipped: Media Foundation is not installed on this machine"));
		return true;
	}

	FString TransientMp4Path(const TCHAR* const Leaf)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("PlayCheckMp4Encoder") / Leaf);
	}

	// A manifest size as [w, h].
	TArray<TSharedPtr<FJsonValue>> MakeSizeArray(const int32 Width, const int32 Height)
	{
		return { MakeShared<FJsonValueNumber>(Width), MakeShared<FJsonValueNumber>(Height) };
	}

	// Whether a manifest publishes FieldName as exactly [Width, Height].
	bool HasSize(const FJsonObject& Manifest, const TCHAR* const FieldName, const int32 Width, const int32 Height)
	{
		const TArray<TSharedPtr<FJsonValue>>* Size = nullptr;
		return Manifest.TryGetArrayField(FieldName, Size) && Size->Num() == 2
			&& (*Size)[0]->AsNumber() == Width && (*Size)[1]->AsNumber() == Height;
	}

	// Deletes a test's output files (read-only or not) when the test starts and again when it returns, so
	// a file an earlier run left can never pass for this run's output, and nothing piles up.
	struct FScopedTransientFiles
	{
		explicit FScopedTransientFiles(TArray<FString> InPaths)
			: Paths(MoveTemp(InPaths))
		{
			DeleteAll();
		}
		~FScopedTransientFiles()
		{
			DeleteAll();
		}
		void DeleteAll() const
		{
			for (const FString& Path : Paths)
			{
				IFileManager::Get().Delete(*Path, false, true, true);
			}
		}
		const TArray<FString> Paths;
	};

	// A gradient across both axes whose blue channel steps each frame, so every frame differs.
	bool ProduceGradientFrame(const int32 FrameIndex, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError)
	{
		OutWidth = OddWidth;
		OutHeight = OddHeight;
		OutPixels.SetNumUninitialized(OddWidth * OddHeight);
		for (int32 Row = 0; Row < OddHeight; ++Row)
		{
			for (int32 Column = 0; Column < OddWidth; ++Column)
			{
				OutPixels[Row * OddWidth + Column] = FColor(
					static_cast<uint8>(Column * 255 / (OddWidth - 1)),
					static_cast<uint8>(Row * 255 / (OddHeight - 1)),
					static_cast<uint8>((FrameIndex * 20) % 256),
					255);
			}
		}
		return true;
	}

	// An encode on a worker whose cancel flag is raised while frame CancelAtFrame is produced, as
	// AbortActiveRun raises it mid-encode. bOutPartialSeen reports whether the partial file existed
	// at that moment, so the test proves the cancel had a partial to delete. Waited on through an
	// event, as EncodeFrameSequenceOnWorker is, so TTask::Wait cannot run it inline on this thread.
	// Inline with no worker threads, as EncodeFrameSequenceOnWorker is too: nothing would run the task.
	FPlayCheckMp4EncodeOutcome EncodeCancelledMidway(const FString& Mp4Path, const FString& PartialPath, const int32 CancelAtFrame,
		bool& bOutPartialSeen)
	{
		const TSharedRef<std::atomic<bool>> bCancelRequested = MakeShared<std::atomic<bool>>(false);
		const TSharedRef<std::atomic<bool>> bPartialSeen = MakeShared<std::atomic<bool>>(false);
		const auto Encode = [Mp4Path, PartialPath, CancelAtFrame, bCancelRequested, bPartialSeen]()
		{
			return UE::PlayCheck::EncodeFrameSequence(Mp4Path, FrameCount, Fps, KeyframeInterval,
				[&PartialPath, CancelAtFrame, &bCancelRequested, &bPartialSeen](const int32 FrameIndex, TArray<FColor>& OutPixels,
					int32& OutWidth, int32& OutHeight, FString& OutError) -> bool
				{
					if (FrameIndex == CancelAtFrame)
					{
						bPartialSeen->store(IFileManager::Get().FileExists(*PartialPath));
						bCancelRequested->store(true);
					}
					return ProduceGradientFrame(FrameIndex, OutPixels, OutWidth, OutHeight, OutError);
				},
				*bCancelRequested);
		};
		if (!FPlatformProcess::SupportsMultithreading())
		{
			const FPlayCheckMp4EncodeOutcome Outcome = Encode();
			bOutPartialSeen = bPartialSeen->load();
			return Outcome;
		}

		const FSharedEventRef EncodeFinished;
		UE::Tasks::TTask<FPlayCheckMp4EncodeOutcome> Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[Encode, EncodeFinished]()
			{
				const FPlayCheckMp4EncodeOutcome Outcome = Encode();
				EncodeFinished->Trigger();
				return Outcome;
			},
			UE::Tasks::ETaskPriority::BackgroundNormal);
		EncodeFinished->Wait();
		bOutPartialSeen = bPartialSeen->load();
		return Task.GetResult();
	}
}

// An odd-sized source is padded, not cropped, to the even size H.264 4:2:0 needs, and every frame
// lands in a fragmented file; a stale partial file holding no frame is deleted, not set aside.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4EncoderOddSizeTest,
	"PlayCheck.Mp4Encoder.EncodesOddSizedFramesToEvenH264", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckMp4EncoderOddSizeTest::RunTest(const FString& Parameters)
{
	if (PlayCheckMp4EncoderTest::SkipWithoutMediaFoundation(*this))
	{
		return true;
	}
	const FString Mp4Path = PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("odd.mp4"));
	const PlayCheckMp4EncoderTest::FScopedTransientFiles Outputs({ Mp4Path, PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("odd.partial.mp4")) });
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Mp4Path), true);
	TestTrue(TEXT("a stale header-only partial file is planted"),
		FFileHelper::SaveStringToFile(TEXT("no frames in here"), *PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("odd.partial.mp4"))));
	TestTrue(TEXT("which holds no footage"),
		ReadPlayCheckMp4Contents(PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("odd.partial.mp4"))) == EPlayCheckMp4Contents::NoFrame);
	const FPlayCheckMp4EncodeOutcome Outcome = UE::PlayCheck::EncodeFrameSequenceOnWorker(Mp4Path, PlayCheckMp4EncoderTest::FrameCount,
		PlayCheckMp4EncoderTest::Fps, PlayCheckMp4EncoderTest::KeyframeInterval, PlayCheckMp4EncoderTest::ProduceGradientFrame);

	TestTrue(FString::Printf(TEXT("encode succeeded (%s)"), *Outcome.Error), Outcome.bSuccess);
	TestFalse(TEXT("not cancelled"), Outcome.bCancelled);
	TestEqual(TEXT("FramesWritten"), Outcome.FramesWritten, PlayCheckMp4EncoderTest::FrameCount);
	TestEqual(TEXT("EncodedWidth padded to even"), Outcome.EncodedWidth, PlayCheckMp4EncoderTest::OddWidth + 1);
	TestEqual(TEXT("EncodedHeight padded to even"), Outcome.EncodedHeight, PlayCheckMp4EncoderTest::OddHeight + 1);
	TestTrue(TEXT("mp4 written"), IFileManager::Get().FileSize(*Mp4Path) > 0);
	TestFalse(TEXT("the partial file was moved into place, not left beside it"),
		IFileManager::Get().FileExists(*PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("odd.partial.mp4"))));
	TestTrue(TEXT("the mp4 is a finished container"), ReadPlayCheckMp4Contents(Mp4Path) == EPlayCheckMp4Contents::Complete);
	TArray<FString> SetAside;
	IFileManager::Get().FindFiles(SetAside, *PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("odd.partial.*.mp4")), true, false);
	TestEqual(TEXT("the stale partial with no frame was deleted, not set aside"), SetAside.Num(), 0);
	TestTrue(TEXT("and leaves no note"), Outcome.Note.IsEmpty());

	TArray<uint8> Bytes;
	TestTrue(TEXT("the mp4 reads"), FFileHelper::LoadFileToArray(Bytes, *Mp4Path));
	TArray<FString> Boxes;
	for (int64 Offset = 0; Offset + 8 <= Bytes.Num();)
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
	const int32 MoovIndex = Boxes.IndexOfByKey(TEXT("moov"));
	const int32 FirstMoofIndex = Boxes.IndexOfByKey(TEXT("moof"));
	TestTrue(FString::Printf(TEXT("the mp4 is fragmented, its header before the first fragment (boxes: %s)"), *FString::Join(Boxes, TEXT(" "))),
		MoovIndex != INDEX_NONE && FirstMoofIndex != INDEX_NONE && MoovIndex < FirstMoofIndex);
	TestEqual(TEXT("a fragment per keyframe interval"),
		Boxes.FilterByPredicate([](const FString& Box) { return Box == TEXT("moof"); }).Num(),
		FMath::DivideAndRoundUp(PlayCheckMp4EncoderTest::FrameCount, PlayCheckMp4EncoderTest::KeyframeInterval));
	return true;
}

// A cancel -- a module shutdown mid-backfill -- deletes only its own partial file. The mp4 already at
// the path is still the good one its manifest describes, so it must survive.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4EncoderCancelTest,
	"PlayCheck.Mp4Encoder.CancelledEncodeKeepsExistingMp4", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckMp4EncoderCancelTest::RunTest(const FString& Parameters)
{
	if (PlayCheckMp4EncoderTest::SkipWithoutMediaFoundation(*this))
	{
		return true;
	}
	const FString Mp4Path = PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("cancelled.mp4"));
	const FString PartialPath = PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("cancelled.partial.mp4"));
	const PlayCheckMp4EncoderTest::FScopedTransientFiles Outputs({ Mp4Path, PartialPath });
	TestTrue(TEXT("existing file planted"), FFileHelper::SaveStringToFile(TEXT("existing"), *Mp4Path));
	constexpr int32 CancelAtFrame = 4;

	bool bPartialSeen = false;
	const FPlayCheckMp4EncodeOutcome Outcome =
		PlayCheckMp4EncoderTest::EncodeCancelledMidway(Mp4Path, PartialPath, CancelAtFrame, bPartialSeen);

	TestTrue(TEXT("bCancelled"), Outcome.bCancelled);
	TestFalse(TEXT("not a success"), Outcome.bSuccess);
	TestEqual(TEXT("frames up to and including the one that raised the cancel were written"), Outcome.FramesWritten, CancelAtFrame + 1);
	TestTrue(TEXT("the partial file existed while encoding"), bPartialSeen);
	FString Contents;
	TestTrue(TEXT("the existing file survives the cancel"), FFileHelper::LoadFileToString(Contents, *Mp4Path));
	TestEqual(TEXT("and is untouched"), Contents, FString(TEXT("existing")));
	TestFalse(TEXT("no partial file left"),
		IFileManager::Get().FileExists(*PartialPath));
	return true;
}

// A finished encode replaces the mp4 already at the path even when that file is read-only (a
// Perforce-synced copy, say): the generic file manager's Move ignores bEvenIfReadOnly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4EncoderReadOnlyTest,
	"PlayCheck.Mp4Encoder.ReplacesReadOnlyExistingMp4", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckMp4EncoderReadOnlyTest::RunTest(const FString& Parameters)
{
	if (PlayCheckMp4EncoderTest::SkipWithoutMediaFoundation(*this))
	{
		return true;
	}
	const FString Mp4Path = PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("readonly.mp4"));
	const PlayCheckMp4EncoderTest::FScopedTransientFiles Outputs({ Mp4Path, PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("readonly.partial.mp4")) });
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	TestTrue(TEXT("existing file planted"), FFileHelper::SaveStringToFile(TEXT("existing"), *Mp4Path));
	TestTrue(TEXT("existing file made read-only"), PlatformFile.SetReadOnly(*Mp4Path, true) && PlatformFile.IsReadOnly(*Mp4Path));

	const FPlayCheckMp4EncodeOutcome Outcome = UE::PlayCheck::EncodeFrameSequenceOnWorker(Mp4Path, PlayCheckMp4EncoderTest::FrameCount,
		PlayCheckMp4EncoderTest::Fps, PlayCheckMp4EncoderTest::KeyframeInterval, PlayCheckMp4EncoderTest::ProduceGradientFrame);

	TestTrue(FString::Printf(TEXT("encode succeeded (%s)"), *Outcome.Error), Outcome.bSuccess);
	TestTrue(TEXT("the read-only file was replaced by the encoded mp4"), IFileManager::Get().FileSize(*Mp4Path) > 1000);
	TestFalse(TEXT("no partial file left"),
		IFileManager::Get().FileExists(*PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("readonly.partial.mp4"))));
	return true;
}

// A genuine failure part way through deletes its partial AND the older mp4 at the path: the manifest
// written after it says failed, and an older mp4 left there would read as this encode's result.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4EncoderFailureTest,
	"PlayCheck.Mp4Encoder.FailedEncodeLeavesNoMp4", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckMp4EncoderFailureTest::RunTest(const FString& Parameters)
{
	if (PlayCheckMp4EncoderTest::SkipWithoutMediaFoundation(*this))
	{
		return true;
	}
	const FString Mp4Path = PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("failed.mp4"));
	const PlayCheckMp4EncoderTest::FScopedTransientFiles Outputs({ Mp4Path, PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("failed.partial.mp4")) });
	TestTrue(TEXT("older file planted"), FFileHelper::SaveStringToFile(TEXT("older"), *Mp4Path));
	constexpr int32 FailingFrame = 5;

	AddExpectedMessagePlain(TEXT("UE::PlayCheck::EncodeFrameSequence: failed"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	const FPlayCheckMp4EncodeOutcome Outcome = UE::PlayCheck::EncodeFrameSequenceOnWorker(Mp4Path, PlayCheckMp4EncoderTest::FrameCount,
		PlayCheckMp4EncoderTest::Fps, PlayCheckMp4EncoderTest::KeyframeInterval,
		[](const int32 FrameIndex, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError) -> bool
		{
			if (FrameIndex == FailingFrame)
			{
				OutError = TEXT("synthetic producer failure");
				return false;
			}
			return PlayCheckMp4EncoderTest::ProduceGradientFrame(FrameIndex, OutPixels, OutWidth, OutHeight, OutError);
		});

	TestFalse(TEXT("not a success"), Outcome.bSuccess);
	TestFalse(TEXT("not a cancel"), Outcome.bCancelled);
	TestTrue(FString::Printf(TEXT("the error names the producer's failure (%s)"), *Outcome.Error),
		Outcome.Error.Contains(TEXT("synthetic producer failure")));
	TestEqual(TEXT("frames before the failure were written"), Outcome.FramesWritten, FailingFrame);
	TestFalse(TEXT("the older mp4 is gone"), IFileManager::Get().FileExists(*Mp4Path));
	TestFalse(TEXT("no partial file left"),
		IFileManager::Get().FileExists(*PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("failed.partial.mp4"))));
	return true;
}

// A producer that reports success with a frame whose pixel count does not match its size fails the
// encode by name instead of tripping the encoder's asserts on a worker thread.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4EncoderBadFrameTest,
	"PlayCheck.Mp4Encoder.MismatchedFrameFailsTheEncode", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckMp4EncoderBadFrameTest::RunTest(const FString& Parameters)
{
	if (PlayCheckMp4EncoderTest::SkipWithoutMediaFoundation(*this))
	{
		return true;
	}
	const FString Mp4Path = PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("mismatched.mp4"));
	const PlayCheckMp4EncoderTest::FScopedTransientFiles Outputs({ Mp4Path, PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("mismatched.partial.mp4")) });
	constexpr int32 BadFrame = 3;

	AddExpectedMessagePlain(TEXT("UE::PlayCheck::EncodeFrameSequence: failed"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	const FPlayCheckMp4EncodeOutcome Outcome = UE::PlayCheck::EncodeFrameSequenceOnWorker(Mp4Path, PlayCheckMp4EncoderTest::FrameCount,
		PlayCheckMp4EncoderTest::Fps, PlayCheckMp4EncoderTest::KeyframeInterval,
		[](const int32 FrameIndex, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError) -> bool
		{
			const bool bProduced = PlayCheckMp4EncoderTest::ProduceGradientFrame(FrameIndex, OutPixels, OutWidth, OutHeight, OutError);
			if (FrameIndex == BadFrame)
			{
				OutPixels.SetNum(OutPixels.Num() / 2);
			}
			return bProduced;
		});

	TestFalse(TEXT("not a success"), Outcome.bSuccess);
	TestTrue(FString::Printf(TEXT("the error names the bad frame (%s)"), *Outcome.Error),
		Outcome.Error.Contains(TEXT("frame 3: the producer returned")));
	TestEqual(TEXT("frames before it were written"), Outcome.FramesWritten, BadFrame);
	TestFalse(TEXT("no mp4 left"), IFileManager::Get().FileExists(*Mp4Path));
	return true;
}

// A trun declaring per-sample fields its box does not hold is refused, not read as that many default-flagged samples.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMp4SyncSamplesTruncatedTrunTest,
	"PlayCheck.Mp4Encoder.SyncSamplesRefuseATruncatedTrun", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckMp4SyncSamplesTruncatedTrunTest::RunTest(const FString& Parameters)
{
	// A moof whose one traf holds one trun of SampleCount samples, each with a duration and a size, WrittenSamples of them present.
	const auto MakeMp4 = [](const uint32 SampleCount, const uint32 WrittenSamples)
	{
		TArray<uint8> Bytes;
		const auto Put = [&Bytes](const uint32 Value)
		{
			Bytes.Append({ static_cast<uint8>(Value >> 24), static_cast<uint8>(Value >> 16), static_cast<uint8>(Value >> 8), static_cast<uint8>(Value) });
		};
		const auto PutType = [&Bytes](const ANSICHAR (&Type)[5])
		{
			Bytes.Append(reinterpret_cast<const uint8*>(Type), 4);
		};
		const uint32 TrunSize = 16 + WrittenSamples * 8;
		Put(TrunSize + 16);
		PutType("moof");
		Put(TrunSize + 8);
		PutType("traf");
		Put(TrunSize);
		PutType("trun");
		// Version 0; sample duration and sample size present.
		Put(0x000300);
		Put(SampleCount);
		for (uint32 Sample = 0; Sample < WrittenSamples; ++Sample)
		{
			Put(1000);
			Put(64);
		}
		return Bytes;
	};
	const FString WholePath = PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("trun_whole.mp4"));
	const FString TruncatedPath = PlayCheckMp4EncoderTest::TransientMp4Path(TEXT("trun_truncated.mp4"));
	const PlayCheckMp4EncoderTest::FScopedTransientFiles Outputs({ WholePath, TruncatedPath });
	if (!TestTrue(TEXT("the files are written"), FFileHelper::SaveArrayToFile(MakeMp4(2, 2), *WholePath)
		&& FFileHelper::SaveArrayToFile(MakeMp4(2, 1), *TruncatedPath)))
	{
		return false;
	}

	TArray<bool> IsSync;
	TestTrue(TEXT("a whole trun reads"), ReadPlayCheckMp4SyncSamples(WholePath, IsSync));
	TestEqual(TEXT("both of its samples"), IsSync.Num(), 2);
	TestFalse(TEXT("a trun missing a sample's fields is refused"), ReadPlayCheckMp4SyncSamples(TruncatedPath, IsSync));
	TestEqual(TEXT("with no samples"), IsSync.Num(), 0);
	return true;
}

namespace PlayCheckComposeTest
{
	FString TransientRoot()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("PlayCheckCompose"));
	}

	// A synthetic capture run directory: FrameCount solid-colour PNGs and a manifest.json carrying the
	// fields compose reads. Each frame's colour is distinct so a wrong frame mapping is visible.
	bool WriteSyntheticRunWith(const FString& RunDirectory, const int32 Width, const int32 Height, const int32 FrameCount,
		const int32 Fps, const TCHAR* const TimingMode, TFunctionRef<void(FJsonObject& Manifest)> CustomizeManifest)
	{
		IFileManager::Get().DeleteDirectory(*RunDirectory, false, true);
		IFileManager::Get().MakeDirectory(*RunDirectory, true);
		IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));

		const FString Tag = FPaths::GetCleanFilename(RunDirectory);
		TArray<TSharedPtr<FJsonValue>> Frames;
		for (int32 FrameIndex = 0; FrameIndex < FrameCount; ++FrameIndex)
		{
			TArray<FColor> Pixels;
			Pixels.Init(FColor(static_cast<uint8>(FrameIndex * 23), static_cast<uint8>(255 - FrameIndex * 17), 90, 255), Width * Height);
			const TSharedPtr<IImageWrapper> Writer = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
			if (!Writer->SetRaw(Pixels.GetData(), static_cast<int64>(Pixels.Num()) * 4, Width, Height, ERGBFormat::BGRA, 8))
			{
				return false;
			}
			const FString FrameName = FString::Printf(TEXT("%s_20260101-000000_frame_%04d.png"), *Tag, FrameIndex);
			if (!FFileHelper::SaveArrayToFile(Writer->GetCompressed(), *(RunDirectory / FrameName)))
			{
				return false;
			}
			Frames.Add(MakeShared<FJsonValueString>(FrameName));
		}

		const TSharedRef<FJsonObject> Manifest = MakeShared<FJsonObject>();
		Manifest->SetNumberField(TEXT("manifest_version"), 6);
		Manifest->SetStringField(TEXT("tag"), Tag);
		Manifest->SetStringField(TEXT("run_timestamp"), TEXT("20260101-000000"));
		Manifest->SetStringField(TEXT("timing_mode"), TimingMode);
		Manifest->SetNumberField(TEXT("fixed_fps"), Fps);
		Manifest->SetNumberField(TEXT("playback_fps_used"), Fps);
		Manifest->SetNumberField(TEXT("delivered_frames"), FrameCount);
		Manifest->SetArrayField(TEXT("frames"), Frames);
		CustomizeManifest(*Manifest);
		FString ManifestText;
		const TSharedRef<TJsonWriter<>> JsonWriter = TJsonWriterFactory<>::Create(&ManifestText);
		return FJsonSerializer::Serialize(Manifest, JsonWriter)
			&& FFileHelper::SaveStringToFile(ManifestText, *(RunDirectory / TEXT("manifest.json")));
	}

	bool WriteSyntheticRun(const FString& RunDirectory, const int32 Width, const int32 Height, const int32 FrameCount,
		const int32 Fps, const TCHAR* const TimingMode)
	{
		return WriteSyntheticRunWith(RunDirectory, Width, Height, FrameCount, Fps, TimingMode, [](FJsonObject&) {});
	}

	// Runs a Postprocess backfill of RunDirectory to its result, ticking the manager directly: an
	// automation test holds the game thread, so the module's own ticker does not run meanwhile.
	bool PostprocessToResult(FAutomationTestBase& Test, const FString& RunDirectory, const FPlayCheckBurstOptions& Options,
		FPlayCheckBurstResult& OutResult)
	{
		FPlayCheckBurstManager& Manager = FPlayCheckModule::Get();
		if (!Manager.IsIdle())
		{
			Test.AddError(FString::Printf(TEXT("a capture is in flight (token=%llu) -- run this with no capture running"),
				Manager.GetActiveRunToken()));
			return false;
		}
		FString Error;
		const uint64 Token = Manager.Postprocess(RunDirectory, Options, Error);
		if (!Test.TestNotEqual(FString::Printf(TEXT("the backfill starts (%s)"), *Error), Token, uint64(0)))
		{
			return false;
		}
		const double DeadlineSeconds = FPlatformTime::Seconds() + 60.0;
		while (!Manager.HasResult(Token) && FPlatformTime::Seconds() < DeadlineSeconds)
		{
			Manager.Tick(1.0f / 60.0f);
			FPlatformProcess::Sleep(0.005f);
		}
		if (!Manager.HasResult(Token))
		{
			// Never leave a busy manager to the tests that follow.
			Test.AddError(FString::Printf(TEXT("the backfill of %s did not finish within 60 s -- aborting it"), *RunDirectory));
			Manager.AbortForShutdown();
			// The abort sets a failed result aside under the token; collect it so it is not reported as
			// this backfill's.
			FPlayCheckBurstResult AbortedResult;
			Manager.TryConsumeResult(Token, AbortedResult);
			return false;
		}
		return Test.TestTrue(TEXT("the backfill delivers its result"), Manager.TryConsumeResult(Token, OutResult));
	}

	void DeleteRunDirectory(const FString& RunDirectory)
	{
		IFileManager::Get().DeleteDirectory(*RunDirectory, false, true);
	}

	// An mp4 cut short at Path: sample data with no index when bFootage, else a header alone.
	bool PlantPartialMp4(const FString& Path, const bool bFootage)
	{
		TArray<uint8> Bytes = { 0, 0, 0, 16, 'f', 't', 'y', 'p', 'i', 's', 'o', 'm', 0, 0, 2, 0 };
		if (bFootage)
		{
			Bytes.Append({ 0, 0, 0, 12, 'm', 'd', 'a', 't', 0, 0, 0, 1 });
		}
		return FFileHelper::SaveArrayToFile(Bytes, *Path);
	}
}

// Reel and side-by-side from two run directories of different sizes and rates: the output takes the
// first input's fps, the reel takes its size, and the side-by-side scales the second input to its
// height and holds the shorter clip's last frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckComposeFromRunDirectoriesTest,
	"PlayCheck.Compose.ReelAndSideBySideFromRunDirectories", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckComposeFromRunDirectoriesTest::RunTest(const FString& Parameters)
{
	if (PlayCheckMp4EncoderTest::SkipWithoutMediaFoundation(*this))
	{
		return true;
	}
	const FString Root = PlayCheckComposeTest::TransientRoot();
	const FString RunA = Root / TEXT("run_a");
	const FString RunB = Root / TEXT("run_b");
	const FString ReelPath = Root / TEXT("reel.mp4");
	const FString SideBySidePath = Root / TEXT("sidebyside.mp4");
	const PlayCheckMp4EncoderTest::FScopedTransientFiles Outputs({ ReelPath, SideBySidePath,
		Root / TEXT("reel.partial.mp4"), Root / TEXT("sidebyside.partial.mp4") });
	ON_SCOPE_EXIT
	{
		PlayCheckComposeTest::DeleteRunDirectory(RunA);
		PlayCheckComposeTest::DeleteRunDirectory(RunB);
	};
	TestTrue(TEXT("run A written"), PlayCheckComposeTest::WriteSyntheticRun(RunA, 320, 180, 10, 30, TEXT("fixed")));
	TestTrue(TEXT("run B written"), PlayCheckComposeTest::WriteSyntheticRun(RunB, 200, 160, 6, 15, TEXT("fixed")));
	const TArray<FString> Inputs = { RunA, RunB };

	const FPlayCheckComposeResult Reel = FPlayCheckModule::Get().Compose(Inputs, TEXT("reel"), ReelPath);
	TestEqual(FString::Printf(TEXT("reel status (%s)"), *Reel.FailureReason), Reel.Status, FString(TEXT("ok")));
	TestTrue(TEXT("reel bSuccess"), Reel.bSuccess);
	TestEqual(TEXT("reel FrameCount = 10 + round(6 * 30 / 15)"), Reel.FrameCount, 22);
	TestEqual(TEXT("reel Fps"), Reel.Fps, 30);
	TestEqual(TEXT("reel Width"), Reel.Width, 320);
	TestEqual(TEXT("reel Height"), Reel.Height, 180);
	TestTrue(TEXT("reel file written"), IFileManager::Get().FileSize(*ReelPath) > 0);
	TestEqual(TEXT("reel InputsUsed"), Reel.InputsUsed.Num(), 2);

	const FPlayCheckComposeResult SideBySide = FPlayCheckModule::Get().Compose(Inputs, TEXT("sidebyside"), SideBySidePath);
	TestEqual(FString::Printf(TEXT("side-by-side status (%s)"), *SideBySide.FailureReason), SideBySide.Status, FString(TEXT("ok")));
	TestTrue(TEXT("side-by-side bSuccess"), SideBySide.bSuccess);
	TestEqual(TEXT("side-by-side FrameCount = max(10, 12)"), SideBySide.FrameCount, 12);
	TestEqual(TEXT("side-by-side Fps"), SideBySide.Fps, 30);
	TestEqual(TEXT("side-by-side Width = 320 + round(200 * 180 / 160), padded to even"), SideBySide.Width, 546);
	TestEqual(TEXT("side-by-side Height"), SideBySide.Height, 180);
	TestTrue(TEXT("side-by-side file written"), IFileManager::Get().FileSize(*SideBySidePath) > 0);
	return true;
}

// Compose refuses what it cannot re-encode from frames, naming the problem, and writes nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckComposeRefusalsTest,
	"PlayCheck.Compose.RefusesMp4AndRealtimeInputs", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckComposeRefusalsTest::RunTest(const FString& Parameters)
{
	const FString Root = PlayCheckComposeTest::TransientRoot();
	const FString RunFixed = Root / TEXT("refuse_fixed");
	const FString RunRealtime = Root / TEXT("refuse_realtime");
	const FString NoManifest = Root / TEXT("refuse_no_manifest");
	ON_SCOPE_EXIT
	{
		PlayCheckComposeTest::DeleteRunDirectory(RunFixed);
		PlayCheckComposeTest::DeleteRunDirectory(RunRealtime);
		PlayCheckComposeTest::DeleteRunDirectory(NoManifest);
	};
	TestTrue(TEXT("fixed run written"), PlayCheckComposeTest::WriteSyntheticRun(RunFixed, 64, 64, 3, 30, TEXT("fixed")));
	TestTrue(TEXT("realtime run written"), PlayCheckComposeTest::WriteSyntheticRun(RunRealtime, 64, 64, 3, 30, TEXT("realtime")));
	IFileManager::Get().DeleteDirectory(*NoManifest, false, true);
	IFileManager::Get().MakeDirectory(*NoManifest, true);

	struct FRefusalCase
	{
		const TCHAR* Name;
		TArray<FString> Inputs;
		const TCHAR* Needle;
	};
	const TArray<FRefusalCase> Cases = {
		{ TEXT("mp4"), { RunFixed / TEXT("refuse_fixed.mp4"), RunFixed }, TEXT(".mp4") },
		{ TEXT("realtime"), { RunRealtime, RunFixed }, TEXT("realtime") },
		{ TEXT("no_manifest"), { NoManifest, RunFixed }, TEXT("manifest.json") },
	};
	// Each refusal logs one error by design.
	AddExpectedErrorPlain(TEXT("FPlayCheckBurstManager::Compose: refused"), EAutomationExpectedErrorFlags::Contains, Cases.Num());
	for (const FRefusalCase& Case : Cases)
	{
		const FString OutputPath = Root / FString::Printf(TEXT("refused_%s.mp4"), Case.Name);
		IFileManager::Get().Delete(*OutputPath, false, true, true);
		const FPlayCheckComposeResult Result = FPlayCheckModule::Get().Compose(Case.Inputs, TEXT("reel"), OutputPath);
		TestEqual(FString::Printf(TEXT("%s: status"), Case.Name), Result.Status, FString(TEXT("failed")));
		TestFalse(FString::Printf(TEXT("%s: not a success"), Case.Name), Result.bSuccess);
		TestTrue(FString::Printf(TEXT("%s: reason '%s' names %s"), Case.Name, *Result.FailureReason, Case.Needle),
			Result.FailureReason.Contains(Case.Needle));
		TestFalse(FString::Printf(TEXT("%s: no output written"), Case.Name), IFileManager::Get().FileExists(*OutputPath));
	}
	return true;
}

// A backfill of a Realtime run republishes the mp4 record it was filmed with -- status, error, codec
// and rate -- and never re-encodes its 1-in-N stills over the NVENC footage. A failed realtime mp4
// stays failed even though the recorder left a file, and a file that is gone is reported as missing.
// Its mp4 frame index is republished as filmed in every case: mp4_frames_path, mp4_frame_count and each
// shot end's first_mp4_frame_after come back verbatim, the sidecar is never rewritten, and the result
// names it and the shot end's first mp4 frame. A failed mp4 was filmed with no index, so all three come
// back null and the result names neither; so does an index under any name but the one PlayCheck writes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckRealtimeBackfillTest,
	"PlayCheck.Postprocess.RealtimeBackfillRepublishesFilmedMp4", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckRealtimeBackfillTest::RunTest(const FString& Parameters)
{
	struct FRealtimeCase
	{
		const TCHAR* Name;
		const TCHAR* FilmedStatus;
		bool bMp4OnDisk;
		const TCHAR* ExpectedStatus;
		const TCHAR* FilmedMp4FramesName = TEXT("mp4_frames.jsonl");
	};
	const TArray<FRealtimeCase> Cases = {
		{ TEXT("backfill_rt_failed"), TEXT("failed"), true, TEXT("failed") },
		{ TEXT("backfill_rt_ok"), TEXT("ok"), true, TEXT("ok") },
		{ TEXT("backfill_rt_missing"), TEXT("ok"), false, TEXT("skipped:realtime_mp4_missing") },
		// Builds before manifest v2's timing_mode fix labelled realtime runs "dilation"; the filmed
		// nvenc_h264 codec still marks the run as realtime.
		{ TEXT("backfill_rt_labelled_dilation"), TEXT("ok"), true, TEXT("ok") },
		// The result joins the index's name to the run directory, so a name that could reach outside it is refused.
		{ TEXT("backfill_rt_index_outside_run"), TEXT("ok"), true, TEXT("ok"), TEXT("../outside.jsonl") },
		{ TEXT("backfill_rt_index_parent"), TEXT("ok"), true, TEXT("ok"), TEXT("..") },
	};
	// One warning from each of the two cases naming another index.
	AddExpectedMessagePlain(TEXT("PlayCheck writes beside the mp4, so the backfill publishes no index"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	for (const FRealtimeCase& Case : Cases)
	{
		const FString RunDirectory = PlayCheckComposeTest::TransientRoot() / Case.Name;
		ON_SCOPE_EXIT { PlayCheckComposeTest::DeleteRunDirectory(RunDirectory); };
		const FString FilmedStatus = Case.FilmedStatus;
		// A live run writes its index only beside an "ok" mp4.
		const bool bIndexWritten = FilmedStatus == TEXT("ok");
		const FString FilmedMp4FramesName = Case.FilmedMp4FramesName;
		const bool bIndexFilmed = bIndexWritten && FilmedMp4FramesName == TEXT("mp4_frames.jsonl");
		const TCHAR* const TimingMode = FString(Case.Name).EndsWith(TEXT("labelled_dilation")) ? TEXT("dilation") : TEXT("realtime");
		TestTrue(FString::Printf(TEXT("%s: run written"), Case.Name), PlayCheckComposeTest::WriteSyntheticRunWith(
			RunDirectory, 128, 96, 3, 24, TimingMode,
			[&FilmedStatus, bIndexWritten, &FilmedMp4FramesName](FJsonObject& Manifest)
			{
				Manifest.SetStringField(TEXT("mp4_status"), FilmedStatus);
				Manifest.SetStringField(TEXT("mp4_codec_used"), TEXT("nvenc_h264"));
				Manifest.SetStringField(TEXT("mp4_error"), FilmedStatus == TEXT("failed") ? TEXT("muxer finalize failed") : TEXT(""));
				// A live run publishes the mp4's size only beside an "ok" mp4.
				Manifest.SetArrayField(TEXT("frame_size"), PlayCheckMp4EncoderTest::MakeSizeArray(128, 96));
				if (FilmedStatus == TEXT("ok"))
				{
					Manifest.SetArrayField(TEXT("mp4_size"), PlayCheckMp4EncoderTest::MakeSizeArray(128, 96));
				}
				else
				{
					Manifest.SetField(TEXT("mp4_size"), MakeShared<FJsonValueNull>());
				}
				const TSharedRef<FJsonObject> ShotEnd = MakeShared<FJsonObject>();
				ShotEnd->SetStringField(TEXT("reason"), TEXT("budget spent"));
				ShotEnd->SetNumberField(TEXT("engine_frame"), 200);
				ShotEnd->SetField(TEXT("first_frame_after"), MakeShared<FJsonValueNull>());
				if (bIndexWritten)
				{
					Manifest.SetStringField(TEXT("mp4_frames_path"), FilmedMp4FramesName);
					Manifest.SetNumberField(TEXT("mp4_frame_count"), 2);
					ShotEnd->SetNumberField(TEXT("first_mp4_frame_after"), 1);
				}
				else
				{
					Manifest.SetField(TEXT("mp4_frames_path"), MakeShared<FJsonValueNull>());
					Manifest.SetField(TEXT("mp4_frame_count"), MakeShared<FJsonValueNull>());
					ShotEnd->SetField(TEXT("first_mp4_frame_after"), MakeShared<FJsonValueNull>());
				}
				Manifest.SetArrayField(TEXT("shots_ended"), { MakeShared<FJsonValueObject>(ShotEnd) });
			}));
		const FString Mp4Path = RunDirectory / (FString(Case.Name) + TEXT(".mp4"));
		if (Case.bMp4OnDisk)
		{
			TestTrue(FString::Printf(TEXT("%s: filmed mp4 planted"), Case.Name), FFileHelper::SaveStringToFile(TEXT("nvenc footage"), *Mp4Path));
		}
		else
		{
			// Each partial holding footage is named, in order, and one without is not.
			const FString PartialStem = RunDirectory / (FString(Case.Name) + TEXT(".partial"));
			TestTrue(FString::Printf(TEXT("%s: partials planted"), Case.Name), PlayCheckComposeTest::PlantPartialMp4(PartialStem + TEXT(".mp4"), true)
				&& PlayCheckComposeTest::PlantPartialMp4(PartialStem + TEXT(".20261109-110000.mp4"), false)
				&& PlayCheckComposeTest::PlantPartialMp4(PartialStem + TEXT(".20261109-120000.mp4"), true));
			const FString Footage = FString(TEXT(" [(]")) + DescribePlayCheckMp4Contents(EPlayCheckMp4Contents::Unindexed) + TEXT("[)]");
			AddExpectedMessage(FString::Printf(TEXT("hold footage: .*%s[.]partial[.]20261109-120000[.]mp4%s, .*%s[.]partial[.]mp4%s [(]token"),
				Case.Name, *Footage, Case.Name, *Footage), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		}
		const FString Mp4FramesPath = RunDirectory / TEXT("mp4_frames.jsonl");
		TArray<uint8> FilmedMp4FramesBytes;
		if (bIndexFilmed)
		{
			TestTrue(FString::Printf(TEXT("%s: filmed mp4_frames.jsonl planted"), Case.Name), FFileHelper::SaveStringToFile(
				TEXT("{\"mp4_frame\":0,\"engine_frame\":199}\n{\"mp4_frame\":1,\"engine_frame\":200}\n"), *Mp4FramesPath,
				FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
			FFileHelper::LoadFileToArray(FilmedMp4FramesBytes, *Mp4FramesPath);
		}

		FPlayCheckBurstResult Result;
		if (!PlayCheckComposeTest::PostprocessToResult(*this, RunDirectory, FPlayCheckBurstOptions(), Result))
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("%s: backfill succeeded (%s)"), Case.Name, *Result.FailureReason), Result.bSuccess);
		TestEqual(FString::Printf(TEXT("%s: mp4 status"), Case.Name), Result.Mp4Status, FString(Case.ExpectedStatus));
		TestEqual(FString::Printf(TEXT("%s: codec"), Case.Name), Result.Mp4CodecUsed, FString(TEXT("nvenc_h264")));
		TestEqual(FString::Printf(TEXT("%s: the recorded rate, not a recomputed one"), Case.Name), Result.PlaybackFpsUsed, 24);
		if (FilmedStatus == TEXT("failed"))
		{
			TestEqual(FString::Printf(TEXT("%s: filmed error republished"), Case.Name), Result.Mp4Error, FString(TEXT("muxer finalize failed")));
		}
		FString Contents;
		if (Case.bMp4OnDisk)
		{
			TestTrue(FString::Printf(TEXT("%s: filmed mp4 untouched"), Case.Name),
				FFileHelper::LoadFileToString(Contents, *Mp4Path) && Contents == TEXT("nvenc footage"));
		}
		else
		{
			TestFalse(FString::Printf(TEXT("%s: nothing encoded in its place"), Case.Name), IFileManager::Get().FileExists(*Mp4Path));
		}

		if (bIndexFilmed)
		{
			TArray<uint8> Mp4FramesBytes;
			TestTrue(FString::Printf(TEXT("%s: mp4_frames.jsonl untouched"), Case.Name),
				FFileHelper::LoadFileToArray(Mp4FramesBytes, *Mp4FramesPath) && Mp4FramesBytes == FilmedMp4FramesBytes);
		}
		else
		{
			TestFalse(FString::Printf(TEXT("%s: no mp4_frames.jsonl written in its place"), Case.Name), IFileManager::Get().FileExists(*Mp4FramesPath));
		}
		FString ManifestText;
		TSharedPtr<FJsonObject> Manifest;
		const bool bRead = FFileHelper::LoadFileToString(ManifestText, *(RunDirectory / TEXT("manifest.json")))
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestText), Manifest) && Manifest.IsValid();
		if (TestTrue(FString::Printf(TEXT("%s: rewritten manifest reads back"), Case.Name), bRead))
		{
			TestTrue(FString::Printf(TEXT("%s: frame_size republished"), Case.Name),
				PlayCheckMp4EncoderTest::HasSize(*Manifest, TEXT("frame_size"), 128, 96));
			// The kept mp4 keeps the size it was filmed at; a status other than ok publishes none.
			if (FString(Case.ExpectedStatus) == TEXT("ok"))
			{
				TestTrue(FString::Printf(TEXT("%s: mp4_size republished"), Case.Name),
					PlayCheckMp4EncoderTest::HasSize(*Manifest, TEXT("mp4_size"), 128, 96));
			}
			else
			{
				TestTrue(FString::Printf(TEXT("%s: mp4_size null beside a %s mp4"), Case.Name, Case.ExpectedStatus),
					Manifest->HasTypedField<EJson::Null>(TEXT("mp4_size")));
			}
			const TArray<TSharedPtr<FJsonValue>>* ShotsEnded = nullptr;
			const bool bOneShotEnd = Manifest->TryGetArrayField(TEXT("shots_ended"), ShotsEnded) && ShotsEnded->Num() == 1;
			if (bIndexFilmed)
			{
				FString PublishedMp4FramesPath;
				TestTrue(FString::Printf(TEXT("%s: mp4_frames_path republished"), Case.Name),
					Manifest->TryGetStringField(TEXT("mp4_frames_path"), PublishedMp4FramesPath) && PublishedMp4FramesPath == TEXT("mp4_frames.jsonl"));
				int32 PublishedMp4FrameCount = 0;
				TestTrue(FString::Printf(TEXT("%s: mp4_frame_count republished"), Case.Name),
					Manifest->TryGetNumberField(TEXT("mp4_frame_count"), PublishedMp4FrameCount) && PublishedMp4FrameCount == 2);
				int32 FirstMp4FrameAfter = INDEX_NONE;
				TestTrue(FString::Printf(TEXT("%s: shots_ended[0].first_mp4_frame_after republished"), Case.Name), bOneShotEnd
					&& (*ShotsEnded)[0]->AsObject()->TryGetNumberField(TEXT("first_mp4_frame_after"), FirstMp4FrameAfter) && FirstMp4FrameAfter == 1);
			}
			else
			{
				TestTrue(FString::Printf(TEXT("%s: mp4_frames_path republished null"), Case.Name), Manifest->HasTypedField<EJson::Null>(TEXT("mp4_frames_path")));
				TestTrue(FString::Printf(TEXT("%s: mp4_frame_count republished null"), Case.Name), Manifest->HasTypedField<EJson::Null>(TEXT("mp4_frame_count")));
				TestTrue(FString::Printf(TEXT("%s: shots_ended[0].first_mp4_frame_after republished null"), Case.Name), bOneShotEnd
					&& (*ShotsEnded)[0]->AsObject()->HasTypedField<EJson::Null>(TEXT("first_mp4_frame_after")));
			}
		}
		const FString ExpectedMp4FramesPath = bIndexFilmed ? Mp4FramesPath : FString();
		const int32 ExpectedFirstMp4FrameAfter = bIndexFilmed ? 1 : INDEX_NONE;
		TestTrue(FString::Printf(TEXT("%s: the result's Mp4FramesPath (%s)"), Case.Name, *Result.Mp4FramesPath),
			bIndexFilmed ? FPaths::IsSamePath(Result.Mp4FramesPath, ExpectedMp4FramesPath) : Result.Mp4FramesPath.IsEmpty());
		if (TestEqual(FString::Printf(TEXT("%s: one client"), Case.Name), Result.Clients.Num(), 1))
		{
			TestTrue(FString::Printf(TEXT("%s: the client's Mp4FramesPath (%s)"), Case.Name, *Result.Clients[0].Mp4FramesPath),
				bIndexFilmed ? FPaths::IsSamePath(Result.Clients[0].Mp4FramesPath, ExpectedMp4FramesPath) : Result.Clients[0].Mp4FramesPath.IsEmpty());
			TestTrue(FString::Printf(TEXT("%s: the client's shot end's first mp4 frame"), Case.Name),
				Result.Clients[0].ShotsEnded.Num() == 1 && Result.Clients[0].ShotsEnded[0].FirstMp4FrameAfter == ExpectedFirstMp4FrameAfter);
			TestTrue(FString::Printf(TEXT("%s: the client's FrameSize"), Case.Name), Result.Clients[0].FrameSize == FIntPoint(128, 96));
		}
	}
	return true;
}

// A backfill republishes a run's capture counts as filmed, and null where the reloaded manifest has none: a Fixed run's
// readback counts, a software-encoded Realtime run's encoder and still counts along with its h264_mf codec, and none at all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckBackfillCountsTest,
	"PlayCheck.Postprocess.BackfillRepublishesCaptureCounts", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckBackfillCountsTest::RunTest(const FString& Parameters)
{
	if (PlayCheckMp4EncoderTest::SkipWithoutMediaFoundation(*this))
	{
		return true;
	}
	struct FCountCase
	{
		const TCHAR* Name;
		const TCHAR* TimingMode;
		const TCHAR* FilmedCodec;
		TMap<FString, int32> FilmedCounts;
		const TCHAR* ExpectedCodec;
	};
	const TCHAR* const CountKeys[] = { TEXT("realtime_encoder_dropped_frames"), TEXT("realtime_encoder_fence_timeouts"), TEXT("realtime_dropped_stills"),
		TEXT("capture_readback_waits"), TEXT("capture_readback_longest_wait_ms"), TEXT("capture_readback_dropped") };
	const TArray<FCountCase> Cases = {
		{ TEXT("backfill_counts_fixed"), TEXT("fixed"), nullptr,
			{ { TEXT("capture_readback_waits"), 3 }, { TEXT("capture_readback_longest_wait_ms"), 12 }, { TEXT("capture_readback_dropped"), 1 } }, TEXT("h264_mf") },
		{ TEXT("backfill_counts_rt_software"), TEXT("realtime"), TEXT("h264_mf"),
			{ { TEXT("realtime_encoder_dropped_frames"), 5 }, { TEXT("realtime_encoder_fence_timeouts"), 0 }, { TEXT("realtime_dropped_stills"), 2 } },
			TEXT("h264_mf") },
		{ TEXT("backfill_counts_rt_absent"), TEXT("realtime"), TEXT("nvenc_h264"), {}, TEXT("nvenc_h264") },
	};
	for (const FCountCase& Case : Cases)
	{
		const FString RunDirectory = PlayCheckComposeTest::TransientRoot() / Case.Name;
		ON_SCOPE_EXIT { PlayCheckComposeTest::DeleteRunDirectory(RunDirectory); };
		const bool bRealtime = FString(Case.TimingMode) == TEXT("realtime");
		TestTrue(FString::Printf(TEXT("%s: run written"), Case.Name), PlayCheckComposeTest::WriteSyntheticRunWith(
			RunDirectory, 128, 96, 3, 24, Case.TimingMode,
			[&Case, bRealtime](FJsonObject& Manifest)
			{
				for (const TPair<FString, int32>& Count : Case.FilmedCounts)
				{
					Manifest.SetNumberField(Count.Key, Count.Value);
				}
				if (bRealtime)
				{
					// Filmed with no index, as a failed mp4 is.
					Manifest.SetStringField(TEXT("mp4_status"), TEXT("failed"));
					Manifest.SetStringField(TEXT("mp4_codec_used"), Case.FilmedCodec);
					Manifest.SetStringField(TEXT("mp4_error"), TEXT("filmed failure"));
					Manifest.SetArrayField(TEXT("frame_size"), PlayCheckMp4EncoderTest::MakeSizeArray(128, 96));
					Manifest.SetField(TEXT("mp4_size"), MakeShared<FJsonValueNull>());
					Manifest.SetField(TEXT("mp4_frames_path"), MakeShared<FJsonValueNull>());
					Manifest.SetField(TEXT("mp4_frame_count"), MakeShared<FJsonValueNull>());
				}
			}));
		if (bRealtime)
		{
			TestTrue(FString::Printf(TEXT("%s: filmed mp4 planted"), Case.Name),
				FFileHelper::SaveStringToFile(TEXT("filmed footage"), *(RunDirectory / (FString(Case.Name) + TEXT(".mp4")))));
		}
		FPlayCheckBurstResult Result;
		if (!PlayCheckComposeTest::PostprocessToResult(*this, RunDirectory, FPlayCheckBurstOptions(), Result))
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("%s: backfill succeeded (%s)"), Case.Name, *Result.FailureReason), Result.bSuccess);
		TestEqual(FString::Printf(TEXT("%s: codec"), Case.Name), Result.Mp4CodecUsed, FString(Case.ExpectedCodec));
		if (bRealtime)
		{
			TestEqual(FString::Printf(TEXT("%s: the filmed status, not a re-encode"), Case.Name), Result.Mp4Status, FString(TEXT("failed")));
		}
		FString ManifestText;
		TSharedPtr<FJsonObject> Manifest;
		const bool bRead = FFileHelper::LoadFileToString(ManifestText, *(RunDirectory / TEXT("manifest.json")))
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestText), Manifest) && Manifest.IsValid();
		if (!TestTrue(FString::Printf(TEXT("%s: rewritten manifest reads back"), Case.Name), bRead))
		{
			continue;
		}
		for (const TCHAR* const Key : CountKeys)
		{
			if (const int32* const Filmed = Case.FilmedCounts.Find(Key))
			{
				int32 Published = -1;
				TestTrue(FString::Printf(TEXT("%s: %s republished as %d"), Case.Name, Key, *Filmed),
					Manifest->TryGetNumberField(Key, Published) && Published == *Filmed);
			}
			else
			{
				TestTrue(FString::Printf(TEXT("%s: %s null when the filmed manifest has none"), Case.Name, Key), Manifest->HasTypedField<EJson::Null>(Key));
			}
		}
	}
	return true;
}

// A Fixed run's backfill re-encodes its mp4 even when the options handed to Postprocess ask for
// realtime: a backfill never runs the recorder, so the option must not send it down the live
// realtime branch, which encodes nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckBackfillIgnoresRealtimeOptionTest,
	"PlayCheck.Postprocess.FixedRunIgnoresRealtimeOption", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckBackfillIgnoresRealtimeOptionTest::RunTest(const FString& Parameters)
{
	if (PlayCheckMp4EncoderTest::SkipWithoutMediaFoundation(*this))
	{
		return true;
	}
	const FString RunDirectory = PlayCheckComposeTest::TransientRoot() / TEXT("backfill_fixed");
	ON_SCOPE_EXIT { PlayCheckComposeTest::DeleteRunDirectory(RunDirectory); };
	TestTrue(TEXT("run written"), PlayCheckComposeTest::WriteSyntheticRun(RunDirectory, 128, 96, 6, 30, TEXT("fixed")));
	FPlayCheckBurstOptions Options;
	Options.bRealtime = true;

	FPlayCheckBurstResult Result;
	if (!PlayCheckComposeTest::PostprocessToResult(*this, RunDirectory, Options, Result))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("backfill succeeded (%s)"), *Result.FailureReason), Result.bSuccess);
	TestEqual(FString::Printf(TEXT("mp4 re-encoded (%s)"), *Result.Mp4Error), Result.Mp4Status, FString(TEXT("ok")));
	TestEqual(TEXT("codec"), Result.Mp4CodecUsed, FString(TEXT("h264_mf")));
	TestTrue(TEXT("mp4 on disk"), IFileManager::Get().FileSize(*Result.Mp4Path) > 0);
	return true;
}

// A backfill's options rebuild the sheets and the mp4; they never rewrite how the run was filmed. The
// manifest it writes keeps the original label, cadence, warm-up, stamp settings and lost frames.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckBackfillKeepsFilmingFieldsTest,
	"PlayCheck.Postprocess.KeepsFilmingFields", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckBackfillKeepsFilmingFieldsTest::RunTest(const FString& Parameters)
{
	if (PlayCheckMp4EncoderTest::SkipWithoutMediaFoundation(*this))
	{
		return true;
	}
	const FString RunDirectory = PlayCheckComposeTest::TransientRoot() / TEXT("backfill_filming_fields");
	ON_SCOPE_EXIT { PlayCheckComposeTest::DeleteRunDirectory(RunDirectory); };
	TestTrue(TEXT("run written"), PlayCheckComposeTest::WriteSyntheticRunWith(RunDirectory, 128, 96, 4, 30, TEXT("fixed"),
		[](FJsonObject& Manifest)
		{
			Manifest.SetStringField(TEXT("label"), TEXT("filmed"));
			Manifest.SetNumberField(TEXT("interval_render_frames"), 2);
			Manifest.SetNumberField(TEXT("warmup_frames"), 7);
			Manifest.SetBoolField(TEXT("timecode"), true);
			Manifest.SetNumberField(TEXT("requested_frames"), 5);
			Manifest.SetArrayField(TEXT("missing_frames"), { MakeShared<FJsonValueString>(TEXT("lost_frame_0004.png")) });
			Manifest.SetArrayField(TEXT("resolution"), PlayCheckMp4EncoderTest::MakeSizeArray(128, 96));
			Manifest.SetStringField(TEXT("frame_source"), TEXT("render_target"));
			Manifest.SetArrayField(TEXT("frame_size"), PlayCheckMp4EncoderTest::MakeSizeArray(128, 96));
			// Not the frames' size, so the re-encode's own is seen to replace it.
			Manifest.SetArrayField(TEXT("mp4_size"), PlayCheckMp4EncoderTest::MakeSizeArray(64, 48));
		}));
	FPlayCheckBurstOptions Options;
	Options.Label = TEXT("backfill");
	Options.IntervalRenderFrames = 1;
	Options.WarmupFrames = 0;
	Options.bTimecode = false;

	FPlayCheckBurstResult Result;
	if (!PlayCheckComposeTest::PostprocessToResult(*this, RunDirectory, Options, Result))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("backfill succeeded (%s)"), *Result.FailureReason), Result.bSuccess);
	TestEqual(TEXT("the result counts the run's lost frame"), Result.MissingFrameCount, 1);

	FString ManifestText;
	TSharedPtr<FJsonObject> Manifest;
	const bool bRead = FFileHelper::LoadFileToString(ManifestText, *(RunDirectory / TEXT("manifest.json")))
		&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestText), Manifest) && Manifest.IsValid();
	if (!TestTrue(TEXT("rewritten manifest reads back"), bRead))
	{
		return false;
	}
	TestEqual(TEXT("label"), Manifest->GetStringField(TEXT("label")), FString(TEXT("filmed")));
	TestEqual(TEXT("interval_render_frames"), Manifest->GetIntegerField(TEXT("interval_render_frames")), 2);
	TestEqual(TEXT("warmup_frames"), Manifest->GetIntegerField(TEXT("warmup_frames")), 7);
	TestTrue(TEXT("timecode"), Manifest->GetBoolField(TEXT("timecode")));
	TestEqual(TEXT("requested_frames"), Manifest->GetIntegerField(TEXT("requested_frames")), 5);
	TestEqual(TEXT("delivered_frames"), Manifest->GetIntegerField(TEXT("delivered_frames")), 4);
	const TArray<TSharedPtr<FJsonValue>>& MissingFrames = Manifest->GetArrayField(TEXT("missing_frames"));
	TestTrue(TEXT("missing_frames kept"), MissingFrames.Num() == 1 && MissingFrames[0]->AsString() == TEXT("lost_frame_0004.png"));
	TestTrue(TEXT("resolution kept"), PlayCheckMp4EncoderTest::HasSize(*Manifest, TEXT("resolution"), 128, 96));
	FString FrameSource;
	TestTrue(TEXT("frame_source kept"), Manifest->TryGetStringField(TEXT("frame_source"), FrameSource) && FrameSource == TEXT("render_target"));
	TestTrue(TEXT("frame_size kept"), PlayCheckMp4EncoderTest::HasSize(*Manifest, TEXT("frame_size"), 128, 96));
	TestTrue(FString::Printf(TEXT("mp4_size is the re-encode's (%s)"), *Result.Mp4Status),
		PlayCheckMp4EncoderTest::HasSize(*Manifest, TEXT("mp4_size"), 128, 96));
	if (TestEqual(TEXT("one client"), Result.Clients.Num(), 1))
	{
		TestTrue(TEXT("the client's FrameSize"), Result.Clients[0].FrameSize == FIntPoint(128, 96));
		TestEqual(TEXT("the client's FrameSource"), Result.Clients[0].FrameSource, FString(TEXT("render_target")));
	}
	return true;
}

// A backfill's result and the manifest it writes agree on why frames were lost and on the lighting recipe's state, and
// both come from the manifest it reloaded: as filmed when that has them, none and null when it has not, whatever the
// run before it on the same manager reported.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckBackfillLostFrameReasonsTest,
	"PlayCheck.Postprocess.KeepsLostFrameReasons", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckBackfillLostFrameReasonsTest::RunTest(const FString& Parameters)
{
	if (PlayCheckMp4EncoderTest::SkipWithoutMediaFoundation(*this))
	{
		return true;
	}
	const TCHAR* const FilmedFields[] = { TEXT("missing_frame_reasons"), TEXT("failure_cause"), TEXT("lighting_recipe_suppressed") };
	const auto ReadManifest = [this](const FString& RunDirectory) -> TSharedPtr<FJsonObject>
	{
		FString ManifestText;
		TSharedPtr<FJsonObject> Manifest;
		const bool bRead = FFileHelper::LoadFileToString(ManifestText, *(RunDirectory / TEXT("manifest.json")))
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestText), Manifest) && Manifest.IsValid();
		TestTrue(FString::Printf(TEXT("%s: rewritten manifest reads back"), *FPaths::GetCleanFilename(RunDirectory)), bRead);
		return bRead ? Manifest : nullptr;
	};

	const FString RunWithReasons = PlayCheckComposeTest::TransientRoot() / TEXT("backfill_lost_reasons");
	const FString RunWithout = PlayCheckComposeTest::TransientRoot() / TEXT("backfill_no_lost_reasons");
	ON_SCOPE_EXIT
	{
		PlayCheckComposeTest::DeleteRunDirectory(RunWithReasons);
		PlayCheckComposeTest::DeleteRunDirectory(RunWithout);
	};

	TestTrue(TEXT("filmed with reasons: run written"), PlayCheckComposeTest::WriteSyntheticRunWith(RunWithReasons, 128, 96, 4, 30, TEXT("fixed"),
		[](FJsonObject& Manifest)
		{
			Manifest.SetNumberField(TEXT("requested_frames"), 7);
			Manifest.SetArrayField(TEXT("missing_frames"), { MakeShared<FJsonValueString>(TEXT("lost_frame_0004.png")),
				MakeShared<FJsonValueString>(TEXT("lost_frame_0005.png")), MakeShared<FJsonValueString>(TEXT("lost_frame_0006.png")) });
			const TSharedRef<FJsonObject> Reasons = MakeShared<FJsonObject>();
			Reasons->SetNumberField(TEXT("readback_slot"), 2);
			Reasons->SetNumberField(TEXT("png_write_failed"), 1);
			Manifest.SetObjectField(TEXT("missing_frame_reasons"), Reasons);
			Manifest.SetField(TEXT("failure_cause"), MakeShared<FJsonValueNull>());
			Manifest.SetBoolField(TEXT("lighting_recipe_suppressed"), true);
		}));
	FPlayCheckBurstResult Filmed;
	if (!PlayCheckComposeTest::PostprocessToResult(*this, RunWithReasons, FPlayCheckBurstOptions(), Filmed))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("filmed with reasons: backfill succeeded (%s)"), *Filmed.FailureReason), Filmed.bSuccess);
	TestEqual(TEXT("filmed with reasons: the lost frames"), Filmed.MissingFrameCount, 3);
	TestEqual(TEXT("filmed with reasons: two reasons reloaded"), Filmed.MissingFrameReasons.Num(), 2);
	TestEqual(TEXT("filmed with reasons: readback_slot"), Filmed.MissingFrameReasons.FindRef(TEXT("readback_slot")), 2);
	TestEqual(TEXT("filmed with reasons: png_write_failed"), Filmed.MissingFrameReasons.FindRef(TEXT("png_write_failed")), 1);
	TestTrue(TEXT("filmed with reasons: the recipe was suppressed"), Filmed.bLightingRecipeSuppressed);
	TestTrue(TEXT("filmed with reasons: no cause"), Filmed.FailureCause.IsEmpty());
	if (TestEqual(TEXT("filmed with reasons: one client"), Filmed.Clients.Num(), 1))
	{
		TestEqual(TEXT("filmed with reasons: the client's readback_slot"), Filmed.Clients[0].MissingFrameReasons.FindRef(TEXT("readback_slot")), 2);
		TestEqual(TEXT("filmed with reasons: the client's png_write_failed"), Filmed.Clients[0].MissingFrameReasons.FindRef(TEXT("png_write_failed")), 1);
	}
	if (const TSharedPtr<FJsonObject> Manifest = ReadManifest(RunWithReasons))
	{
		const TSharedPtr<FJsonObject>* Reasons = nullptr;
		if (TestTrue(TEXT("filmed with reasons: missing_frame_reasons republished"), Manifest->TryGetObjectField(TEXT("missing_frame_reasons"), Reasons)))
		{
			int32 ReadbackSlot = 0;
			int32 PngWriteFailed = 0;
			TestTrue(TEXT("filmed with reasons: with the filmed counts"), (*Reasons)->Values.Num() == 2
				&& (*Reasons)->TryGetNumberField(TEXT("readback_slot"), ReadbackSlot) && ReadbackSlot == 2
				&& (*Reasons)->TryGetNumberField(TEXT("png_write_failed"), PngWriteFailed) && PngWriteFailed == 1);
		}
		bool bRecipeSuppressed = false;
		TestTrue(TEXT("filmed with reasons: lighting_recipe_suppressed republished true"),
			Manifest->TryGetBoolField(TEXT("lighting_recipe_suppressed"), bRecipeSuppressed) && bRecipeSuppressed);
		TestTrue(TEXT("filmed with reasons: failure_cause stays null"), Manifest->HasTypedField<EJson::Null>(TEXT("failure_cause")));
	}

	TestTrue(TEXT("filmed without: run written"), PlayCheckComposeTest::WriteSyntheticRunWith(RunWithout, 128, 96, 4, 30, TEXT("fixed"),
		[](FJsonObject& Manifest)
		{
			Manifest.SetNumberField(TEXT("requested_frames"), 5);
			Manifest.SetArrayField(TEXT("missing_frames"), { MakeShared<FJsonValueString>(TEXT("lost_frame_0004.png")) });
		}));
	// Twice: from a manifest with no such fields, then from the one that backfill wrote, where they are null.
	for (const TCHAR* const Pass : { TEXT("filmed without"), TEXT("filmed without, again") })
	{
		FPlayCheckBurstResult Result;
		if (!PlayCheckComposeTest::PostprocessToResult(*this, RunWithout, FPlayCheckBurstOptions(), Result))
		{
			return false;
		}
		TestTrue(FString::Printf(TEXT("%s: backfill succeeded (%s)"), Pass, *Result.FailureReason), Result.bSuccess);
		TestEqual(FString::Printf(TEXT("%s: the lost frame"), Pass), Result.MissingFrameCount, 1);
		TestTrue(FString::Printf(TEXT("%s: no reason is known for it"), Pass), Result.MissingFrameReasons.IsEmpty());
		TestFalse(FString::Printf(TEXT("%s: the recipe is not reported suppressed"), Pass), Result.bLightingRecipeSuppressed);
		if (TestEqual(FString::Printf(TEXT("%s: one client"), Pass), Result.Clients.Num(), 1))
		{
			TestTrue(FString::Printf(TEXT("%s: nor has the client a reason"), Pass), Result.Clients[0].MissingFrameReasons.IsEmpty());
		}
		if (const TSharedPtr<FJsonObject> Manifest = ReadManifest(RunWithout))
		{
			for (const TCHAR* const Field : FilmedFields)
			{
				TestTrue(FString::Printf(TEXT("%s: %s is null"), Pass, Field), Manifest->HasTypedField<EJson::Null>(Field));
			}
		}
	}
	return true;
}

// Shutdown that finds a backfill's encode already finished completes the run rather than aborting
// it: the result is a success with its mp4, and the manifest is rewritten to say so.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckShutdownAfterFinishedEncodeTest,
	"PlayCheck.Postprocess.ShutdownAfterFinishedEncodeCompletesRun", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckShutdownAfterFinishedEncodeTest::RunTest(const FString& Parameters)
{
	if (PlayCheckMp4EncoderTest::SkipWithoutMediaFoundation(*this))
	{
		return true;
	}
	const FString RunDirectory = PlayCheckComposeTest::TransientRoot() / TEXT("backfill_shutdown");
	ON_SCOPE_EXIT { PlayCheckComposeTest::DeleteRunDirectory(RunDirectory); };
	TestTrue(TEXT("run written"), PlayCheckComposeTest::WriteSyntheticRun(RunDirectory, 128, 96, 3, 30, TEXT("fixed")));
	FPlayCheckBurstManager& Manager = FPlayCheckModule::Get();
	if (!Manager.IsIdle())
	{
		AddError(TEXT("a capture is in flight -- run this with no capture running"));
		return false;
	}
	FString Error;
	const uint64 Token = Manager.Postprocess(RunDirectory, FPlayCheckBurstOptions(), Error);
	if (!TestNotEqual(FString::Printf(TEXT("the backfill starts (%s)"), *Error), Token, uint64(0)))
	{
		return false;
	}

	// Tick into EncodingMp4, then stop ticking so the finished encode is never collected, and wait
	// for the encode to publish its mp4: the move over the final path is its last step, after the
	// last cancel check, so from then on its outcome is a success whatever the cancel flag says.
	const FString Mp4Path = RunDirectory / TEXT("backfill_shutdown.mp4");
	const double DeadlineSeconds = FPlatformTime::Seconds() + 60.0;
	while (Manager.GetState() != EPlayCheckBurstState::EncodingMp4 && Manager.GetState() != EPlayCheckBurstState::Completed
		&& Manager.GetState() != EPlayCheckBurstState::Failed && FPlatformTime::Seconds() < DeadlineSeconds)
	{
		Manager.Tick(1.0f / 60.0f);
		FPlatformProcess::Sleep(0.001f);
	}
	if (!TestEqual(TEXT("the backfill reached EncodingMp4"), Manager.GetState(), EPlayCheckBurstState::EncodingMp4))
	{
		// Never leave a busy manager, or its aborted run's parked result, to the tests that follow.
		Manager.AbortForShutdown();
		FPlayCheckBurstResult AbortedResult;
		Manager.TryConsumeResult(Token, AbortedResult);
		return false;
	}
	while (!IFileManager::Get().FileExists(*Mp4Path) && FPlatformTime::Seconds() < DeadlineSeconds)
	{
		FPlatformProcess::Sleep(0.01f);
	}
	TestTrue(TEXT("the encode published its mp4 before the shutdown"), IFileManager::Get().FileExists(*Mp4Path));

	AddExpectedMessagePlain(TEXT("module_shutdown while state=EncodingMp4"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("had already finished"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	TestEqual(TEXT("shutdown releases this run"), Manager.AbortForShutdown(), Token);
	TestTrue(TEXT("the manager is idle"), Manager.IsIdle());

	FPlayCheckBurstResult Result;
	if (TestTrue(TEXT("the run's result is served"), Manager.TryConsumeResult(Token, Result)))
	{
		TestTrue(FString::Printf(TEXT("the run succeeded (%s)"), *Result.FailureReason), Result.bSuccess);
		TestEqual(TEXT("its mp4 is ok"), Result.Mp4Status, FString(TEXT("ok")));
		TestEqual(TEXT("its mp4 path is published"), Result.Mp4Path, Mp4Path);
	}
	FString ManifestText;
	TSharedPtr<FJsonObject> Manifest;
	const bool bManifestRead = FFileHelper::LoadFileToString(ManifestText, *(RunDirectory / TEXT("manifest.json")))
		&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestText), Manifest) && Manifest.IsValid();
	if (TestTrue(TEXT("the manifest reads back"), bManifestRead))
	{
		TestEqual(TEXT("the manifest was rewritten with the finished mp4"), Manifest->GetStringField(TEXT("mp4_status")), FString(TEXT("ok")));
		TestEqual(TEXT("and its codec"), Manifest->GetStringField(TEXT("mp4_codec_used")), FString(TEXT("h264_mf")));
	}
	return true;
}

// A manifest claiming a negative delivered_frames is refused by name before it can become an array
// bound, rather than reaching the encode and failing there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckBackfillRefusesNegativeFramesTest,
	"PlayCheck.Postprocess.RefusesNegativeDeliveredFrames", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckBackfillRefusesNegativeFramesTest::RunTest(const FString& Parameters)
{
	const FString RunDirectory = PlayCheckComposeTest::TransientRoot() / TEXT("backfill_negative");
	ON_SCOPE_EXIT { PlayCheckComposeTest::DeleteRunDirectory(RunDirectory); };
	TestTrue(TEXT("run written"), PlayCheckComposeTest::WriteSyntheticRunWith(RunDirectory, 64, 64, 3, 30, TEXT("fixed"),
		[](FJsonObject& Manifest) { Manifest.SetNumberField(TEXT("delivered_frames"), -3); }));

	FPlayCheckBurstManager& Manager = FPlayCheckModule::Get();
	if (!Manager.IsIdle())
	{
		AddError(TEXT("a capture is in flight -- run this with no capture running"));
		return false;
	}
	AddExpectedErrorPlain(TEXT("delivered_frames=-3, which is negative"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("manifest.json missing or malformed"), EAutomationExpectedErrorFlags::Contains, 1);
	FString Error;
	const uint64 Token = Manager.Postprocess(RunDirectory, FPlayCheckBurstOptions(), Error);
	TestEqual(TEXT("refused"), Token, uint64(0));
	TestFalse(TEXT("with a reason"), Error.IsEmpty());
	TestTrue(TEXT("the manager stays idle"), Manager.IsIdle());
	return true;
}

// A frames[] entry with a directory part is refused: the backfill reads entries as given, so one could
// pull another run's PNGs into this run's sheets and mp4.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckBackfillRefusesFramesOutsideRunTest,
	"PlayCheck.Postprocess.RefusesFramesOutsideRunDirectory", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckBackfillRefusesFramesOutsideRunTest::RunTest(const FString& Parameters)
{
	const FString RunDirectory = PlayCheckComposeTest::TransientRoot() / TEXT("backfill_escape");
	ON_SCOPE_EXIT { PlayCheckComposeTest::DeleteRunDirectory(RunDirectory); };
	TestTrue(TEXT("run written"), PlayCheckComposeTest::WriteSyntheticRunWith(RunDirectory, 64, 64, 2, 30, TEXT("fixed"),
		[](FJsonObject& Manifest)
		{
			TArray<TSharedPtr<FJsonValue>> Frames = Manifest.GetArrayField(TEXT("frames"));
			Frames[1] = MakeShared<FJsonValueString>(TEXT("../other_run/") + Frames[1]->AsString());
			Manifest.SetArrayField(TEXT("frames"), Frames);
		}));

	FPlayCheckBurstManager& Manager = FPlayCheckModule::Get();
	if (!Manager.IsIdle())
	{
		AddError(TEXT("a capture is in flight -- run this with no capture running"));
		return false;
	}
	AddExpectedErrorPlain(TEXT("which is not a filename inside the run directory"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("manifest.json missing or malformed"), EAutomationExpectedErrorFlags::Contains, 1);
	FString Error;
	const uint64 Token = Manager.Postprocess(RunDirectory, FPlayCheckBurstOptions(), Error);
	TestEqual(TEXT("refused"), Token, uint64(0));
	TestTrue(TEXT("the manager stays idle"), Manager.IsIdle());
	return true;
}

// A run killed before its manifest was written: Postprocess fails, naming every partial mp4 of its tag, its clients' and
// combined.mp4's included, and no other mp4.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckMissingManifestNamesPartialsTest,
	"PlayCheck.Postprocess.MissingManifestNamesPartials", PlayCheckMp4EncoderTest::Flags)

bool FPlayCheckMissingManifestNamesPartialsTest::RunTest(const FString& Parameters)
{
	const FString TagDirectory = PlayCheckComposeTest::TransientRoot() / TEXT("crashed");
	const FString RunDirectory = TagDirectory / TEXT("20261109-120000");
	ON_SCOPE_EXIT { PlayCheckComposeTest::DeleteRunDirectory(TagDirectory); };
	PlayCheckComposeTest::DeleteRunDirectory(TagDirectory);
	const TArray<FString> Named = {
		RunDirectory / TEXT("combined.partial.mp4"),
		RunDirectory / TEXT("combined.partial.20261109-115959.mp4"),
		RunDirectory / TEXT("client_1") / TEXT("crashed.partial.mp4"),
	};
	const TArray<FString> NotNamed = {
		RunDirectory / TEXT("combined.partial.test.mp4"),
		RunDirectory / TEXT("client_1") / TEXT("other.partial.mp4"),
		RunDirectory / TEXT("nested") / TEXT("crashed.partial.20261109-100000.mp4"),
	};
	for (const FString& Path : Named)
	{
		TestTrue(FString::Printf(TEXT("%s planted"), *Path), PlayCheckComposeTest::PlantPartialMp4(Path, true));
	}
	for (const FString& Path : NotNamed)
	{
		TestTrue(FString::Printf(TEXT("%s planted"), *Path), PlayCheckComposeTest::PlantPartialMp4(Path, true));
	}

	FPlayCheckBurstManager& Manager = FPlayCheckModule::Get();
	if (!Manager.IsIdle())
	{
		AddError(TEXT("a capture is in flight -- run this with no capture running"));
		return false;
	}
	AddExpectedErrorPlain(TEXT("manifest.json"), EAutomationExpectedErrorFlags::Contains, 0);
	FString Error;
	const uint64 Token = Manager.Postprocess(RunDirectory, FPlayCheckBurstOptions(), Error);
	TestEqual(TEXT("refused"), Token, uint64(0));
	TestTrue(TEXT("the manager stays idle"), Manager.IsIdle());
	for (const FString& Path : Named)
	{
		// Not the error itself: it holds "manifest.json", which the expected-error filter above would swallow.
		TestTrue(FString::Printf(TEXT("the error names %s"), *FPaths::GetCleanFilename(Path)), Error.Contains(Path));
	}
	for (const FString& Path : NotNamed)
	{
		TestFalse(FString::Printf(TEXT("the error does not name %s"), *FPaths::GetCleanFilename(Path)), Error.Contains(FPaths::GetCleanFilename(Path)));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

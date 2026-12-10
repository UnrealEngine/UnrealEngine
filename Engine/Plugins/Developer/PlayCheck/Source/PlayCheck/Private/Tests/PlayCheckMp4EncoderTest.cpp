// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include <atomic>
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Tasks/Task.h"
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

// A cancel -- a module shutdown mid-encode -- deletes only its own partial file. The mp4 already at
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

#endif // WITH_DEV_AUTOMATION_TESTS

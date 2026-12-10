// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IoStoreDependencyViewer.h"
#include "IoStoreLoader.h"

#include "HAL/FileManager.h"
#include "IO/IoStore.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogContainerLoadTest, Log, All);

namespace ContainerLoadTest
{
	struct FTestContext
	{
		FString TempDir;
		int32 NumPassed = 0;
		int32 NumFailed = 0;

		FTestContext()
		{
			TempDir = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("ContainerLoadUnitTest"));
			IFileManager::Get().DeleteDirectory(*TempDir, false, true);
			IFileManager::Get().MakeDirectory(*TempDir, true);
		}

		~FTestContext()
		{
			IFileManager::Get().DeleteDirectory(*TempDir, false, true);
		}

		void Report(const FString& TestName, bool bPassed)
		{
			if (bPassed)
			{
				UE_LOGF(LogContainerLoadTest, Display, "  [PASS] %ls", *TestName);
				++NumPassed;
			}
			else
			{
				UE_LOGF(LogContainerLoadTest, Error, "  [FAIL] %ls", *TestName);
				++NumFailed;
			}
		}
	};

	// A .utoc the loader must reject: correct magic so it is recognised as a TOC at all, then a
	// version far above anything the engine defines. That is the shape of the real failure this
	// guards -- a container written by a newer engine -- without needing a cooked build.
	bool WriteUnreadableToc(const FString& FilePath)
	{
		FIoStoreTocHeader Header;
		FMemory::Memzero(&Header, sizeof(Header));
		Header.MakeMagic();
		Header.Version = TNumericLimits<uint8>::Max();

		TArray<uint8> Bytes;
		Bytes.Append(reinterpret_cast<const uint8*>(&Header), sizeof(Header));
		return FFileHelper::SaveArrayToFile(Bytes, *FilePath);
	}
}

bool RunTestContainerLoadUnit()
{
	using namespace ContainerLoadTest;

	UE_LOGF(LogContainerLoadTest, Display, "========================================");
	UE_LOGF(LogContainerLoadTest, Display, "Container load reporting unit tests");
	UE_LOGF(LogContainerLoadTest, Display, "========================================");

	FTestContext Context;

	// The regression this exists for: a load that rejects containers used to report success,
	// because the only record of the failure was a local counter feeding a progress string. An
	// asset count cannot stand in for this -- on the build that exposed it, 90 rejected .utoc
	// files still produced 1.9M assets from their .uondemandtoc siblings.
	const FString PaksDir = FPaths::Combine(Context.TempDir, TEXT("FortniteGame/Content/Paks"));
	IFileManager::Get().MakeDirectory(*PaksDir, true);

	// TWO containers, both failing the same way. One would make the grouping assertion below
	// unfalsifiable: a single failure gives one map entry whether reasons are grouped or keyed
	// per container, so the "90 containers -> one line" behaviour would go unproven.
	const TArray<FString> BadTocNames = { TEXT("pakchunkbad0-WindowsClient"), TEXT("pakchunkbad1-WindowsClient") };

	bool bFixtureWritten = true;
	for (const FString& Name : BadTocNames)
	{
		bFixtureWritten &= WriteUnreadableToc(FPaths::Combine(PaksDir, Name + TEXT(".utoc")));

		// A directory holding .utoc but no .ucas is treated as a partial cloud download and
		// refused before any container is attempted, so the stats would stay zero and prove
		// nothing. A placeholder payload gets the load past that gate and onto the container.
		TArray<uint8> UcasBytes;
		UcasBytes.AddZeroed(16);
		bFixtureWritten &= FFileHelper::SaveArrayToFile(UcasBytes, *FPaths::Combine(PaksDir, Name + TEXT(".ucas")));
	}
	Context.Report(TEXT("Fixture: wrote two containers with a version this tool cannot read"), bFixtureWritten);

	// Bail rather than run the loader on a directory that is not what the assertions assume: a
	// file-system problem would otherwise surface as a run of unrelated counting failures.
	if (!bFixtureWritten)
	{
		UE_LOGF(LogContainerLoadTest, Error,
			"Could not write the test fixture under %ls; skipping the load assertions, which would "
			"all fail for reasons unrelated to container-load reporting.", *PaksDir);
		UE_LOGF(LogContainerLoadTest, Display, "Summary: %d passed, %d failed",
			Context.NumPassed, Context.NumFailed);
		return false;
	}

	TSharedPtr<FIoStoreLoader> Loader = MakeShared<FIoStoreLoader>();
	FLoadingProgressCallbacks Callbacks = FLoadingProgressCallbacks::CreateConsoleCallbacks();
	Loader->LoadFromDirectorySync(Context.TempDir, Callbacks);

	const FContainerLoadStats Stats = Loader->GetContainerLoadStats();
	UE_LOGF(LogContainerLoadTest, Display, "  attempted=%d loaded=%d failed=%d",
		Stats.Attempted, Stats.Loaded, Stats.Failed);

	const int32 ExpectedFailures = BadTocNames.Num();

	Context.Report(TEXT("Unreadable containers are counted as attempted"),
		Stats.Attempted >= ExpectedFailures);
	Context.Report(TEXT("Unreadable containers are counted as failed"),
		Stats.Failed == ExpectedFailures);
	Context.Report(TEXT("A load with a failed container does NOT report complete"), !Stats.IsComplete());
	Context.Report(TEXT("Loaded + failed never exceeds attempted"),
		Stats.Loaded + Stats.Failed <= Stats.Attempted);

	// Grouping is what keeps one version gap from printing once per container; the count has to
	// be the number of containers, not the number of distinct messages.
	int32 ReasonTotal = 0;
	bool bReasonIsVersionRejection = false;
	for (const TPair<FString, int32>& Reason : Stats.FailureReasons)
	{
		ReasonTotal += Reason.Value;
		UE_LOGF(LogContainerLoadTest, Display, "  reason x%d: %ls", Reason.Value, *Reason.Key);
		if (Reason.Key.Contains(UnreadableTocVersionReason))
		{
			bReasonIsVersionRejection = true;
		}
	}
	Context.Report(TEXT("Failure reasons account for every failed container"),
		Stats.FailureReasons.Num() >= 1 && ReasonTotal == Stats.Failed);

	// The headline behaviour: both containers failed the same way, so they must collapse to a
	// single entry carrying a count of two. Keyed per container this would be two entries of one.
	Context.Report(TEXT("Two containers failing the same way group into one reason, not two"),
		Stats.FailureReasons.Num() == 1 && ReasonTotal == ExpectedFailures);

	// Without this the fixture could be rejected for being malformed rather than for its version
	// and the test would still pass, leaving the real 90-of-90 path untested. That path is
	// FContainerLoadTask::Run's "newer engine" gate, reached because PeekTocHeader checks only
	// that the FILE is at least sizeof(FIoStoreTocHeader) bytes and that the magic matches -- it
	// does not look at the header's TocHeaderSize field, so the zeroed fixture reaches the gate.
	Context.Report(TEXT("The container was rejected for its TOC version, not for being malformed"),
		bReasonIsVersionRejection);

	UE_LOGF(LogContainerLoadTest, Display, "========================================");
	UE_LOGF(LogContainerLoadTest, Display, "Summary: %d passed, %d failed",
		Context.NumPassed, Context.NumFailed);
	UE_LOGF(LogContainerLoadTest, Display, "========================================");

	return Context.NumFailed == 0;
}

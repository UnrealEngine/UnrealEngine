// Copyright Epic Games, Inc. All Rights Reserved.

#include "FakeSourceControlProvider.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Features/IModularFeatures.h"
#include "ISourceControlModule.h"
#include "Misc/Guid.h"
#include "SourceControlOperations.h"

namespace UE::EditorToolset::Testing
{
	// The modular feature name SourceControlModule uses to enumerate providers.
	// Defined privately inside SourceControl, so we re-declare the same literal here.
	static const FName SourceControlFeatureName(TEXT("SourceControl"));

	//
	// FFakeSourceControlRevision
	//

	bool FFakeSourceControlRevision::Get(FString& InOutFilename, EConcurrency::Type /*InConcurrency*/) const
	{
		if (Data.MockGetFilePath.IsEmpty())
		{
			return false;
		}
		InOutFilename = Data.MockGetFilePath;
		return true;
	}

	//
	// FFakeSourceControlState
	//

	FSourceControlRevisionPtr FFakeSourceControlState::GetHistoryItem(int32 Index) const
	{
		if (!Data.History.IsValidIndex(Index))
		{
			return nullptr;
		}
		return MakeShared<FFakeSourceControlRevision, ESPMode::ThreadSafe>(Data.History[Index]);
	}

	FSourceControlRevisionPtr FFakeSourceControlState::FindHistoryRevision(int32 InRevisionNumber) const
	{
		for (const FFakeAssetRevisionData& Item : Data.History)
		{
			if (Item.RevisionNumber == InRevisionNumber)
			{
				return MakeShared<FFakeSourceControlRevision, ESPMode::ThreadSafe>(Item);
			}
		}
		return nullptr;
	}

	FSourceControlRevisionPtr FFakeSourceControlState::FindHistoryRevision(const FString& InRevision) const
	{
		for (const FFakeAssetRevisionData& Item : Data.History)
		{
			if (Item.Revision == InRevision)
			{
				return MakeShared<FFakeSourceControlRevision, ESPMode::ThreadSafe>(Item);
			}
		}
		return nullptr;
	}

	FSourceControlRevisionPtr FFakeSourceControlState::GetCurrentRevision() const
	{
		if (Data.History.Num() == 0)
		{
			return nullptr;
		}
		return MakeShared<FFakeSourceControlRevision, ESPMode::ThreadSafe>(Data.History[0]);
	}

	//
	// FFakeSourceControlProvider
	//

	FFakeSourceControlProvider::FFakeSourceControlProvider()
		: InstanceName(*FString::Printf(
			TEXT("FakeSourceControl_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short)))
	{
	}

	void FFakeSourceControlProvider::SetStateFor(const FString& LocalFilePath, FFakeSourceControlStateData InState)
	{
		InState.Filename = LocalFilePath;
		// Propagate the filename to each revision so ISourceControlRevision::GetFilename
		// returns the expected value without the caller having to set it per-entry.
		for (FFakeAssetRevisionData& Revision : InState.History)
		{
			if (Revision.Filename.IsEmpty())
			{
				Revision.Filename = LocalFilePath;
			}
		}
		StateByFile.Add(LocalFilePath, MoveTemp(InState));
	}

	TMap<ISourceControlProvider::EStatus, FString> FFakeSourceControlProvider::GetStatus() const
	{
		return { { EStatus::Enabled,   bIsEnabled ? TEXT("Yes") : TEXT("No") },
		         { EStatus::Connected, bIsEnabled ? TEXT("Yes") : TEXT("No") } };
	}

	ECommandResult::Type FFakeSourceControlProvider::GetState(
		const TArray<FString>& InFiles,
		TArray<FSourceControlStateRef>& OutState,
		EStateCacheUsage::Type /*InStateCacheUsage*/)
	{
		OutState.Reset(InFiles.Num());
		for (const FString& File : InFiles)
		{
			const FFakeSourceControlStateData* Found = StateByFile.Find(File);
			FFakeSourceControlStateData FoundData = Found ? *Found : FFakeSourceControlStateData{};
			FoundData.Filename = File;
			OutState.Add(MakeShared<FFakeSourceControlState, ESPMode::ThreadSafe>(MoveTemp(FoundData)));
		}
		return ECommandResult::Succeeded;
	}

	ECommandResult::Type FFakeSourceControlProvider::Execute(
		const FSourceControlOperationRef& InOperation,
		FSourceControlChangelistPtr /*InChangelist*/,
		const TArray<FString>& /*InFiles*/,
		EConcurrency::Type InConcurrency,
		const FSourceControlOperationComplete& InOperationCompleteDelegate)
	{
		if (InConcurrency == EConcurrency::Asynchronous && bAsyncDispatchFails)
		{
			return ECommandResult::Failed;
		}
		if (InConcurrency == EConcurrency::Synchronous && bSyncOperationFails)
		{
			return ECommandResult::Failed;
		}
		const ECommandResult::Type Outcome =
			(InConcurrency == EConcurrency::Asynchronous && bAsyncOperationFails)
			? ECommandResult::Failed
			: ECommandResult::Succeeded;
		// Populate FNewChangelist with a fake handle when the op is going to be
		// reported as successful. Production providers fill this from server state
		// after the changelist is actually created; the fake just hands back an
		// FFakeSourceControlChangelist with the test-controlled identifier.
		if (Outcome == ECommandResult::Succeeded && InOperation->GetName() == FName("NewChangelist"))
		{
			TSharedRef<FNewChangelist, ESPMode::ThreadSafe> NewOp =
				StaticCastSharedRef<FNewChangelist>(InOperation);
			NewOp->SetNewChangelist(MakeShared<FFakeSourceControlChangelist, ESPMode::ThreadSafe>(
				NextChangelistIdentifier));
		}
		InOperationCompleteDelegate.ExecuteIfBound(InOperation, Outcome);
		return ECommandResult::Succeeded;
	}

	//
	// FScopedFakeSourceControl
	//

	FScopedFakeSourceControl::FScopedFakeSourceControl()
		: Fake(MakeUnique<FFakeSourceControlProvider>())
	{
		ISourceControlModule& Module = ISourceControlModule::Get();
		PreviousProviderName = Module.GetProvider().GetName();

		IModularFeatures::Get().RegisterModularFeature(SourceControlFeatureName, Fake.Get());
		Module.SetProvider(Fake->GetName());
	}

	FScopedFakeSourceControl::~FScopedFakeSourceControl()
	{
		ISourceControlModule& Module = ISourceControlModule::Get();
		// Restore the original provider before unregistering ours — SetProvider asserts
		// if the name isn't found, so the previous provider must still be registered
		// (the default "None" provider always is; live providers stay registered for
		// the editor lifetime).
		Module.SetProvider(PreviousProviderName);
		IModularFeatures::Get().UnregisterModularFeature(SourceControlFeatureName, Fake.Get());
	}
}

#endif  // WITH_DEV_AUTOMATION_TESTS

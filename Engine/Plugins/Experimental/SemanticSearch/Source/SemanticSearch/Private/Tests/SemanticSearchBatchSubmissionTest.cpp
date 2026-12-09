// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetProcessorManager.h"
#include "AssetRegistry/AssetData.h"
#include "Async/Async.h"
#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "DerivedDataRequestOwner.h"
#include "Dom/JsonObject.h"
#include "EditorFramework/AssetImportData.h"
#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IAssetProcessor.h"
#include "Interfaces/IEmbeddingProvider.h"
#include "IO/IoHash.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Serialization/MemoryHasher.h"
#include "Templates/Atomic.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"

namespace UE::SemanticSearch
{
	class FBatchSubmissionTestProvider : public IEmbeddingProvider
	{
	public:
		explicit FBatchSubmissionTestProvider(uint32 InConfigHash)
			: ConfigHash(InConfigHash)
		{
		}

		virtual int32 GetEmbeddingDimension() const override
		{
			return 1;
		}

		virtual uint32 GetConfigHash() const override
		{
			check(IsInGameThread());
			return ConfigHash;
		}

		virtual void GenerateCaptionAsync(
			FCaptionRequest&& Request,
			FOnCaptionComplete&& OnComplete,
			DerivedData::FRequestOwner* Owner) override
		{
			FCaptionResponse Response;
			Response.Caption = FString::Printf(TEXT("Test caption %u"), ConfigHash);
			Response.Keywords = {TEXT("Test")};
			OnComplete(MoveTemp(Response));
		}

		virtual void GenerateEmbeddingAsync(const FStringView Text, FOnEmbeddingComplete&& OnComplete, DerivedData::FRequestOwner* Owner) override
		{
			FEmbeddingResponse Response;
			Response.Embedding = {1.0f};
			OnComplete(MoveTemp(Response));
		}

	private:
		uint32 ConfigHash;
	};

	class FBatchSubmissionTestProcessor : public IAssetProcessor
	{
	public:
		constexpr virtual FStringView GetProcessSubBucketName() const override
		{
			return TEXT("BatchSubmissionTest");
		}

		virtual UClass& GetSupportedClass() const override
		{
			return *UAssetImportData::StaticClass();
		}

		virtual bool SupportDerivedClasses() const override
		{
			return false;
		}

		virtual TSharedPtr<FJsonObject> GetMetadata(const TSharedRef<const FAssetData>& InAsset) const override
		{
			return nullptr;
		}

		virtual bool GenerateAssetHash(const FAssetData& Asset, FMemoryHasherBlake3& Hasher) const override
		{
			FGuid Version = CacheVersion;
			FString AssetPath = Asset.GetObjectPathString();
			Hasher << Version;
			Hasher << AssetPath;
			return true;
		}

		virtual void GenerateCaptionRequest(
			const TSharedRef<const FAssetData>& InAsset,
			bool bUseSlowPath,
			DerivedData::FRequestOwner& RequestOwner,
			FOnRequestComplete OnRequestComplete) const override
		{
			OnRequestComplete(true, FCaptionRequest(), FString(), EAssetIndexFailureReason::None);
		}

	private:
		// Each registration gets fresh cache keys, without clearing another test's DDC entries.
		FGuid CacheVersion = FGuid::NewGuid();
	};

	struct FBatchSubmissionTestResult
	{
		FEventRef Complete;
		FCriticalSection Lock;
		FString Caption;
		FString Error;
		TArray<float> Embedding;
		int32 CompletionCount = 0;
		bool bBatchResultsMatch = true;
	};

	static bool VerifyWorkerCaption(
		FAutomationTestBase& Test,
		const FAssetData& Asset,
		const FAssetIndexingContext& Context,
		const FString& ExpectedCaption)
	{
		const TSharedRef<FBatchSubmissionTestResult> Result = MakeShared<FBatchSubmissionTestResult>();
		TFuture<bool> Submitted = Async(EAsyncExecution::ThreadPool,
			[Asset, Context, Result]()
			{
				return FAssetProcessorManager::Get().GetCaptionData(Asset, Context,
					[Result](FAssetCaptionResult&& Caption, FString&& Error, EAssetIndexFailureReason)
					{
						Result->Caption = MoveTemp(Caption.Caption);
						Result->Error = MoveTemp(Error);
						Result->Complete->Trigger();
					});
			});
		if (!Test.TestTrue(TEXT("A worker caption request accepts its captured context"), Submitted.Get())
			|| !Test.TestTrue(TEXT("The worker caption request completes"), Result->Complete->Wait(30000)))
		{
			return false;
		}
		Test.TestTrue(TEXT("The caption request succeeds"), Result->Error.IsEmpty());
		Test.TestEqual(TEXT("The supplied provider configuration determines the caption"), Result->Caption, ExpectedCaption);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSemanticSearchBatchSubmissionTest,
		"System.SemanticSearch.Indexing.BatchSubmission",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSemanticSearchBatchSubmissionTest::RunTest(const FString& Parameters)
	{
		IConsoleVariable* Enabled = IConsoleManager::Get().FindConsoleVariable(TEXT("SemanticSearch.Enabled"));
		if (!TestNotNull(TEXT("The semantic search feature CVar is registered"), Enabled))
		{
			return false;
		}
		FAssetProcessorManager& Manager = FAssetProcessorManager::Get();
		for (const TPair<UClass*, bool>& Root : Manager.GetSupportedRootClasses())
		{
			if (Root.Key->IsChildOf(UAssetImportData::StaticClass()))
			{
				AddError(TEXT("The test fixture class already has a registered processor."));
				return false;
			}
		}
		const int32 OriginalEnabled = Enabled->GetInt();
		const EConsoleVariableFlags OriginalFlags = Enabled->GetFlags();
		Enabled->Set(1, ECVF_SetByConsole);
		Manager.RegisterAssetProcessor<FBatchSubmissionTestProcessor>();
		ON_SCOPE_EXIT
		{
			Manager.CancelAllTasks();
			Manager.WaitForCancellation();
			Manager.UnregisterAssetProcessor<FBatchSubmissionTestProcessor>();
			Enabled->Set(OriginalEnabled, ECVF_SetByConsole);
			Enabled->SetFlags(OriginalFlags);
		};

		FAssetData Asset;
		Asset.PackageName = FName("/Game/SemanticSearchTests/BatchSubmission");
		Asset.PackagePath = FName("/Game/SemanticSearchTests");
		Asset.AssetName = FName("BatchSubmission");
		Asset.AssetClassPath = UAssetImportData::StaticClass()->GetClassPathName();
		TestTrue(TEXT("The public registry resolves the test processor"), Manager.GetProcessorForAsset(Asset).IsValid());

		FAssetIndexingContext Context = Manager.CaptureIndexingContext();
		Context.EmbeddingProvider = MakeShared<FBatchSubmissionTestProvider>(17);
		Context.ProviderConfigHash = Context.EmbeddingProvider->GetConfigHash();
		if (!VerifyWorkerCaption(*this, Asset, Context, TEXT("Test caption 17")))
		{
			return false;
		}
		FAssetIndexingContext DifferentConfig = Context;
		DifferentConfig.EmbeddingProvider = MakeShared<FBatchSubmissionTestProvider>(18);
		DifferentConfig.ProviderConfigHash = DifferentConfig.EmbeddingProvider->GetConfigHash();
		if (!VerifyWorkerCaption(*this, Asset, DifferentConfig, TEXT("Test caption 18")))
		{
			return false;
		}

		const TSharedRef<FBatchSubmissionTestResult> Result = MakeShared<FBatchSubmissionTestResult>();
		TFuture<bool> Submitted = Async(EAsyncExecution::ThreadPool,
			[Asset, Context, Result]()
			{
				return FAssetProcessorManager::Get().GetIndexingData(Asset, Context,
					[Result](FAssetIndexingResult&& Data, FString&& Error, EAssetIndexFailureReason)
					{
						Result->Caption = MoveTemp(Data.Caption);
						Result->Embedding = MoveTemp(Data.Embedding);
						Result->Error = MoveTemp(Error);
						Result->Complete->Trigger();
					});
			});
		if (!TestTrue(TEXT("A worker combined request accepts its captured context"), Submitted.Get())
			|| !TestTrue(TEXT("The combined request completes"), Result->Complete->Wait(30000)))
		{
			return false;
		}
		TestTrue(TEXT("The combined request succeeds"), Result->Error.IsEmpty());
		TestEqual(TEXT("The combined request returns the caption"), Result->Caption, FString(TEXT("Test caption 17")));
		TestTrue(TEXT("The combined request returns the embedding"), Result->Embedding == TArray<float>{1.0f});

		const TSharedRef<FBatchSubmissionTestResult> BatchResult = MakeShared<FBatchSubmissionTestResult>();
		TFuture<void> BatchSubmitted = Async(EAsyncExecution::ThreadPool,
			[Asset, Context, BatchResult]()
			{
				FAssetData SecondAsset = Asset;
				SecondAsset.AssetName = FName("SecondBatchSubmission");
				const TArray<FAssetData> Assets{Asset, SecondAsset};
				FAssetProcessorManager::Get().BatchGetIndexingData(Assets, Context,
					[BatchResult](const FAssetData&, FAssetIndexingResult&& Data, FString&& Error, EAssetIndexFailureReason)
					{
						FScopeLock Lock(&BatchResult->Lock);
						BatchResult->bBatchResultsMatch &= Error.IsEmpty() && Data.Caption == TEXT("Test caption 17")
							&& Data.Embedding == TArray<float>{1.0f};
						if (++BatchResult->CompletionCount == 2)
						{
							BatchResult->Complete->Trigger();
						}
					});
			});
		BatchSubmitted.Get();
		if (!TestTrue(TEXT("Both worker batch requests complete"), BatchResult->Complete->Wait(30000)))
		{
			return false;
		}
		TestTrue(TEXT("Every batch result has the supplied provider's caption and embedding"), BatchResult->bBatchResultsMatch);

		const TSharedRef<TAtomic<int32>> CallbackCount = MakeShared<TAtomic<int32>>(0);
		FEventRef ResumeSubmission;
		TFuture<TArray<bool>> StaleRequests = Async(EAsyncExecution::ThreadPool,
			[Asset, Context, CallbackCount, &ResumeSubmission]()
			{
				ResumeSubmission->Wait();
				FAssetProcessorManager& WorkerManager = FAssetProcessorManager::Get();
				TArray<bool> Accepted;
				Accepted.Add(WorkerManager.GetCaptionData(Asset, Context,
					[CallbackCount](FAssetCaptionResult&&, FString&&, EAssetIndexFailureReason)
					{
						++*CallbackCount;
					}));
				Accepted.Add(WorkerManager.GetEmbeddingData(Asset, Context,
					[CallbackCount](FAssetEmbeddingResult&&, FString&&, EAssetIndexFailureReason)
					{
						++*CallbackCount;
					}, false));
				Accepted.Add(WorkerManager.GetQuantizedEmbeddingData(Asset, Context, FIoHash(),
					[CallbackCount](FAssetQuantizedEmbeddingResult&&, FString&&, EAssetIndexFailureReason)
					{
						++*CallbackCount;
					}, false));
				Accepted.Add(WorkerManager.GetIndexingData(Asset, Context,
					[CallbackCount](FAssetIndexingResult&&, FString&&, EAssetIndexFailureReason)
					{
						++*CallbackCount;
					}, false));
				Accepted.Add(WorkerManager.GetQuantizedIndexingData(Asset, Context, FIoHash(),
					[CallbackCount](FAssetIndexingResult&&, FString&&, EAssetIndexFailureReason)
					{
						++*CallbackCount;
					}, false));
				const TArray<FAssetData> Assets{Asset};
				WorkerManager.BatchGetIndexingData(Assets, Context,
					[CallbackCount](const FAssetData&, FAssetIndexingResult&&, FString&&, EAssetIndexFailureReason)
					{
						++*CallbackCount;
					}, false);
				WorkerManager.BatchGetQuantizedIndexingData(Assets, Context, FIoHash(),
					[CallbackCount](const FAssetData&, FAssetIndexingResult&&, FString&&, EAssetIndexFailureReason)
					{
						++*CallbackCount;
					}, false);
				return Accepted;
			});
		Manager.CancelAllTasks();
		TestFalse(TEXT("Cancellation invalidates the captured context immediately"), Manager.IsIndexingContextCurrent(Context));
		TestTrue(TEXT("The captured context observes cancellation"), Context.IsCanceled());
		ResumeSubmission->Trigger();
		const TArray<bool> Accepted = StaleRequests.Get();
		TestFalse(TEXT("A delayed caption request rejects a canceled context"), Accepted[0]);
		TestFalse(TEXT("A delayed embedding request rejects a canceled context"), Accepted[1]);
		TestFalse(TEXT("A delayed quantized embedding request rejects a canceled context"), Accepted[2]);
		TestFalse(TEXT("A delayed indexing request rejects a canceled context"), Accepted[3]);
		TestFalse(TEXT("A delayed quantized indexing request rejects a canceled context"), Accepted[4]);
		Manager.WaitForCancellation();
		TestEqual(TEXT("Rejected single and batch requests do not invoke callbacks"), CallbackCount->Load(), 0);

		FAssetIndexingContext NewContext = Manager.CaptureIndexingContext();
		NewContext.EmbeddingProvider = Context.EmbeddingProvider;
		NewContext.ProviderConfigHash = Context.ProviderConfigHash;
		TestTrue(TEXT("A newly captured context is current"), Manager.IsIndexingContextCurrent(NewContext));
		VerifyWorkerCaption(*this, Asset, NewContext, TEXT("Test caption 17"));
		return true;
	}
}

#endif

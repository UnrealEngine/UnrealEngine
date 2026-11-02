// Copyright Epic Games, Inc. All Rights Reserved.

#include "ISemanticSearchModule.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetProcessorManager.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Misc/CoreDelegates.h"
#include "UObject/Package.h"
#include "SemanticSearchModule.h"
#include "HybridSearchIndex.h"
#include "EmbeddingProviders/SemanticHttpUtils.h"
#include "HttpModule.h"
#include "HttpRequestAdapter.h"
#include "Interfaces/IHttpRequest.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/NumericLimits.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Settings/SemanticSearchSettings.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/Function.h"
#include "Dom/JsonObject.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "Logging/LogVerbosity.h"
#include <atomic>
#include "UObject/UObjectGlobals.h"

namespace UE::SemanticSearch::Private
{

class FFeatureToggleHttpRequest : public FHttpRequestAdapterBase
{
public:
	FFeatureToggleHttpRequest()
		: FHttpRequestAdapterBase(FHttpModule::Get().CreateRequest())
	{
	}

	virtual bool ProcessRequest() override
	{
		++StartCount;
		if (OnStarted)
		{
			OnStarted();
		}
		return true;
	}

	virtual void CancelRequest() override
	{
		++CancelCount;
		if (bCompleteOnCancel)
		{
			Complete();
		}
	}

	void Complete()
	{
		OnProcessRequestComplete().ExecuteIfBound(AsShared(), nullptr, false);
	}

	bool bCompleteOnCancel = true;
	int32 StartCount = 0;
	int32 CancelCount = 0;
	TFunction<void()> OnStarted;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSemanticSearchFeatureToggleTest,
	"System.SemanticSearch.FeatureToggle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSemanticSearchFeatureToggleTest::RunTest(const FString& Parameters)
{
	IConsoleManager& ConsoleManager = IConsoleManager::Get();
	IConsoleVariable* Enabled = ConsoleManager.FindConsoleVariable(TEXT("SemanticSearch.Enabled"));
	if (!TestNotNull(TEXT("Feature CVar is registered"), Enabled))
	{
		return false;
	}

	ISemanticSearchModule& Module = ISemanticSearchModule::Get();
	const int32 OriginalValue = Enabled->GetInt();
	const EConsoleVariableFlags OriginalFlags = Enabled->GetFlags();
	USemanticSearchSettings* Settings = GetMutableDefault<USemanticSearchSettings>();
	const bool bOriginalAutoIndex = Settings->bAutoIndexCachedOnStartup;
	Settings->bAutoIndexCachedOnStartup = false;
	ON_SCOPE_EXIT
	{
		Enabled->Set(OriginalValue, ECVF_SetByConsole);
		Enabled->SetFlags(OriginalFlags);
		ConsoleManager.CallAllConsoleVariableSinks();
		Settings->bAutoIndexCachedOnStartup = bOriginalAutoIndex;
	};

	Enabled->Set(1, ECVF_SetByConsole);
	ConsoleManager.CallAllConsoleVariableSinks();
	Module.Initialize();
	const TSharedPtr<IEmbeddingProvider> Provider = Module.GetEmbeddingProvider();
	const uint32 EnabledRevision = FSemanticSearchModule::GetEnabledStateRevision();
	TestTrue(TEXT("Feature initializes when enabled"), Module.IsInitialized());
	TestNotNull(TEXT("Enabled provider exists"), Provider.Get());

	auto TestCommandRegistrations = [this, &ConsoleManager](bool bExpectedRegistered)
	{
		const TCHAR* CommandNames[] = {
			TEXT("SemanticSearch.IndexStats"),
			TEXT("SemanticSearch.IndexAll"),
			TEXT("SemanticSearch.TestSearch"),
			TEXT("SemanticSearch.TestCaption"),
			TEXT("SemanticSearch.TestEmbedding"),
			TEXT("SemanticSearch.ShowAssetCaption"),
			TEXT("SemanticSearch.CaptureVisuals.CaptureSelectedAssets"),
		};
		for (const TCHAR* CommandName : CommandNames)
		{
			TestEqual(FString::Printf(TEXT("%s registration follows feature state"), CommandName),
				ConsoleManager.FindConsoleObject(CommandName) != nullptr, bExpectedRegistered);
		}
	};

	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	auto TestAssetSubscriptions = [this, &Module, &AssetRegistry](bool bExpectedBound)
	{
		TestEqual(TEXT("Package-save subscription follows feature state"), UPackage::PackageSavedWithContextEvent.IsBoundToObject(&Module), bExpectedBound);
		TestEqual(TEXT("Asset-rename subscription follows feature state"), AssetRegistry.OnAssetRenamed().IsBoundToObject(&Module), bExpectedBound);
		TestEqual(TEXT("Asset-remove subscription follows feature state"), AssetRegistry.OnAssetRemoved().IsBoundToObject(&Module), bExpectedBound);
		TestEqual(TEXT("Files-loaded subscription follows feature state"), AssetRegistry.OnFilesLoaded().IsBoundToObject(&Module), bExpectedBound);
		TestFalse(TEXT("Index persistence does not subscribe to pre-exit"), FCoreDelegates::OnEnginePreExit.IsBoundToObject(&Module));
	};
	TestAssetSubscriptions(true);
	TestCommandRegistrations(true);
	Module.Initialize();
	TestTrue(TEXT("Repeated initialization retains the provider"), Module.GetEmbeddingProvider() == Provider);
	TestAssetSubscriptions(true);
	TestCommandRegistrations(true);

	const TSharedRef<FThrottledRequestQueue> RequestQueue = MakeShared<FThrottledRequestQueue>();
	RequestQueue->MaxConcurrent = 1;
	const TSharedRef<FFeatureToggleHttpRequest> ActiveHttp = MakeShared<FFeatureToggleHttpRequest>();
	const TSharedRef<FFeatureToggleHttpRequest> QueuedHttp = MakeShared<FFeatureToggleHttpRequest>();
	int32 HttpCompletionCount = 0;
	FString HttpError;
	auto CompleteHttp = [&HttpCompletionCount, &HttpError](FEmbeddingResponse&& Response)
	{
		++HttpCompletionCount;
		HttpError = MoveTemp(Response.ErrorMessage);
	};
	auto ParseBody = [](const TSharedRef<FJsonObject>& Json, FEmbeddingResponse& Response)
	{
	};
	DispatchHttpJsonRequest<FEmbeddingResponse>(ActiveHttp, RequestQueue, nullptr, CopyTemp(CompleteHttp), CopyTemp(ParseBody));
	DispatchHttpJsonRequest<FEmbeddingResponse>(QueuedHttp, RequestQueue, nullptr, CopyTemp(CompleteHttp), CopyTemp(ParseBody));
	TestEqual(TEXT("One request starts while the other waits"), ActiveHttp->StartCount + QueuedHttp->StartCount, 1);

	const TSharedRef<FThrottledRequestQueue> DelayedQueue = MakeShared<FThrottledRequestQueue>();
	const TSharedRef<FFeatureToggleHttpRequest> DelayedHttp = MakeShared<FFeatureToggleHttpRequest>();
	DelayedHttp->bCompleteOnCancel = false;
	DispatchHttpJsonRequest<FEmbeddingResponse>(DelayedHttp, DelayedQueue, nullptr, CopyTemp(CompleteHttp), CopyTemp(ParseBody));

	const TSharedRef<FThrottledRequestQueue> DdcQueue = MakeShared<FThrottledRequestQueue>();
	DdcQueue->MaxConcurrent = 0;
	const TSharedRef<FFeatureToggleHttpRequest> DdcHttp = MakeShared<FFeatureToggleHttpRequest>();
	const TSharedRef<DerivedData::FRequestOwner> DdcOwner = MakeShared<DerivedData::FRequestOwner>(DerivedData::EPriority::Normal);
	const TSharedRef<std::atomic<int32>> DdcCompletionCount = MakeShared<std::atomic<int32>>(0);
	DispatchHttpJsonRequest<FEmbeddingResponse>(DdcHttp, DdcQueue, &DdcOwner.Get(),
		[DdcCompletionCount](FEmbeddingResponse&& Response)
		{
			DdcCompletionCount->fetch_add(Response.ErrorMessage.Contains(TEXT("disabled")) ? 1 : 100);
		}, CopyTemp(ParseBody));

	Module.SetIndexingPending();
	Enabled->Set(0, ECVF_SetByConsole);
	ConsoleManager.CallAllConsoleVariableSinks();
	TestFalse(TEXT("Feature is disabled"), ISemanticSearchModule::IsEnabled());
	TestAssetSubscriptions(false);
	TestCommandRegistrations(false);
	TestEqual(TEXT("Disabling completes active and queued HTTP requests"), HttpCompletionCount, 2);
	TestEqual(TEXT("Active HTTP request is canceled"), ActiveHttp->CancelCount, 1);
	TestEqual(TEXT("Queued HTTP request never starts"), QueuedHttp->StartCount, 0);
	TestTrue(TEXT("HTTP completion explains feature disable"), HttpError.Contains(TEXT("disabled")));
	RequestQueue->CancelPending();
	TestEqual(TEXT("Clearing canceled queue entries does not complete twice"), HttpCompletionCount, 2);

	if (Provider)
	{
		bool bCaptionRejected = false;
		bool bEmbeddingRejected = false;
		Provider->GenerateCaptionAsync({}, [&bCaptionRejected](FCaptionResponse&& Response)
		{
			bCaptionRejected = Response.ErrorMessage.Contains(TEXT("disabled"));
		}, nullptr);
		Provider->GenerateEmbeddingAsync(TEXT("test"), [&bEmbeddingRejected](FEmbeddingResponse&& Response)
		{
			bEmbeddingRejected = Response.ErrorMessage.Contains(TEXT("disabled"));
		}, nullptr);
		TestTrue(TEXT("Retained provider rejects captions while disabled"), bCaptionRejected);
		TestTrue(TEXT("Retained provider rejects embeddings while disabled"), bEmbeddingRejected);
	}
	TestNull(TEXT("Disabled provider is not exposed"), Module.GetEmbeddingProvider().Get());
	TestFalse(TEXT("Disabled index is not exposed as initialized"), Module.IsInitialized());
	TestTrue(TEXT("Disabling invalidates asynchronous work"), EnabledRevision != FSemanticSearchModule::GetEnabledStateRevision());

	AddExpectedMessage(TEXT("Initialize rejected: semantic search is disabled"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessage(TEXT("IndexAllAssets rejected: semantic search is disabled"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	Module.Initialize();
	Module.SetIndexingPending();
	Module.IndexAllAssets(true);
	TestFalse(TEXT("Disabled operations cannot initialize the feature"), Module.IsInitialized());
	TestFalse(TEXT("Disabled operations cannot start indexing"), Module.IsIndexingInProgress());
	TestFalse(TEXT("Disabling clears pending progress"), Module.GetIndexStats().bIsIndexing);

	struct FCallbackState
	{
		int32 CompletionCount = 0;
	};
	TSharedRef<FCallbackState> State = MakeShared<FCallbackState>();
	AddExpectedMessage(TEXT("SearchAsync rejected: semantic search is disabled"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	Module.SearchAsync(
		FString(),
		{},
		1,
		{},
		TNumericLimits<float>::Max(),
		[this, State](TArray<FHybridSearchResult>&& Results)
		{
			TestTrue(TEXT("Disabled search completes on the game thread"), IsInGameThread());
			TestTrue(TEXT("Disabled search has no results"), Results.IsEmpty());
			++State->CompletionCount;
		});

	FHybridSearchIndex::Get().SearchAsync(FString(), {}, 1, {}, TNumericLimits<float>::Max(),
		[this, State](TArray<FHybridSearchResult>&& Results)
		{
			TestTrue(TEXT("Direct index search is rejected"), Results.IsEmpty());
			++State->CompletionCount;
		});
	AddExpectedMessage(TEXT("Indexing data request rejected: semantic search is disabled"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FAssetIndexingContext DisabledContext = FAssetProcessorManager::Get().CaptureIndexingContext();
	TestFalse(TEXT("Direct indexing data request is rejected"), FAssetProcessorManager::Get().GetIndexingData(FAssetData(), DisabledContext,
		[this](FAssetIndexingResult&& Result, FString&& Error, EAssetIndexFailureReason Reason)
		{
			AddError(TEXT("Rejected indexing requests must return false without scheduling a callback."));
		}));

	const uint32 DisabledRevision = FSemanticSearchModule::GetEnabledStateRevision();
	Enabled->Set(1, ECVF_SetByConsole);
	ConsoleManager.CallAllConsoleVariableSinks();
	TestTrue(TEXT("Live enabling restores the enabled state"), ISemanticSearchModule::IsEnabled());
	TestTrue(TEXT("Live enabling retains the module"), &ISemanticSearchModule::Get() == &Module);
	TestTrue(TEXT("Live enabling retains the configured provider"), Module.GetEmbeddingProvider() == Provider);
	TestTrue(TEXT("Live enabling restores initialization"), Module.IsInitialized());
	TestAssetSubscriptions(true);
	TestCommandRegistrations(true);
	TestFalse(TEXT("Re-enabling does not restore cancelled pending progress"), Module.GetIndexStats().bIsIndexing);
	TestTrue(TEXT("Re-enabling advances the revision"), DisabledRevision != FSemanticSearchModule::GetEnabledStateRevision());

	TestEqual(TEXT("Disabling requests cancellation of delayed HTTP"), DelayedHttp->CancelCount, 1);
	DelayedHttp->Complete();
	TestEqual(TEXT("Delayed HTTP completes once after re-enabling"), HttpCompletionCount, 3);
	TestTrue(TEXT("Re-enabling rejects the old response"), HttpError.Contains(TEXT("disabled")));

	const TSharedRef<FFeatureToggleHttpRequest> RacingHttp = MakeShared<FFeatureToggleHttpRequest>();
	RacingHttp->OnStarted = [Enabled, &ConsoleManager]()
	{
		Enabled->Set(0, ECVF_SetByConsole);
		ConsoleManager.CallAllConsoleVariableSinks();
	};
	DispatchHttpJsonRequest<FEmbeddingResponse>(RacingHttp, RequestQueue, nullptr, CopyTemp(CompleteHttp), CopyTemp(ParseBody));
	TestEqual(TEXT("Disabling during dispatch still cancels HTTP"), RacingHttp->CancelCount, 1);
	TestAssetSubscriptions(false);
	TestCommandRegistrations(false);
	TestEqual(TEXT("Dispatch cancellation completes once"), HttpCompletionCount, 4);
	TestEqual(TEXT("Canceled requests release all slots"), RequestQueue->InFlightCount, 0);
	TestEqual(TEXT("Canceled requests release all tokens"), RequestQueue->InFlightTokens, int64(0));

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, DdcOwner, DdcHttp, DdcCompletionCount, StartTime = FPlatformTime::Seconds()]()
	{
		if (State->CompletionCount == 2 && DdcOwner->Poll())
		{
			TestEqual(TEXT("Disabled DDC request completes once with an error"), DdcCompletionCount->load(), 1);
			TestEqual(TEXT("Queued DDC request never reaches HTTP"), DdcHttp->StartCount, 0);
			return true;
		}
		if (FPlatformTime::Seconds() - StartTime > 5.0)
		{
			AddError(TEXT("Disabled search or DDC request did not complete."));
			return true;
		}
		return false;
	}));
	return true;
}

}

#endif

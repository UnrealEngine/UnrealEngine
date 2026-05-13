// Copyright Epic Games, Inc. All Rights Reserved.

#include "Implementations/GraphAssetProcessorBase.h"

#include "AssetRegistry/AssetData.h"
#include "Async/Async.h"
#include "DerivedDataRequestOwner.h"
#include "Dom/JsonObject.h"
#include "HybridSearchIndex.h"
#include "Misc/Guid.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace UE::SemanticSearch
{

FGuid FGraphAssetProcessorBase::GetProcessorGuid() const
{
	return FGuid(0xA1F2C3D4, 0x5E6B7C8D, 0x9F0E1A2B, 0x3C4D5E6F);
}

void FGraphAssetProcessorBase::GenerateCaptionRequest(
	const TSharedRef<const FAssetData>& InAsset,
	bool bCanDisruptUser,
	DerivedData::FRequestOwner& RequestOwner,
	FOnRequestComplete OnRequestComplete) const
{
	if (IsEngineExitRequested())
	{
		OnRequestComplete(false, FCaptionRequest(), FString(), EAssetIndexFailureReason::PreProcessor);
		return;
	}

	auto BuildOnWorker = [InAsset, &RequestOwner, OnRequestComplete = MoveTemp(OnRequestComplete), Metadata = GetMetadata(InAsset)](TSharedPtr<FJsonObject> GraphJson) mutable
	{
		// Re-enter a barrier on this thread: scheduling further work on RequestOwner
		// from inside OnRequestComplete asserts unless a barrier is in scope, and the
		// caller's barrier has already destructed by the time we hop here.
		DerivedData::FRequestBarrier WorkerBarrier(RequestOwner);

		if (!GraphJson.IsValid() || GraphJson->Values.Num() == 0)
		{
			OnRequestComplete(false, FCaptionRequest(), FString(TEXT("Graph produced no structural JSON")), EAssetIndexFailureReason::PreProcessor);
			return;
		}

		FString JsonString;
		TSharedRef<TJsonWriter<TCHAR>> Writer = TJsonWriterFactory<TCHAR>::Create(&JsonString);
		if (!FJsonSerializer::Serialize(GraphJson.ToSharedRef(), Writer))
		{
			OnRequestComplete(false, FCaptionRequest(), FString(TEXT("Failed to serialize graph JSON")), EAssetIndexFailureReason::PreProcessor);
			return;
		}

		FTCHARToUTF8 Utf8(*JsonString);
		FAssetMedia Media;
		Media.MimeType = TEXT("application/json");
		Media.Data.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());

		FCaptionRequest CaptionRequest;
		CaptionRequest.AssetPath = InAsset->GetObjectPathString();
		CaptionRequest.AssetType = InAsset->AssetClassPath.ToString();
		CaptionRequest.Metadata = MoveTemp(Metadata);
		CaptionRequest.AssetMedia.Add(MoveTemp(Media));

		OnRequestComplete(true, MoveTemp(CaptionRequest), FString(), EAssetIndexFailureReason::None);
	};

	auto SnapshotOnGameThread = [this, InAsset, Continuation = MoveTemp(BuildOnWorker)]() mutable
	{
		TSharedPtr<FJsonObject> GraphJson = GetGraphJson(InAsset);

		AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask,
			[Continuation = MoveTemp(Continuation), GraphJson = MoveTemp(GraphJson)]() mutable
			{
				Continuation(MoveTemp(GraphJson));
			});
	};

	if (IsInGameThread())
	{
		SnapshotOnGameThread();
	}
	else
	{
		AsyncTask(ENamedThreads::GameThread, MoveTemp(SnapshotOnGameThread));
	}
}

}

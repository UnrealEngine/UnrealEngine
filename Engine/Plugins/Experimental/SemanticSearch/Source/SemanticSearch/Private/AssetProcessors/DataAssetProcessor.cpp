// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetProcessors/DataAssetProcessor.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Async/Async.h"
#include "DerivedDataRequestOwner.h"
#include "Dom/JsonObject.h"
#include "Engine/DataAsset.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SemanticSearchModule.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::SemanticSearch::Private
{

UClass& FDataAssetProcessor::GetSupportedClass() const
{
	return *UDataAsset::StaticClass();
}

bool FDataAssetProcessor::SupportDerivedClasses() const
{
	return true;
}

TSharedPtr<FJsonObject> FDataAssetProcessor::GetMetadata(const TSharedRef<const FAssetData>& InAsset) const
{
	TSharedPtr<FJsonObject> Metadata = MakeShared<FJsonObject>();

	// Record the concrete subtype so semantic search can discriminate by data asset kind
	Metadata->SetStringField(TEXT("Class"), InAsset->AssetClassPath.GetAssetName().ToString());

	// Harvest all AssetRegistrySearchable properties the asset author opted into.
	// AssetImportData is a serialized JSON blob — not human-readable, skip it.
	static const FName AssetImportDataTag(TEXT("AssetImportData"));
	InAsset->TagsAndValues.ForEach([&Metadata](const TPair<FName, FAssetTagValueRef>& Pair)
	{
		if (Pair.Key == AssetImportDataTag)
		{
			return;
		}

		FString Value = FString(Pair.Value.AsString());
		if (!Value.IsEmpty())
		{
			Metadata->SetStringField(Pair.Key.ToString(), MoveTemp(Value));
		}
	});
	return Metadata;
}
	
void FDataAssetProcessor::GenerateCaptionRequest(
	const TSharedRef<const FAssetData>& InAsset,
	bool bUseSlowPath,
	DerivedData::FRequestOwner& RequestOwner,
	FOnRequestComplete OnRequestComplete) const
{
	if (IsEngineExitRequested())
	{
		OnRequestComplete(false, FCaptionRequest(), FString(), EAssetIndexFailureReason::PreProcessor);
		return;
	}

	// No fast path: asset loading required.
	if (!bUseSlowPath)
	{
		OnRequestComplete(false, FCaptionRequest(), FString(TEXT("DataAsset processor requires slow path")), EAssetIndexFailureReason::PreProcessor);
		return;
	}

	// CanLoadAsset performs AR enumeration which is game-thread-only — wrap the completion in a
	// shared ref so both the GT pre-load gate and the worker continuation can invoke it.
	TSharedRef<FOnRequestComplete> SharedOnComplete = MakeShared<FOnRequestComplete>(MoveTemp(OnRequestComplete));

	auto BuildOnWorker = [InAsset, &RequestOwner, SharedOnComplete, Metadata = GetMetadata(InAsset)](TStrongObjectPtr<UDataAsset> Snapshot) mutable
	{
		DerivedData::FRequestBarrier WorkerBarrier(RequestOwner);

		if (!Snapshot)
		{
			UE_LOG(LogSemanticSearch, Warning, TEXT("SlowPath (DataAsset): no live UObject for %s, aborting"),
				*InAsset->GetObjectPathString());
			(*SharedOnComplete)(false, FCaptionRequest(), TEXT("Failed to load DataAsset"), EAssetIndexFailureReason::PreProcessor);
			return;
		}

		constexpr uint64 ReflectionSkipFlags = CPF_Transient | CPF_DuplicateTransient | CPF_Deprecated | CPF_AssetRegistrySearchable;
		TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		{
			FGCScopeGuard GCGuard;
			FJsonObjectConverter::UStructToJsonObject(Snapshot->GetClass(), Snapshot.Get(), JsonObject, /*CheckFlags=*/0, /*SkipFlags=*/ReflectionSkipFlags);
		}

		FString JsonString;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonString);
		FJsonSerializer::Serialize(JsonObject, Writer);

		FAssetMedia Media;
		Media.MimeType = TEXT("application/json");
		FTCHARToUTF8 Utf8(*JsonString);
		Media.Data.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());

		const int32 JsonBytes = Media.Data.Num();

		FCaptionRequest CaptionRequest;
		CaptionRequest.AssetPath  = InAsset->GetObjectPathString();
		CaptionRequest.AssetType  = InAsset->AssetClassPath.ToString();
		CaptionRequest.Metadata   = MoveTemp(Metadata);
		CaptionRequest.AssetMedia.Add(MoveTemp(Media));

		UE_LOG(LogSemanticSearch, Log, TEXT("SlowPath (DataAsset): serialized %s (%d JSON bytes)"),
			*CaptionRequest.AssetPath, JsonBytes);

		(*SharedOnComplete)(true, MoveTemp(CaptionRequest), FString(), EAssetIndexFailureReason::None);
	};

	auto SnapshotOnGameThread = [this, InAsset, SharedOnComplete, Continuation = MoveTemp(BuildOnWorker)]() mutable
	{
		FString PreLoadError;
		if (!CanLoadAsset(*InAsset, PreLoadError))
		{
			UE_LOG(LogSemanticSearch, Log, TEXT("SlowPath (DataAsset): skipping %s — %s"),
				*InAsset->GetObjectPathString(), *PreLoadError);
			(*SharedOnComplete)(false, FCaptionRequest(),
				PreLoadError.IsEmpty() ? FString(TEXT("Slow path: DataAsset rejected by pre-load check")) : MoveTemp(PreLoadError),
				EAssetIndexFailureReason::PreProcessor);
			return;
		}

		TStrongObjectPtr<UDataAsset> Pinned;
		if (UDataAsset* Original = Cast<UDataAsset>(InAsset->GetAsset()))
		{
			Pinned = TStrongObjectPtr<UDataAsset>(Original);
		}
		else
		{
			UE_LOG(LogSemanticSearch, Warning, TEXT("SlowPath (DataAsset): GetAsset failed or non-UDataAsset for %s"),
				*InAsset->GetObjectPathString());
		}

		AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask,
			[Continuation = MoveTemp(Continuation), Pinned = MoveTemp(Pinned)]() mutable
			{
				Continuation(MoveTemp(Pinned));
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
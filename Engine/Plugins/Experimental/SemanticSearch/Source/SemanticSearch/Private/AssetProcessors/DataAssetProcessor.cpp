// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetProcessors/DataAssetProcessor.h"

#include "JsonObjectConverter.h"
#include "AssetRegistry/AssetData.h"
#include "Async/Async.h"
#include "DerivedDataRequestOwner.h"
#include "Dom/JsonObject.h"
#include "Engine/DataAsset.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::SemanticSearch::Private
{
FGuid FDataAssetProcessor::GetProcessorGuid() const
{
	return FGuid(0x2E8AF741, 0x3C0B49D8, 0x9F156E27, 0xA4D21B83);
}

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
	bool bCanDisruptUser,
	DerivedData::FRequestOwner& RequestOwner,
	FOnRequestComplete OnRequestComplete) const
{
	// Snapshot on the game thread, convert on a worker.
	//   - GetAsset() may synchronously load the package, which is game-thread-only.
	//   - DuplicateObject into the transient package gives us a copy that nothing
	//     else references, so the worker walks stable memory.
	//   - TStrongObjectPtr keeps the duplicate alive across the thread hop.
	//   - FGCScopeGuard blocks GC during the property walk because UStructToJsonObject
	//     can resolve sibling/child UObjects that the strong-ref alone doesn't cover.
	//   - FRequestBarrier is constructed on the worker thread around OnRequestComplete:
	//     the framework's callback re-enters the owner to schedule downstream work, and
	//     that re-entry asserts unless a barrier is in scope. The barrier must be created
	//     and destroyed on the same thread (per-thread LIFO ordering), which rules out
	//     moving it across the AsyncTask hop. Capturing &RequestOwner is safe: the
	//     framework's OnRequestComplete lambda holds a SelfKeepAlive that keeps the
	//     owner alive until we invoke it.

	auto BuildOnWorker = [InAsset, &RequestOwner, OnRequestComplete = MoveTemp(OnRequestComplete), Metadata = GetMetadata(InAsset)](TStrongObjectPtr<UDataAsset> Snapshot) mutable
	{
		DerivedData::FRequestBarrier WorkerBarrier(RequestOwner);

		if (!Snapshot)
		{
			OnRequestComplete(false, FCaptionRequest(), TEXT("Failed to load DataAsset"), EAssetIndexFailureReason::PreProcessor);
			return;
		}

		TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		{
			FGCScopeGuard GCGuard;
			FJsonObjectConverter::UStructToJsonObject(Snapshot->GetClass(), Snapshot.Get(), JsonObject, /*CheckFlags=*/0, /*SkipFlags=*/CPF_Transient);
		}

		FString JsonString;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonString);
		FJsonSerializer::Serialize(JsonObject, Writer);

		FAssetMedia Media;
		Media.MimeType = TEXT("application/json");
		FTCHARToUTF8 Utf8(*JsonString);
		Media.Data.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());

		FCaptionRequest CaptionRequest;
		CaptionRequest.AssetPath  = InAsset->GetObjectPathString();
		CaptionRequest.AssetType  = InAsset->AssetClassPath.ToString();
		CaptionRequest.Metadata   = MoveTemp(Metadata);
		CaptionRequest.AssetMedia.Add(MoveTemp(Media));
		OnRequestComplete(true, MoveTemp(CaptionRequest), FString(), EAssetIndexFailureReason::None);
	};

	auto SnapshotOnGameThread = [InAsset, Continuation = MoveTemp(BuildOnWorker)]() mutable
	{
		TStrongObjectPtr<UDataAsset> Pinned;
		if (UDataAsset* Original = Cast<UDataAsset>(InAsset->GetAsset()))
		{
			Pinned = TStrongObjectPtr<UDataAsset>(DuplicateObject<UDataAsset>(Original, GetTransientPackage()));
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
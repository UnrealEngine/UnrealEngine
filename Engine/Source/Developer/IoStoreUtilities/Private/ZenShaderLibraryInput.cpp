// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ZenShaderLibraryInput.h"

#include "ZenShaderLibrary.h"
#include "ZenShaderLibraryInputInternal.h"

#include "HAL/CriticalSection.h"
#include "IO/IoBuffer.h"
#include "Memory/SharedBuffer.h"
#include "Misc/ScopeLock.h"
#include "Serialization/CompactBinaryWriter.h"
#include "ShaderLibrary/ShaderLibraryInput.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "ZenStoreHttpClient.h"

namespace
{
class FZenShaderLibraryInput final : public IShaderLibraryInput
{
public:
	FZenShaderLibraryInput(FShaderLibraryMetadataState&& InState, uint32 InResourceHeaderSize,
		UE::FZenStoreHttpClient& InClient, TSharedPtr<UE::FZenStoreHttpClient> InOwnedClient)
		: State(MoveTemp(InState))
		, ResourceHeaderSize(InResourceHeaderSize)
		, Client(&InClient)
		, OwnedClient(MoveTemp(InOwnedClient))
	{
	}

	virtual const FSerializedShaderArchive& GetMetadata() const override { return State.Metadata; }

	virtual FShaderLibraryPlatformHash GetShaderPlatformHash(int32 ShaderIndex) const override
	{
		return State.PlatformHashes.IsValidIndex(ShaderIndex) ? State.PlatformHashes[ShaderIndex] : FShaderLibraryPlatformHash();
	}

	virtual bool ReadShaderCode(TConstArrayView<int32> ShaderIndices,
		TArray<FSharedBuffer>& OutCode, FString& OutError) override
	{
		OutCode.Reset();
		OutCode.SetNum(ShaderIndices.Num());
		OutError.Reset();
		if (ShaderIndices.IsEmpty()) { return true; }
		const TArray<FShaderLibraryResourceDescriptor>& Selected = State.SelectedResources;
		if (Selected.Num() != State.Metadata.GetNumShaders())
		{
			OutError = TEXT("Zen shader metadata has no complete selected-resource table");
			return false;
		}
		TArray<FIoHash> UniqueHashes;
		TSet<FIoHash> SeenHashes;
		UniqueHashes.Reserve(ShaderIndices.Num());
		SeenHashes.Reserve(ShaderIndices.Num());
		for (int32 Index : ShaderIndices)
		{
			if (!Selected.IsValidIndex(Index))
			{
				OutError = TEXT("Zen shader index outside selected view");
				return false;
			}
			const FIoHash& Hash = Selected[Index].RawHash;
			bool bAlreadySeen;
			SeenHashes.Add(Hash, &bAlreadySeen);
			if (!bAlreadySeen)
			{
				UniqueHashes.Add(Hash);
			}
		}

		TMap<FIoHash, FSharedBuffer> Resources;
		Resources.Reserve(UniqueHashes.Num());
		// Keep a small window of blocking batch reads in flight. Join the entire window,
		// including failures, after request cleanup and before reusing callback state.
		constexpr int32 MaxBatchResources = 64;
		constexpr int32 MaxConcurrentBatches = 4;
		constexpr int32 MaxWindowResources = MaxBatchResources * MaxConcurrentBatches;
		FCriticalSection ResultsLock;
		bool bReadError = false;
		for (int32 WindowFirst = 0; WindowFirst < UniqueHashes.Num(); WindowFirst += MaxWindowResources)
		{
			const int32 WindowCount = FMath::Min(MaxWindowResources, UniqueHashes.Num() - WindowFirst);
			TArray<UE::Tasks::FTask, TInlineAllocator<MaxConcurrentBatches>> Batches;
			for (int32 First = WindowFirst; First < WindowFirst + WindowCount; First += MaxBatchResources)
			{
				const int32 Count = FMath::Min(MaxBatchResources, WindowFirst + WindowCount - First);
				Batches.Add(UE::Tasks::Launch(TEXT("ReadShaderCode"), [&, First, Count]()
				{
					Client->ReadChunks(MakeArrayView(UniqueHashes).Mid(First, Count),
					[&](const FIoHash& Hash, TIoStatusOr<FIoBuffer> Result)
					{
						FScopeLock Lock(&ResultsLock);
						if (!Result.IsOk())
						{
							bReadError = true;
							OutError = FString::Printf(TEXT("Cannot read selected Zen shader resource %ls"), *LexToString(Hash));
							return;
						}
						FIoBuffer Body = Result.ConsumeValueOrDie();
						if (Body.DataSize() < ResourceHeaderSize)
						{
							bReadError = true;
							OutError = FString::Printf(TEXT("Selected Zen shader resource %ls has invalid bytes"), *LexToString(Hash));
							return;
						}
						const uint64 BodySize = Body.DataSize();
						TIoStatusOr<uint8*> Data = Body.Release();
						if (!Data.IsOk())
						{
							bReadError = true;
							OutError = TEXT("Selected Zen shader resource is not owned");
							return;
						}
						Resources.Add(Hash, FSharedBuffer::TakeOwnership(Data.ConsumeValueOrDie(), BodySize,
							[](void* Ptr) { FMemory::Free(Ptr); }));
					});
				}));
			}
			UE::Tasks::Wait(Batches);
			if (bReadError)
			{
				break;
			}
		}
		for (int32 RequestIndex = 0; RequestIndex < ShaderIndices.Num(); ++RequestIndex)
		{
			const FShaderLibraryResourceDescriptor& Descriptor = Selected[ShaderIndices[RequestIndex]];
			const FSharedBuffer* Resource = Resources.Find(Descriptor.RawHash);
			if (!Resource)
			{
				// A failed window can leave unread requests; retain all successful reads.
				check(bReadError);
				continue;
			}
			if (Resource->GetSize() != static_cast<uint64>(ResourceHeaderSize) + Descriptor.CompressedSize)
			{
				OutError = TEXT("Selected Zen shader resource size disagrees with its descriptor");
				bReadError = true;
				continue;
			}
			OutCode[RequestIndex] = FSharedBuffer::MakeView(
				static_cast<const uint8*>(Resource->GetData()) + ResourceHeaderSize,
				Descriptor.CompressedSize, *Resource);
		}
		return !bReadError;
	}

private:
	FShaderLibraryMetadataState State;
	uint32 ResourceHeaderSize = 0;
	UE::FZenStoreHttpClient* Client = nullptr;
	TSharedPtr<UE::FZenStoreHttpClient> OwnedClient;
};

bool PrepareSelectedInputs(FCbObject&& LoadedOplog, UE::FZenStoreHttpClient& Client,
	TSharedPtr<UE::FZenStoreHttpClient> OwnedClient,
	TArray<TPair<FString, TUniquePtr<IShaderLibraryInput>>>& OutOrdered, FString& OutError)
{
	OutOrdered.Reset();
	OutError.Reset();
	// A successful empty native GetOplog response may omit "entries".
	FCbFieldView EntriesField = LoadedOplog["entries"];
	if (EntriesField && !EntriesField.IsArray())
	{
		OutError = TEXT("Selected Zen oplog has a non-array entries field");
		return false;
	}
	for (FCbFieldView EntryField : EntriesField.AsArrayView())
	{
		FCbObjectView EntryView = EntryField.AsObjectView();
		const FUtf8StringView KeyView = EntryView["key"].AsString();
		if (!KeyView.StartsWith(UTF8TEXT("ShaderLibrary-"), ESearchCase::IgnoreCase))
		{
			continue;
		}
		const FString Key(KeyView);
		// Only the genuine key-only tombstone retires this library. Any other prefixed
		// record is live and must have a compatible ShaderLibrary envelope.
		int32 FieldCount = 0;
		for (FCbFieldView Field : EntryView) { ++FieldCount; }
		if (FieldCount == 1)
		{
			continue;
		}
		if (!FString(EntryView["type"].AsString()).Equals(TEXT("ShaderLibrary"), ESearchCase::CaseSensitive) ||
			EntryView["version"].AsUInt32() != 1)
		{
			OutError = FString::Printf(TEXT("Incompatible ShaderLibrary op %ls"), *Key);
			return false;
		}
		const FIoHash MetadataHash = EntryView["metadata"].AsAttachment();
		if (MetadataHash.IsZero())
		{
			OutError = FString::Printf(TEXT("ShaderLibrary op %ls has no metadata attachment"), *Key);
			return false;
		}
		TIoStatusOr<FIoBuffer> MetadataResult = Client.ReadChunk(MetadataHash);
		if (!MetadataResult.IsOk())
		{
			OutError = FString::Printf(TEXT("Cannot read ShaderLibrary metadata for %ls"), *Key);
			return false;
		}
		FIoBuffer RawMetadata = MetadataResult.ConsumeValueOrDie();
		if (FIoHash::HashBuffer(RawMetadata.GetView()) != MetadataHash)
		{
			OutError = FString::Printf(TEXT("ShaderLibrary metadata hash mismatch for %ls"), *Key);
			return false;
		}
		FZenShaderLibraryOutput Metadata;
		if (!LoadZenShaderLibraryStageMetadata(RawMetadata.GetView(), Metadata, OutError))
		{
			return false;
		}
		if (!Key.Equals(MakeZenShaderLibraryOpKey(Metadata.LibraryName, Metadata.FormatName), ESearchCase::IgnoreCase))
		{
			OutError = FString::Printf(TEXT("ShaderLibrary metadata identity mismatch for %ls"), *Key);
			return false;
		}
		for (FShaderLibraryStageMetadata& Stage : Metadata.StageViews)
		{
			if (Stage.Name.IsEmpty())
			{
				OutError = FString::Printf(TEXT("ShaderLibrary op %ls has an unnamed Stage view"), *Key);
				return false;
			}
			OutOrdered.Emplace(Stage.Name, MakeUnique<FZenShaderLibraryInput>(
				MoveTemp(Stage.State), Metadata.ResourceHeaderSize, Client, OwnedClient));
		}
	}
	return true;
}
}

bool OpenZenShaderLibraryInputs(const FString& ProjectStorePath,
	TArray<TPair<FString, TUniquePtr<IShaderLibraryInput>>>& OutInputs, FString& OutError)
{
	OutInputs.Reset();
	OutError.Reset();
	UE::FZenProjectStoreInfo StoreInfo;
	if (!UE::FZenProjectStoreInfo::Load(*ProjectStorePath, StoreInfo))
	{
		OutError = FString::Printf(TEXT("Cannot load selected ProjectStore marker %ls"), *ProjectStorePath);
		return false;
	}
	TUniquePtr<UE::FZenStoreHttpClient> UniqueClient = StoreInfo.CreateClient();
	const FIoStatus Status = UniqueClient->TryInitializeReadOnly(StoreInfo.ProjectId, StoreInfo.OplogId);
	if (!Status.IsOk())
	{
		OutError = FString::Printf(TEXT("Cannot open selected ProjectStore %ls: %ls"), *ProjectStorePath, *Status.ToString());
		return false;
	}
	TIoStatusOr<FCbObject> Inventory = UniqueClient->GetOplog(true, TEXTVIEW("key,type,version,metadata")).Get();
	if (!Inventory.IsOk())
	{
		OutError = FString::Printf(TEXT("Cannot fetch selected ProjectStore oplog for %ls"), *ProjectStorePath);
		return false;
	}
	// Projection can make a malformed live op look key-only. Resolve only those ambiguous
	// shader records in full before the common parser decides whether they are retirements.
	FCbObject Projected = Inventory.ConsumeValueOrDie();
	FCbFieldView Entries = Projected["entries"];
	if (Entries && !Entries.IsArray())
	{
		OutError = TEXT("Selected Zen oplog has a non-array entries field");
		return false;
	}
	TArray<FCbObject> ShaderOps;
	TArray<int32> AmbiguousIndices;
	TArray<FString> AmbiguousKeys;
	for (FCbFieldView Field : Entries.AsArrayView())
	{
		FCbObjectView Op = Field.AsObjectView();
		FUtf8StringView Key = Op["key"].AsString();
		if (!Key.StartsWith(UTF8TEXT("ShaderLibrary-"), ESearchCase::IgnoreCase)) { continue; }
		const int32 Index = ShaderOps.Add(FCbObject::Clone(Op));
		int32 FieldCount = 0;
		for (FCbFieldView OpField : Op) { ++FieldCount; }
		if (FieldCount == 1)
		{
			AmbiguousIndices.Add(Index);
			AmbiguousKeys.Emplace(Key);
		}
	}
	Projected = FCbObject();
	if (!AmbiguousKeys.IsEmpty())
	{
		TArray<TIoStatusOr<FCbObject>> Resolved = UniqueClient->GetOplogEntries({}, {}, AmbiguousKeys).Get();
		for (int32 Index = 0; Index < AmbiguousIndices.Num(); ++Index)
		{
			if (!Resolved[Index].IsOk() || !Resolved[Index].ValueOrDie()["entry"].IsObject())
			{
				OutError = FString::Printf(TEXT("Cannot resolve ShaderLibrary op %ls"), *AmbiguousKeys[Index]);
				return false;
			}
			ShaderOps[AmbiguousIndices[Index]] = FCbObject::Clone(Resolved[Index].ValueOrDie()["entry"].AsObjectView());
		}
	}
	FCbWriter Writer;
	Writer.BeginObject();
	Writer.BeginArray("entries");
	for (const FCbObject& Op : ShaderOps) { Writer.AddObject(Op); }
	Writer.EndArray();
	Writer.EndObject();
	TSharedPtr<UE::FZenStoreHttpClient> Client = MakeShareable(UniqueClient.Release());
	if (!PrepareSelectedInputs(Writer.Save().AsObject(), *Client,
		Client, OutInputs, OutError))
	{
		OutInputs.Reset();
		return false;
	}
	return true;
}

bool PrepareZenShaderLibraryInputs(FCbObject&& LoadedOplog,
	UE::FZenStoreHttpClient& Client, TMap<FString, TUniquePtr<IShaderLibraryInput>>& OutInputs, FString& OutError)
{
	OutInputs.Reset();
	TArray<TPair<FString, TUniquePtr<IShaderLibraryInput>>> Ordered;
	if (!PrepareSelectedInputs(MoveTemp(LoadedOplog), Client, nullptr, Ordered, OutError))
	{
		return false;
	}
	for (auto& Pair : Ordered)
	{
		if (OutInputs.Contains(Pair.Key))
		{
			OutError = FString::Printf(TEXT("Duplicate logical shader input %ls in selected cook"), *Pair.Key);
			OutInputs.Reset();
			return false;
		}
		OutInputs.Add(MoveTemp(Pair.Key), MoveTemp(Pair.Value));
	}
	return true;
}

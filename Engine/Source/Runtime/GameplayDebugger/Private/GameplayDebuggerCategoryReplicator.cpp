// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameplayDebuggerCategoryReplicator.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameplayDebuggerAddonBase.h"
#include "GameplayDebuggerAddonManager.h"
#include "GameplayDebuggerPlayerManager.h"
#include "GameplayDebuggerRenderingComponent.h"
#include "GameplayDebuggerExtension.h"
#include "Net/UnrealNetwork.h"
#include "Engine/NetDriver.h"
#include "Engine/NetConnection.h"
#include "VisualLogger/VisualLogger.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Iris/IrisConfig.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayDebuggerCategoryReplicator)

#if WITH_EDITOR
#include "Editor.h"
#include "Engine/Selection.h"
#endif // WITH_EDITOR

//////////////////////////////////////////////////////////////////////////
// FGameplayDebuggerCategoryReplicatorData

DEFINE_LOG_CATEGORY_STATIC(LogGameplayDebugReplication, Display, All);

static TAutoConsoleVariable<int32> CVarGameplayDebuggerRepDetails(
	TEXT("ai.debug.DetailedReplicationLogs"),
	0,
	TEXT("Enable or disable very verbose replication logs for gameplay debugger"),
	ECVF_Cheat);

FNotifyGameplayDebuggerOwnerChange AGameplayDebuggerCategoryReplicator::NotifyDebuggerOwnerChange;

namespace UE::GameplayDebugger::Private
{
	struct FDataPackPacketRange
	{
		int32 DataOffset = 0;
		int32 Size = 0;
	};

	/**
	 * The slice of Header's data the next packet carries.
	 * A header-only packet sits at DataSize with no data.
	 */
	FDataPackPacketRange GetDataPackPacketRange(const FGameplayDebuggerDataPack::FHeader& Header, const bool bHeaderOnly)
	{
		const int32 DataOffset = bHeaderOnly ? Header.DataSize : Header.DataOffset;
		return { DataOffset, FMath::Min(FGameplayDebuggerDataPack::PacketSize, Header.DataSize - DataOffset) };
	}
}

class FNetFastCategoryBaseState : public INetDeltaBaseState
{
public:
	struct FDataPackState
	{
		int32 DataOffset;
		int16 DataVersion;
		int16 SyncCounter;

		FDataPackState() : DataOffset(0), DataVersion(0), SyncCounter(0) {}
		FDataPackState(const FGameplayDebuggerDataPack::FHeader& Header) : DataOffset(Header.DataOffset), DataVersion(Header.DataVersion), SyncCounter(Header.SyncCounter) {}

		FORCEINLINE bool IsEqual(const FDataPackState& OtherState) const
		{
			return (DataOffset == OtherState.DataOffset) && (DataVersion == OtherState.DataVersion) && (SyncCounter == OtherState.SyncCounter);
		}

		FORCEINLINE bool operator==(const FDataPackState& OtherState) const { return IsEqual(OtherState); }
		FORCEINLINE bool operator!=(const FDataPackState& OtherState) const { return !IsEqual(OtherState); }
	};

	struct FCategoryState
	{
		int32 TextLinesRepCounter;
		int32 ShapesRepCounter;
		TArray<FDataPackState> DataPackStates;

		FCategoryState() : TextLinesRepCounter(0), ShapesRepCounter(0) {}

		FORCEINLINE bool IsEqual(const FCategoryState& OtherState) const
		{
			return (TextLinesRepCounter == OtherState.TextLinesRepCounter) &&
				(ShapesRepCounter == OtherState.ShapesRepCounter) &&
				(DataPackStates == OtherState.DataPackStates);
		}

		FORCEINLINE bool operator==(const FCategoryState& OtherState) const { return IsEqual(OtherState); }
		FORCEINLINE bool operator!=(const FCategoryState& OtherState) const { return !IsEqual(OtherState); }
	};

	virtual bool IsStateEqual(INetDeltaBaseState* OtherState) override
	{
		FNetFastCategoryBaseState* Other = static_cast<FNetFastCategoryBaseState*>(OtherState);
		return (CategoryStates == Other->CategoryStates);
	}

	void DumpToLog()
	{
		for (int32 CategoryIdx = 0; CategoryIdx < CategoryStates.Num(); CategoryIdx++)
		{
			const FCategoryState& CategoryData = CategoryStates[CategoryIdx];
			UE_LOGF(LogGameplayDebugReplication, Verbose, "category[%d] TextLinesRepCounter:%d ShapesRepCounter:%d",
				CategoryIdx, CategoryData.TextLinesRepCounter, CategoryData.ShapesRepCounter);

			for (int32 DataPackIdx = 0; DataPackIdx < CategoryData.DataPackStates.Num(); DataPackIdx++)
			{
				const FDataPackState& DataPack = CategoryData.DataPackStates[DataPackIdx];
				UE_LOGF(LogGameplayDebugReplication, Verbose, ">>    data[%d] DataVersion:%d SyncCounter:%d DataOffset:%d",
					DataPackIdx, DataPack.DataVersion, DataPack.SyncCounter, DataPack.DataOffset);
			}
		}
	}

	TArray<FCategoryState> CategoryStates;
	uint32 CategoriesSerial = 0;
};

void AGameplayDebuggerCategoryReplicator::PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker)
{
	if (UE::Net::FReplicationSystemUtil::GetNetHandle(this).IsValid())
	{
		ReplicatedData.PopulateFromOwner();
	}
}

void AGameplayDebuggerCategoryReplicator::OnRep_ReplicatedData()
{
	if (UE::Net::FReplicationSystemUtil::GetReplicationSystem(this))
	{
		ReplicatedData.ApplyToOwner();
	}
}

void FGameplayDebuggerNetPack::PopulateFromOwner()
{
	// The current implementation of the FGameplayDebuggerNetPack replication does not behave like most other 
	// replicated systems so in order to make this work for Iris replication which has much stricter rules for what can be done during serialization,
	// we cannot rely on polling being made during the call to the custom NetDeltaSerialize method so we use this explicit method to poll the data to be replicated instead.
	
	if (Owner && Owner->bIsEnabled && Owner->Categories.Num() == SavedData.Num())
	{
		// If receiving end are stopped in debugger etc. we should not post more RPCs.
		UNetConnection* Connection = Owner->GetNetConnection();
		if (!Connection || !Connection->IsNetReady() || Connection->IsPacketSequenceWindowFull(4))
		{
			return;
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(FGameplayDebugger_PopulateFromOwner);

		// Update SavedCategories for replication, DataPacks-packets are handled using RPC`s
		for (int32 Idx = 0; Idx < SavedData.Num(); Idx++)
		{
			FGameplayDebuggerCategory& CategoryOb = Owner->Categories[Idx].Get();
			FGameplayDebuggerCategoryData& SavedCategory = SavedData[Idx];

			SavedCategory.CategoryName = CategoryOb.GetCategoryName();
			SavedCategory.bIsEnabled = CategoryOb.bIsEnabled;

			const bool bTextLinesChanged = (SavedCategory.TextLines != CategoryOb.ReplicatedLines);
			if (bTextLinesChanged)
			{
				SavedCategory.TextLines = CategoryOb.ReplicatedLines;
			}

			const bool bShapesChanged = (SavedCategory.Shapes != CategoryOb.ReplicatedShapes);
			if (bShapesChanged)
			{
				SavedCategory.Shapes = CategoryOb.ReplicatedShapes;
			}

			// Send the datapack, rpcs. One per category.
			if (Owner->bSendDataPacksUsingRPC)
			{
				// We use saveddata to track what we have sent
				SavedCategory.DataPacks.SetNum(CategoryOb.ReplicatedDataPacks.Num());

				for (int32 DataPackIdx = 0; DataPackIdx < CategoryOb.ReplicatedDataPacks.Num(); DataPackIdx++)
				{
					FGameplayDebuggerDataPack& DataPack = CategoryOb.ReplicatedDataPacks[DataPackIdx];
					if (!CategoryOb.bIsLocal)
					{
						const bool bTransferPending = DataPack.bNeedsConfirmation && !DataPack.bReceived;
						const bool bSameContent = (SavedCategory.DataPacks[DataPackIdx] == DataPack.Header);
						const bool bSyncCounterChanged = (SavedCategory.DataPacks[DataPackIdx].SyncCounter != DataPack.Header.SyncCounter);
						if (!bSameContent || bTransferPending || bSyncCounterChanged)
						{
							// Send the update data pack as an reliable rpc instead
							// a reliable RPC for this content version went out earlier, so a sync counter change alone needs no payload
							if (bSameContent && !bTransferPending)
							{
								Owner->SendDataPackHeaderPacket(CategoryOb.GetCategoryName(), DataPackIdx, DataPack);
							}
							else
							{
								Owner->SendDataPackPacket(CategoryOb.GetCategoryName(), DataPackIdx, DataPack);
							}
							SavedCategory.DataPacks[DataPackIdx] = DataPack.Header;
						}
					}
				}
			}
		}
	}
}

void FGameplayDebuggerNetPack::ApplyToOwner()
{
	if (!ensure(Owner))
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FGameplayDebugger_ApplyToOwner);

	bool bHasCategoryStateChanges = false;
	for (const FGameplayDebuggerCategoryData& SavedDataEntry : SavedData)
	{
		// Does the category exist on the client?
		// using FindLastByPredicate since that's the only Predicate-based find that returns index.
		const FName CategoryName = SavedDataEntry.CategoryName;
		const int32 FoundIndex = Owner->Categories.FindLastByPredicate([CategoryName](const TSharedRef<FGameplayDebuggerCategory>& Item) { return (Item->GetCategoryName() == CategoryName); });
		if (FoundIndex == INDEX_NONE)
		{
			continue;
		}
		
		FGameplayDebuggerCategory& CategoryOb = Owner->Categories[FoundIndex].Get();
		UE_LOGF(LogGameplayDebugReplication, Verbose, "  CATEGORY[%d]:%ls", FoundIndex, *CategoryOb.GetCategoryName().ToString());
		
		if (CategoryOb.bIsEnabled != SavedDataEntry.bIsEnabled)
		{
			bHasCategoryStateChanges = true;
			CategoryOb.bIsEnabled = SavedDataEntry.bIsEnabled;
		}

		if (SavedDataEntry.TextLines != CategoryOb.ReplicatedLines)
		{

			UE_LOGF(LogGameplayDebugReplication, Verbose, "  >> received lines");
			CategoryOb.ReplicatedLines = SavedDataEntry.TextLines;
		}

		if (SavedDataEntry.Shapes != CategoryOb.ReplicatedShapes)
		{
			UE_LOGF(LogGameplayDebugReplication, Verbose, "  >> received shapes");
			CategoryOb.ReplicatedShapes = SavedDataEntry.Shapes;
		}
	}

	// force scene proxy updates if categories changed state
	if (bHasCategoryStateChanges)
	{
		Owner->MarkComponentsRenderStateDirty();
	}
}

bool FGameplayDebuggerNetPack::NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
{
	if (DeltaParms.bUpdateUnmappedObjects || Owner == nullptr)
	{
		return true;
	}

	if (DeltaParms.Writer)
	{
		// watch for DemoNetDriver doing snapshot on client, no need to store debug data here
		// especially if it tries to write incomplete packets
		const bool bIsOwnerClient = !Owner->bHasAuthority;
		if (bIsOwnerClient)
		{
			return false;
		}

		FBitWriter& Writer = *DeltaParms.Writer;
		int32 NumChangedCategories = 0;

		FNetFastCategoryBaseState* OldState = static_cast<FNetFastCategoryBaseState*>(DeltaParms.OldState);
		FNetFastCategoryBaseState* NewState = nullptr;
		TArray<uint8> ChangedCategories;

		// find delta to replicate
		if (Owner->bIsEnabled && Owner->Categories.Num() == SavedData.Num())
		{
			NewState = new FNetFastCategoryBaseState();
			check(DeltaParms.NewState);
			*DeltaParms.NewState = TSharedPtr<INetDeltaBaseState>(NewState);
			NewState->CategoryStates.SetNum(SavedData.Num());
			NewState->CategoriesSerial = CategoriesSerial;
			ChangedCategories.AddZeroed(SavedData.Num());

			for (int32 Idx = 0; Idx < SavedData.Num(); Idx++)
			{
				FNetFastCategoryBaseState::FCategoryState& CategoryState = NewState->CategoryStates[Idx];
				FGameplayDebuggerCategory& CategoryOb = Owner->Categories[Idx].Get();
				FGameplayDebuggerCategoryData& SavedCategory = SavedData[Idx];

				const bool bMissingOldState = (OldState == nullptr) || !OldState->CategoryStates.IsValidIndex(Idx);
				ChangedCategories[Idx] = bMissingOldState ? 1 : 0;

				SavedCategory.CategoryName = CategoryOb.GetCategoryName();
				if (SavedCategory.bIsEnabled != CategoryOb.bIsEnabled)
				{
					SavedCategory.bIsEnabled = CategoryOb.bIsEnabled;
					ChangedCategories[Idx]++;
				}

				const bool bTextLinesChanged = (SavedCategory.TextLines != CategoryOb.ReplicatedLines);
				CategoryState.TextLinesRepCounter = (bMissingOldState ? 0 : OldState->CategoryStates[Idx].TextLinesRepCounter) + (bTextLinesChanged ? 1 : 0);
				if (bTextLinesChanged)
				{
					SavedCategory.TextLines = CategoryOb.ReplicatedLines;
					ChangedCategories[Idx]++;
				}

				const bool bShapesChanged = (SavedCategory.Shapes != CategoryOb.ReplicatedShapes);
				CategoryState.ShapesRepCounter = (bMissingOldState ? 0 : OldState->CategoryStates[Idx].ShapesRepCounter) + (bShapesChanged ? 1 : 0);
				if (bShapesChanged)
				{
					SavedCategory.Shapes = CategoryOb.ReplicatedShapes;
					ChangedCategories[Idx]++;
				}

				// If datapack-packets are sent using RPC`s we do not need to store them in the SavedCategoryStates or the Delta baselines
				const bool bUseDataPackRPC = Owner->bSendDataPacksUsingRPC;
				const int32 NumDataPacks = bUseDataPackRPC ? 0 : CategoryOb.ReplicatedDataPacks.Num();

				SavedCategory.DataPacks.SetNum(NumDataPacks);
				CategoryState.DataPackStates.SetNum(NumDataPacks);
				for (int32 DataIdx = 0; DataIdx < NumDataPacks; DataIdx++)
				{
					FGameplayDebuggerDataPack& DataPack = CategoryOb.ReplicatedDataPacks[DataIdx];
					const bool bHasOldStatePack = !bMissingOldState && OldState->CategoryStates[Idx].DataPackStates.IsValidIndex(DataIdx);

					if (DataPack.bNeedsConfirmation && !DataPack.bReceived && bHasOldStatePack)
					{
						FNetFastCategoryBaseState::FDataPackState& OldDataPackState = OldState->CategoryStates[Idx].DataPackStates[DataIdx];
						UE_LOGF(LogGameplayDebugReplication, Verbose, "Checking packet confirmation for Category[%d].DataPack[%d] OldState(DataVersion:%d DataOffset:%d complete:%ls) current(DataVersion:%d DataOffset:%d)",
							Idx, DataIdx,
							OldDataPackState.DataVersion, OldDataPackState.DataOffset,
							(OldDataPackState.DataOffset == DataPack.Header.DataSize) && (OldDataPackState.DataVersion == DataPack.Header.DataVersion) ? TEXT("yes") : TEXT("no"),
							DataPack.Header.DataVersion, DataPack.Header.DataOffset);

						DataPack.OnPacketRequest(OldDataPackState.DataVersion, OldDataPackState.DataOffset);
					}

					CategoryState.DataPackStates[DataIdx] = FNetFastCategoryBaseState::FDataPackState(DataPack.Header);
					const bool bDataPackChanged = (SavedCategory.DataPacks[DataIdx] != DataPack.Header);
					if (bDataPackChanged)
					{
						SavedCategory.DataPacks[DataIdx] = DataPack.Header;
						ChangedCategories[Idx]++;
					}
					else if (bHasOldStatePack)
					{
						FNetFastCategoryBaseState::FDataPackState& OldDataPackState = OldState->CategoryStates[Idx].DataPackStates[DataIdx];
						const bool bDataPackNotUpdatedOnClient = (OldDataPackState != DataPack.Header);
						if (bDataPackNotUpdatedOnClient)
						{
							ChangedCategories[Idx]++;
						}
					}
				}

				NumChangedCategories += ChangedCategories[Idx] ? 1 : 0;
			}
		}

		if (CVarGameplayDebuggerRepDetails.GetValueOnAnyThread())
		{
			if (OldState)
			{
				UE_LOGF(LogGameplayDebugReplication, Verbose, "NetDeltaSerialize DUMP OldState");
				OldState->DumpToLog();
			}
			if (NewState)
			{
				UE_LOGF(LogGameplayDebugReplication, Verbose, "NetDeltaSerialize DUMP NewState");
				NewState->DumpToLog();
			}
		}

		if (NumChangedCategories == 0)
		{
			return false;
		}

		int32 CategoryCount = SavedData.Num();
		Writer << CategoryCount;

		UE_LOGF(LogGameplayDebugReplication, Verbose, "NetDeltaSerialize WRITE START, OldState:%d", OldState ? 1 : 0);
		for (int32 Idx = 0; Idx < SavedData.Num(); Idx++)
		{
			FGameplayDebuggerCategory& CategoryOb = Owner->Categories[Idx].Get();
			const bool bMissingOldState = (OldState == nullptr) || !OldState->CategoryStates.IsValidIndex(Idx);
			FGameplayDebuggerCategoryData& SavedCategory = SavedData[Idx];

			uint8 BaseFlags = SavedCategory.bIsEnabled;
			uint8 ShouldUpdateTextLines = bMissingOldState || (OldState->CategoryStates[Idx].TextLinesRepCounter != NewState->CategoryStates[Idx].TextLinesRepCounter);
			uint8 ShouldUpdateShapes = bMissingOldState || (OldState->CategoryStates[Idx].ShapesRepCounter != NewState->CategoryStates[Idx].ShapesRepCounter);
			uint8 NumDataPacks = IntCastChecked<uint8>(SavedCategory.DataPacks.Num());

			Writer << SavedCategory.CategoryName;

			Writer.WriteBit(BaseFlags);
			Writer.WriteBit(ShouldUpdateTextLines);
			Writer.WriteBit(ShouldUpdateShapes);
			Writer << NumDataPacks;

			if (ChangedCategories[Idx])
			{
				UE_LOGF(LogGameplayDebugReplication, Verbose, "  CATEGORY[%d]:%ls", Idx, *CategoryOb.GetCategoryName().ToString());
			}

			if (ShouldUpdateTextLines)
			{
				UE_LOGF(LogGameplayDebugReplication, Verbose, "  >> replicate lines");
				Writer << SavedCategory.TextLines;
			}

			if (ShouldUpdateShapes)
			{
				UE_LOGF(LogGameplayDebugReplication, Verbose, "  >> replicate shapes");
				Writer << SavedCategory.Shapes;
			}

			for (int32 DataIdx = 0; DataIdx < NumDataPacks; DataIdx++)
			{
				uint8 ShouldUpdateDataPack = bMissingOldState || !OldState->CategoryStates[Idx].DataPackStates.IsValidIndex(DataIdx) ||
					(OldState->CategoryStates[Idx].DataPackStates[DataIdx] != NewState->CategoryStates[Idx].DataPackStates[DataIdx]);

				Writer.WriteBit(ShouldUpdateDataPack);
				if (ShouldUpdateDataPack)
				{
					// send single packet
					FGameplayDebuggerDataPack& DataPack = CategoryOb.ReplicatedDataPacks[DataIdx];

					// OldState is the last state sent, rolled back on a NAK
					// matching its version and offset means the payload already went out
					// a baseline from before a category rebuild describes the previous packs, so matching it says nothing about the current ones
					const bool bHasSentState = !bMissingOldState && (OldState->CategoriesSerial == CategoriesSerial)
						&& OldState->CategoryStates[Idx].DataPackStates.IsValidIndex(DataIdx);
					const bool bHeaderOnly = bHasSentState
						&& (OldState->CategoryStates[Idx].DataPackStates[DataIdx].DataVersion == DataPack.Header.DataVersion)
						&& (OldState->CategoryStates[Idx].DataPackStates[DataIdx].DataOffset == DataPack.Header.DataOffset);
					const UE::GameplayDebugger::Private::FDataPackPacketRange Packet
						= UE::GameplayDebugger::Private::GetDataPackPacketRange(DataPack.Header, bHeaderOnly);
					int32 PacketDataOffset = Packet.DataOffset;

					uint8 IsCompressed = DataPack.Header.bIsCompressed ? 1 : 0;
					Writer.WriteBit(IsCompressed);

					Writer << DataPack.Header.DataVersion;
					Writer << DataPack.Header.SyncCounter;
					Writer << DataPack.Header.DataSize;
					Writer << PacketDataOffset;

					if (Packet.Size > 0)
					{
						Writer.Serialize(DataPack.Data.GetData() + Packet.DataOffset, Packet.Size);
					}

					UE_LOGF(LogGameplayDebugReplication, Verbose, "  >> replicate data pack[%d] progress:%0.f%% (offset:%d packet:%d)"
						, DataIdx, DataPack.Header.DataSize ? (100.0f * (Packet.DataOffset + Packet.Size) / DataPack.Header.DataSize) : 100.0f
						, Packet.DataOffset, Packet.Size);
				}
			}
		}
	}
	else if (DeltaParms.Reader)
	{
		FBitReader& Reader = *DeltaParms.Reader;
		UE_LOGF(LogGameplayDebugReplication, Verbose, "NetDeltaSerialize READ START");

		int32 CategoryCount = 0;
		Reader << CategoryCount;

		// Replicated categories still have to be serialized even if they don't exist on the client.
		// Create a dummy category for these cases
		FGameplayDebuggerCategory DummyCategory;

		bool bHasCategoryStateChanges = false;
		for (int32 Idx = 0; Idx < CategoryCount; Idx++)
		{
			FName CategoryName;
			Reader << CategoryName;

			// Does the category exist on the client?
			// using FindLastByPredicate since that's the only Predicate-based find that returns index.
			const int32 FoundIndex = Owner->Categories.FindLastByPredicate([CategoryName](const TSharedRef<FGameplayDebuggerCategory>& Item)
				{
					return (Item->GetCategoryName() == CategoryName);
				});

			FGameplayDebuggerCategory& CategoryOb = (Owner->Categories.IsValidIndex(FoundIndex)) ? Owner->Categories[FoundIndex].Get() : DummyCategory;
			UE_LOGF(LogGameplayDebugReplication, Verbose, "  CATEGORY[%d]:%ls", FoundIndex, *CategoryOb.GetCategoryName().ToString());

			uint8 BaseFlags = Reader.ReadBit();
			uint8 ShouldUpdateTextLines = Reader.ReadBit();
			uint8 ShouldUpdateShapes = Reader.ReadBit();

			uint8 NumDataPacks = 0;
			Reader << NumDataPacks;

			if (FoundIndex != INDEX_NONE && (int32)NumDataPacks != CategoryOb.ReplicatedDataPacks.Num())
			{
				UE_LOGF(LogGameplayDebugReplication, Error, "Data pack count mismatch! received:%d expected:%d", NumDataPacks, CategoryOb.ReplicatedDataPacks.Num());
				Reader.SetError();
				return false;
			}

			const bool bNewCategoryEnabled = (BaseFlags != 0);
			bHasCategoryStateChanges = bHasCategoryStateChanges || (CategoryOb.bIsEnabled != bNewCategoryEnabled);
			CategoryOb.bIsEnabled = bNewCategoryEnabled;

			if (ShouldUpdateTextLines)
			{
				UE_LOGF(LogGameplayDebugReplication, Verbose, "  >> received lines");
				Reader << CategoryOb.ReplicatedLines;
			}

			if (ShouldUpdateShapes)
			{
				UE_LOGF(LogGameplayDebugReplication, Verbose, "  >> received shapes");
				Reader << CategoryOb.ReplicatedShapes;
			}

			for (uint8 DataIdx = 0; DataIdx < NumDataPacks; DataIdx++)
			{
				uint8 ShouldUpdateDataPack = Reader.ReadBit();

				if (ShouldUpdateDataPack)
				{
					// receive single packet
					FGameplayDebuggerDataPack DataPacket;

					uint8 IsCompressed = Reader.ReadBit();
					DataPacket.Header.bIsCompressed = (IsCompressed != 0);

					Reader << DataPacket.Header.DataVersion;
					Reader << DataPacket.Header.SyncCounter;
					Reader << DataPacket.Header.DataSize;
					Reader << DataPacket.Header.DataOffset;

					const int32 PacketSize = FMath::Min(FGameplayDebuggerDataPack::PacketSize, DataPacket.Header.DataSize - DataPacket.Header.DataOffset);
					if (PacketSize > 0)
					{
						DataPacket.Data.AddUninitialized(PacketSize);
						Reader.Serialize(DataPacket.Data.GetData(), PacketSize);
					}

					Owner->OnReceivedDataPackPacket(FoundIndex, DataIdx, DataPacket);
					UE_LOGF(LogGameplayDebugReplication, Verbose, "  >> replicate data pack[%d] progress:%.0f%%", DataIdx, CategoryOb.ReplicatedDataPacks[DataIdx].GetProgress() * 100.0f);
				}
			}
		}

		// force scene proxy updates if categories changed state
		if (bHasCategoryStateChanges)
		{
			Owner->MarkComponentsRenderStateDirty();
		}
	}

	return true;
}

void FGameplayDebuggerNetPack::OnCategoriesChanged()
{
	SavedData.Reset();
	SavedData.SetNum(Owner->Categories.Num());
	CategoriesSerial++;
}

//////////////////////////////////////////////////////////////////////////
// AGameplayDebuggerCategoryReplicator

AGameplayDebuggerCategoryReplicator::AGameplayDebuggerCategoryReplicator(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bAllowTickOnDedicatedServer = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
	PrimaryActorTick.bStartWithTickEnabled = false;

#if WITH_EDITOR
	SetIsTemporarilyHiddenInEditor(true);
#endif

#if WITH_EDITORONLY_DATA
	bHiddenEdLevel = true;
	bHiddenEdLayer = true;
	bHiddenEd = true;
	bEditable = false;
#endif

	bIsEnabled = false;
	bIsEnabledLocal = false;
	bHasAuthority = false;
	bIsLocal = false;
	bIsEditorWorldReplicator = false;
	bReplicates = true;

	ReplicatedData.Owner = this;

	bSendDataPacksUsingRPC = false;
	bOnlyRelevantToOwner = true;
}

void AGameplayDebuggerCategoryReplicator::BeginPlay()
{
	Super::BeginPlay();

	UWorld* World = GetWorld();
	check(World);
	const ENetMode NetMode = World->GetNetMode();
	bHasAuthority = FGameplayDebuggerUtils::IsAuthority(World);
	bIsLocal = !OwnerPC || OwnerPC->IsLocalPlayerController();

	Init();
}

void AGameplayDebuggerCategoryReplicator::OnReplicationStartedForIris(const FOnReplicationStartedParams& Params)
{
	if (UReplicationSystem* ReplicationSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(this))
	{
		// If iris is enabled, datapack-packets are always sent using RPC`s and we also requires PreReplication to called in order to populate replicated data outside of serialization.
		SetCallPreReplication(true);
		bSendDataPacksUsingRPC = true;

		// Mark this as a debugobject to allow it to write more data not counting towards the bandwidth limits
		if (UEngineReplicationBridge* Bridge = ReplicationSystem->GetReplicationBridgeAs<UEngineReplicationBridge>())
		{
			ReplicationSystem->SetIsDebugObject(Bridge->GetReplicatedRefHandle(this));
			ReplicationSystem->SetStaticPriority(Bridge->GetReplicatedRefHandle(this), 10.f);
		}
	}

	Super::OnReplicationStartedForIris(Params);
}

const AActor* AGameplayDebuggerCategoryReplicator::GetNetOwner() const 
{
	return OwnerPC.Get();
}

UPlayer* AGameplayDebuggerCategoryReplicator::GetNetOwningPlayer()
{
	if (const AActor* NetOwner = GetNetOwner())
	{
		if (NetOwner->GetLocalRole() == ROLE_Authority)
		{
			return GetNetOwningPlayerAnyRole();
		}
	}

	return nullptr;
}

UPlayer* AGameplayDebuggerCategoryReplicator::GetNetOwningPlayerAnyRole()
{
	if (AActor* NetOwner = OwnerPC.Get())
	{
		return NetOwner->GetNetOwningPlayerAnyRole();
	}

	return nullptr;
}

#if WITH_EDITOR
void AGameplayDebuggerCategoryReplicator::InitForEditor()
{
	bHasAuthority = true;
	bIsLocal = true;
	bIsEditorWorldReplicator = true;
	Init();
}
#endif // WITH_EDITOR

void AGameplayDebuggerCategoryReplicator::Init()
{
	UWorld* World = GetWorld();
	check(World);

	FGameplayDebuggerAddonManager& AddonManager = FGameplayDebuggerAddonManager::GetCurrent();
	AddonManager.OnCategoriesChanged.AddUObject(this, &AGameplayDebuggerCategoryReplicator::OnCategoriesChanged);
	AddonManager.OnExtensionsChanged.AddUObject(this, &AGameplayDebuggerCategoryReplicator::OnExtensionsChanged);

	OnCategoriesChanged();
	OnExtensionsChanged();

	SetActorHiddenInGame(!bIsLocal);
	if (bIsLocal)
	{
		RenderingComp = NewObject<UGameplayDebuggerRenderingComponent>(this, TEXT("RenderingComp"));
		RenderingComp->RegisterComponentWithWorld(World);
		RootComponent = RenderingComp;
	}
	
	if (bHasAuthority)
	{
		SetEnabled(FGameplayDebuggerAddonBase::IsSimulateInEditor());
	}

	AGameplayDebuggerPlayerManager& PlayerManager = AGameplayDebuggerPlayerManager::GetCurrent(World);
	PlayerManager.RegisterReplicator(*this);
}

void AGameplayDebuggerCategoryReplicator::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);

	SetReplicatorOwner(nullptr);

	// Disable extensions to clear UI state
	NotifyCategoriesToolState(false);
	NotifyExtensionsToolState(false);

	FGameplayDebuggerAddonManager& AddonManager = FGameplayDebuggerAddonManager::GetCurrent();
	AddonManager.OnCategoriesChanged.RemoveAll(this);
	AddonManager.OnExtensionsChanged.RemoveAll(this);
}

void AGameplayDebuggerCategoryReplicator::OnCategoriesChanged()
{
	FGameplayDebuggerAddonManager& AddonManager = FGameplayDebuggerAddonManager::GetCurrent();
	AddonManager.CreateCategories(*this, Categories);

	ReplicatedData.OnCategoriesChanged();

	if (bIsLocal)
	{
		AGameplayDebuggerPlayerManager& PlayerManager = AGameplayDebuggerPlayerManager::GetCurrent(GetWorld());
		PlayerManager.RefreshInputBindings(*this);
	}
}

void AGameplayDebuggerCategoryReplicator::OnExtensionsChanged()
{
	FGameplayDebuggerAddonManager& AddonManager = FGameplayDebuggerAddonManager::GetCurrent();
	AddonManager.CreateExtensions(*this, Extensions);

	if (bIsLocal)
	{
		AGameplayDebuggerPlayerManager& PlayerManager = AGameplayDebuggerPlayerManager::GetCurrent(GetWorld());
		PlayerManager.RefreshInputBindings(*this);
	}
}

UNetConnection* AGameplayDebuggerCategoryReplicator::GetNetConnection() const
{
	return (OwnerPC.GetResidence() != EResidence::Remote && IsValid(OwnerPC)) ? OwnerPC->GetNetConnection() : nullptr;
}

bool AGameplayDebuggerCategoryReplicator::IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const
{
	return (RealViewer == OwnerPC);
}

/// @cond DOXYGEN_WARNINGS

void AGameplayDebuggerCategoryReplicator::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(AGameplayDebuggerCategoryReplicator, OwnerPC);
	DOREPLIFETIME(AGameplayDebuggerCategoryReplicator, DebugActor);
	DOREPLIFETIME(AGameplayDebuggerCategoryReplicator, VisLogSync);
	DOREPLIFETIME(AGameplayDebuggerCategoryReplicator, bIsEnabled);
	DOREPLIFETIME(AGameplayDebuggerCategoryReplicator, ReplicatedData);

	// The visibility of the replicator actor is code driven (hidden on dedicated server, visible otherwise) and should not be replicated
	DISABLE_REPLICATED_PRIVATE_PROPERTY(AActor, bHidden);
}

bool AGameplayDebuggerCategoryReplicator::ServerSetEnabled_Validate(bool bEnable)
{
	return true;
}

void AGameplayDebuggerCategoryReplicator::ServerSetEnabled_Implementation(bool bEnable)
{
	SetEnabled(bEnable);
}

bool AGameplayDebuggerCategoryReplicator::ServerSetDebugActor_Validate(AActor* Actor, bool bSelectInEditor)
{
	return true;
}

void AGameplayDebuggerCategoryReplicator::ServerSetDebugActor_Implementation(AActor* Actor, bool bSelectInEditor)
{
	SetDebugActor(Actor, bSelectInEditor);
}

bool AGameplayDebuggerCategoryReplicator::ServerSetViewPoint_Validate(const FVector& InViewLocation, const FVector& InViewDirection)
{
	return true;
}

void AGameplayDebuggerCategoryReplicator::ServerSetViewPoint_Implementation(const FVector& InViewLocation, const FVector& InViewDirection)
{
	SetViewPoint(InViewLocation, InViewDirection);
}

bool AGameplayDebuggerCategoryReplicator::ServerResetViewPoint_Validate()
{
	return true;
}

void AGameplayDebuggerCategoryReplicator::ServerResetViewPoint_Implementation()
{
	ResetViewPoint();
}

bool AGameplayDebuggerCategoryReplicator::ServerSetCategoryEnabled_Validate(int32 CategoryId, bool bEnable)
{
	return true;
}

void AGameplayDebuggerCategoryReplicator::ServerSetCategoryEnabled_Implementation(int32 CategoryId, bool bEnable)
{
	UE_LOGF(LogGameplayDebugReplication, Error, "%s is Deprecated. Use ServerSetCategoryNameEnabled", __func__);
	SetCategoryEnabled(CategoryId, bEnable);
}

bool AGameplayDebuggerCategoryReplicator::ServerSetCategoryNameEnabled_Validate(FName CategoryName, bool bEnable)
{
	return true;
}

void AGameplayDebuggerCategoryReplicator::ServerSetCategoryNameEnabled_Implementation(FName CategoryName, bool bEnable)
{
	const int32 CategoryIndex = FindCategoryIdByName(CategoryName);

	if (CategoryIndex != INDEX_NONE)
	{
		SetCategoryEnabled(CategoryIndex, bEnable);
	}
}

bool AGameplayDebuggerCategoryReplicator::ServerSendCategoryInputEvent_Validate(int32 CategoryId, int32 HandlerId)
{
	return true;
}

void AGameplayDebuggerCategoryReplicator::ServerSendCategoryInputEvent_Implementation(int32 CategoryId, int32 HandlerId)
{
	UE_LOGF(LogGameplayDebugReplication, Error, "%s is Deprecated. Use ServerSendCategoryNameInputEvent", __func__);
	SendCategoryInputEvent(CategoryId, HandlerId);
}

bool AGameplayDebuggerCategoryReplicator::ServerSendCategoryNameInputEvent_Validate(FName CategoryName, int32 HandlerId)
{
	return true;
}

void AGameplayDebuggerCategoryReplicator::ServerSendCategoryNameInputEvent_Implementation(FName CategoryName, int32 HandlerId)
{
	const int32 CategoryIndex = FindCategoryIdByName(CategoryName);

	if (CategoryIndex != INDEX_NONE)
	{
		SendCategoryInputEvent(CategoryIndex, HandlerId);
	}	
}

bool AGameplayDebuggerCategoryReplicator::ServerSendCategoryInputEventByHandlerName_Validate(FName CategoryName, FName HandlerName, uint16 Serial)
{
	return true;
}

void AGameplayDebuggerCategoryReplicator::ServerSendCategoryInputEventByHandlerName_Implementation(FName CategoryName, FName HandlerName
	, uint16 Serial)
{
	RunCategoryInputByName(CategoryName, HandlerName, Serial);
}

void AGameplayDebuggerCategoryReplicator::ClientCategoryInputAck_Implementation(uint16 Serial, uint8 Result, const TArray<int16>& PackDataVersions)
{
	// acks stay until their requester consumes them
	// a bounded backlog covers requesters that went away
	constexpr int32 MaxHeldAcks = 32;
	if (CategoryInputAcks.Num() >= MaxHeldAcks)
	{
		CategoryInputAcks.RemoveAt(0);
	}
	FGameplayDebuggerCategoryInputAck& Ack = CategoryInputAcks.AddDefaulted_GetRef();
	Ack.Serial = Serial;
	Ack.Result = static_cast<EGameplayDebuggerInputAck>(Result);
	Ack.PackDataVersions = PackDataVersions;
}

bool AGameplayDebuggerCategoryReplicator::ServerSendExtensionInputEvent_Validate(int32 ExtensionId, int32 HandlerId)
{
	return true;
}

void AGameplayDebuggerCategoryReplicator::ServerSendExtensionInputEvent_Implementation(int32 ExtensionId, int32 HandlerId)
{
	SendExtensionInputEvent(ExtensionId, HandlerId);
}

/// @endcond

void AGameplayDebuggerCategoryReplicator::OnReceivedDataPackPacket(int32 CategoryId, int32 DataPackId, const FGameplayDebuggerDataPack& DataPacket)
{
	if (Categories.IsValidIndex(CategoryId) && Categories[CategoryId]->ReplicatedDataPacks.IsValidIndex(DataPackId))
	{
		FGameplayDebuggerDataPack& DataPack = Categories[CategoryId]->ReplicatedDataPacks[DataPackId];
		bool bIsPacketValid = false;

		if (DataPack.Header.DataVersion != DataPacket.Header.DataVersion)
		{
			// new content of data pack:
			if (DataPacket.Header.DataOffset == 0)
			{
				// first packet of data, replace old data pack's intermediate data
				DataPack.Header = DataPacket.Header;
				DataPack.Data = DataPacket.Data;
				bIsPacketValid = true;
			}
			else
			{
				// somewhere in the middle, discard packet
				UE_LOGF(LogGameplayDebugReplication, Verbose, "Error: received packet from the middle of content with different version, discarding! (category[%d]:%ls, packet.DataVersion:%d packet.DataOffset:%d, data[%d].DataVersion:%d)",
					CategoryId, *Categories[CategoryId]->GetCategoryName().ToString(),
					DataPacket.Header.DataVersion,
					DataPacket.Header.DataOffset,
					DataPackId, DataPack.Header.DataVersion);
			}
		}
		else if (DataPack.Header.DataOffset == DataPack.Header.DataSize)
		{
			// this content version is already complete here, so only the debug actor sync counter can have moved
			DataPack.Header.SyncCounter = DataPacket.Header.SyncCounter;
		}
		else if (DataPack.Data.Num() < DataPacket.Header.DataSize)
		{
			// another packet for existing data pack
			if (DataPacket.Header.DataOffset == DataPack.Data.Num())
			{
				// offset matches, this is next expected packet
				DataPack.Data.Append(DataPacket.Data);
				DataPack.Header.DataOffset = DataPack.Data.Num();
				bIsPacketValid = true;
			}
			else
			{
				// offset mismatch, discard packet
				UE_LOGF(LogGameplayDebugReplication, Verbose, "Error: received packet doesn't match expected chunk, discarding! (category[%d]:%ls, packet.DataOffset:%d, data[%d].DataOffset:%d data[%d].Data.Num:%d)",
					CategoryId, *Categories[CategoryId]->GetCategoryName().ToString(),
					DataPacket.Header.DataOffset,
					DataPackId, DataPack.Header.DataOffset,
					DataPackId, DataPack.Data.Num());
			}
		}

		// check if data pack is now complete
		if (bIsPacketValid && (DataPack.Data.Num() == DataPack.Header.DataSize))
		{
			// complete
			UE_LOGF(LogGameplayDebugReplication, Verbose, "Category[%d].DataPack[%d] RECEIVED, DataVersion:%d DataSize:%d SyncCounter:%d",
				CategoryId, DataPackId, DataPack.Header.DataVersion, DataPack.Header.DataSize, DataPack.Header.SyncCounter);

			DataPack.OnReplicated();
			Categories[CategoryId]->OnDataPackReplicated(DataPackId);
		}
	}
}

void AGameplayDebuggerCategoryReplicator::TickActor(float DeltaTime, enum ELevelTick TickType, FActorTickFunction& ThisTickFunction)
{
	Super::TickActor(DeltaTime, TickType, ThisTickFunction);
	// packets go out during replication, after the tick, so an ack waiting on a transfer is answered before the collect re-arms the pack
	if (bHasAuthority)
	{
		FlushPendingCategoryInputAcks();
	}
	if (OwnerPC || bIsEditorWorldReplicator)
	{
		CollectCategoryData();
	}
}

void AGameplayDebuggerCategoryReplicator::PostNetReceive()
{
	Super::PostNetReceive();

	// force scene proxy updates if tool changed state
	if (bIsEnabled != bIsEnabledLocal)
	{
		bIsEnabledLocal = bIsEnabled;
		MarkComponentsRenderStateDirty();
	}
}

void AGameplayDebuggerCategoryReplicator::CollectCategoryData(bool bForce)
{
	const double GameTime = GetWorld()->GetTimeSeconds();

#if ENABLE_VISUAL_LOG
	const FVisualLogger& VLogger = FVisualLogger::Get();
	VisLogSync.DeviceIDs.Reset();
	if (VLogger.IsRecordingToFile())
	{
		const TArray<FVisualLogDevice*>& LogDevices = VLogger.GetDevices();
		for (const FVisualLogDevice* Device : LogDevices)
		{
			VisLogSync.DeviceIDs += FString::Printf(TEXT("%u, "), Device ? Device->GetShortSessionID() : 0);
		}
	}
#endif // ENABLE_VISUAL_LOG

	for (int32 Idx = 0; Idx < Categories.Num(); Idx++)
	{
		FGameplayDebuggerCategory& CategoryOb = Categories[Idx].Get();
		if (CategoryOb.bHasAuthority && CategoryOb.bIsEnabled && (bForce || (GameTime - CategoryOb.LastCollectDataTime) > CategoryOb.CollectDataInterval))
		{
			CollectOneCategory(Idx, GameTime);
		}
	}
}

void AGameplayDebuggerCategoryReplicator::CollectCategoryDataById(const int32 CategoryId)
{
	checkf(Categories.IsValidIndex(CategoryId), TEXT("CollectCategoryDataById: invalid category id %d"), CategoryId);
	const FGameplayDebuggerCategory& CategoryOb = Categories[CategoryId].Get();
	checkf(CategoryOb.bHasAuthority && CategoryOb.bIsEnabled, TEXT("CollectCategoryDataById: category %s is not authority-enabled")
		, *CategoryOb.GetCategoryName().ToString());
	CollectOneCategory(CategoryId, GetWorld()->GetTimeSeconds());
}

void AGameplayDebuggerCategoryReplicator::CollectOneCategory(const int32 CategoryId, const double GameTime)
{
	FGameplayDebuggerCategory& CategoryOb = Categories[CategoryId].Get();

	// prepare data packs before calling CollectData
	for (int32 DataPackIdx = 0; DataPackIdx < CategoryOb.ReplicatedDataPacks.Num(); DataPackIdx++)
	{
		FGameplayDebuggerDataPack& DataPack = CategoryOb.ReplicatedDataPacks[DataPackIdx];
		DataPack.bIsDirty = false;

		if ((DataPack.Flags == EGameplayDebuggerDataPack::ResetOnTick) ||
			(DataPack.Flags == EGameplayDebuggerDataPack::ResetOnActorChange && DataPack.Header.SyncCounter != DebugActor.SyncCounter))
		{
			DataPack.ResetDelegate.Execute();
		}
	}

	CategoryOb.ReplicatedLines.Reset();
	CategoryOb.ReplicatedShapes.Reset();

	CategoryOb.CollectData(OwnerPC, DebugActor.Actor.Get());
	CategoryOb.LastCollectDataTime = GameTime;

	// update dirty data packs
	bool bEveryPackSerialized = true;
	for (int32 DataPackIdx = 0; DataPackIdx < CategoryOb.ReplicatedDataPacks.Num(); DataPackIdx++)
	{
		FGameplayDebuggerDataPack& DataPack = CategoryOb.ReplicatedDataPacks[DataPackIdx];
		if (CategoryOb.bIsLocal)
		{
			const bool bWasDirty = DataPack.CheckDirtyAndUpdate();
			if (bWasDirty)
			{
				CategoryOb.OnDataPackReplicated(DataPackIdx);
			}

			if (CategoryOb.bHasAuthority)
			{
				// update sync counter for local & auth packs (no data replication), otherwise they can be reset
				DataPack.Header.SyncCounter = DebugActor.SyncCounter;
			}
		}
		else
		{
			// RequestReplication leaves a pack in flight alone, so its content stays the one collected before this call
			if (DataPack.IsAwaitingConfirmation())
			{
				bEveryPackSerialized = false;
			}
			const bool bWasDirty = DataPack.RequestReplication(DebugActor.SyncCounter);
			if (bWasDirty)
			{
				UE_LOGF(LogGameplayDebugReplication, Verbose, "Category[%d].DataPack[%d] SENT, DataVersion:%d DataSize:%d SyncCounter:%d",
					CategoryId, DataPackIdx, DataPack.Header.DataVersion, DataPack.Header.DataSize, DataPack.Header.SyncCounter);
			}
		}
	}

	if (bEveryPackSerialized)
	{
		for (FPendingCategoryInputAck& Pending : PendingCategoryInputAcks)
		{
			if (Pending.CategoryName == CategoryOb.GetCategoryName())
			{
				Pending.bCollectedAfterHandler = true;
			}
		}
	}
	FlushCategoryInputAcks(CategoryOb.GetCategoryName());
}

void AGameplayDebuggerCategoryReplicator::SendCategoryInputEventByName(const FName CategoryName, const FName HandlerName, const uint16 Serial)
{
	if (bHasAuthority)
	{
		RunCategoryInputByName(CategoryName, HandlerName, Serial);
	}
	else
	{
		ServerSendCategoryInputEventByHandlerName(CategoryName, HandlerName, Serial);
	}
}

void AGameplayDebuggerCategoryReplicator::RunCategoryInputByName(const FName CategoryName, const FName HandlerName, const uint16 Serial)
{
	// the tick that would flush the ack is off while the tool is
	if (!bIsEnabled)
	{
		ClientCategoryInputAck(Serial, static_cast<uint8>(EGameplayDebuggerInputAck::ToolDisabled), {});
		return;
	}
	const int32 CategoryId = FindCategoryIdByName(CategoryName);
	if (CategoryId == INDEX_NONE)
	{
		ClientCategoryInputAck(Serial, static_cast<uint8>(EGameplayDebuggerInputAck::UnknownCategory), {});
		return;
	}

	FGameplayDebuggerCategory& CategoryOb = Categories[CategoryId].Get();
	const int32 HandlerId = CategoryOb.FindInputHandlerIdByName(HandlerName);
	FGameplayDebuggerInputHandler* InputHandler = HandlerId != INDEX_NONE ? &CategoryOb.GetInputHandler(HandlerId) : nullptr;
	if (!InputHandler)
	{
		ClientCategoryInputAck(Serial, static_cast<uint8>(EGameplayDebuggerInputAck::UnknownHandler), {});
		return;
	}
	if (InputHandler->Mode == EGameplayDebuggerInputMode::Local)
	{
		ClientCategoryInputAck(Serial, static_cast<uint8>(EGameplayDebuggerInputAck::LocalHandler), {});
		return;
	}

	InputHandler->Delegate.ExecuteIfBound();

	// the ack queues before the collect
	// the collect's flush answers it when no pack awaits confirmation, else a later tick's does
	constexpr int32 MaxPendingAcks = 32;
	if (PendingCategoryInputAcks.Num() >= MaxPendingAcks)
	{
		ClientCategoryInputAck(PendingCategoryInputAcks[0].Serial, static_cast<uint8>(EGameplayDebuggerInputAck::Superseded), {});
		PendingCategoryInputAcks.RemoveAt(0);
	}
	FPendingCategoryInputAck& Pending = PendingCategoryInputAcks.AddDefaulted_GetRef();
	Pending.Serial = Serial;
	Pending.CategoryName = CategoryName;
	if (IsCollectingCategoryInput(CategoryOb))
	{
		CollectCategoryDataById(CategoryId);
	}
	else
	{
		FlushCategoryInputAcks(CategoryName);
	}
}

bool AGameplayDebuggerCategoryReplicator::IsCollectingCategoryInput(const FGameplayDebuggerCategory& CategoryOb) const
{
	return (OwnerPC || bIsEditorWorldReplicator) && CategoryOb.bHasAuthority && CategoryOb.bIsEnabled;
}

void AGameplayDebuggerCategoryReplicator::FlushPendingCategoryInputAcks()
{
	TArray<FName, TInlineAllocator<4>> CategoryNames;
	for (const FPendingCategoryInputAck& Pending : PendingCategoryInputAcks)
	{
		CategoryNames.AddUnique(Pending.CategoryName);
	}
	for (const FName CategoryName : CategoryNames)
	{
		FlushCategoryInputAcks(CategoryName);
	}
}

void AGameplayDebuggerCategoryReplicator::FlushCategoryInputAcks(const FName CategoryName)
{
	const bool bHasPending = PendingCategoryInputAcks.ContainsByPredicate([CategoryName](const FPendingCategoryInputAck& Pending)
	{
		return Pending.CategoryName == CategoryName;
	});
	if (!bHasPending)
	{
		return;
	}
	const int32 CategoryId = FindCategoryIdByName(CategoryName);
	if (CategoryId == INDEX_NONE)
	{
		UE_LOGF(LogGameplayDebugReplication, Warning, "Category %ls is no longer registered; failing its pending input acks"
			, *CategoryName.ToString());
		AnswerPendingCategoryInputAcks(CategoryName, EGameplayDebuggerInputAck::CategoryRemovedAfterRun, {});
		return;
	}

	const FGameplayDebuggerCategory& CategoryOb = Categories[CategoryId].Get();
	TArray<int16> PackDataVersions;
	for (const FGameplayDebuggerDataPack& DataPack : CategoryOb.ReplicatedDataPacks)
	{
		if (DataPack.IsAwaitingConfirmation())
		{
			return;
		}
		PackDataVersions.Add(DataPack.Header.DataVersion);
	}

	const bool bNeedsCollect = PendingCategoryInputAcks.ContainsByPredicate([CategoryName](const FPendingCategoryInputAck& Pending)
	{
		return Pending.CategoryName == CategoryName && !Pending.bCollectedAfterHandler;
	});
	// a category that is not collecting answers at once
	// nothing more will be collected, so the ack reports only that the handler ran
	if (bNeedsCollect && IsCollectingCategoryInput(CategoryOb))
	{
		// the handler ran while a pack was in flight, so no version holds its effect yet
		// the collect marks the acks and flushes again
		CollectCategoryDataById(CategoryId);
		return;
	}

	AnswerPendingCategoryInputAcks(CategoryName, EGameplayDebuggerInputAck::Ok, PackDataVersions);
}

void AGameplayDebuggerCategoryReplicator::AnswerPendingCategoryInputAcks(const FName CategoryName, const EGameplayDebuggerInputAck Result
	, const TArray<int16>& PackDataVersions)
{
	for (int32 Idx = 0; Idx < PendingCategoryInputAcks.Num(); )
	{
		if (PendingCategoryInputAcks[Idx].CategoryName == CategoryName)
		{
			ClientCategoryInputAck(PendingCategoryInputAcks[Idx].Serial, static_cast<uint8>(Result), PackDataVersions);
			PendingCategoryInputAcks.RemoveAt(Idx);
		}
		else
		{
			Idx++;
		}
	}
}

void AGameplayDebuggerCategoryReplicator::ConsumeCategoryInputAck(const uint16 Serial)
{
	CategoryInputAcks.RemoveAll([Serial](const FGameplayDebuggerCategoryInputAck& Ack) { return Ack.Serial == Serial; });
}

int32 AGameplayDebuggerCategoryReplicator::FindCategoryIdByName(const FName CategoryName) const
{
	return Categories.IndexOfByPredicate([CategoryName](const TSharedRef<FGameplayDebuggerCategory>& Item)
	{
		return Item->GetCategoryName() == CategoryName;
	});
}

void AGameplayDebuggerCategoryReplicator::SendDataPackPacket(FName CategoryName, int32 DataPackIdx, FGameplayDebuggerDataPack& DataPack)
{
	SendDataPackPacketInternal(CategoryName, DataPackIdx, DataPack, /*bHeaderOnly*/ false);
}

void AGameplayDebuggerCategoryReplicator::SendDataPackHeaderPacket(FName CategoryName, int32 DataPackIdx, FGameplayDebuggerDataPack& DataPack)
{
	SendDataPackPacketInternal(CategoryName, DataPackIdx, DataPack, /*bHeaderOnly*/ true);
}

void AGameplayDebuggerCategoryReplicator::SendDataPackPacketInternal(FName CategoryName, int32 DataPackIdx, FGameplayDebuggerDataPack& DataPack
	, bool bHeaderOnly)
{
	FGameplayDebuggerDataPackRPCParams Params;

	Params.CategoryName = CategoryName;
	Params.DataPackIdx = DataPackIdx;
	Params.Header = DataPack.Header;
	const UE::GameplayDebugger::Private::FDataPackPacketRange Packet
		= UE::GameplayDebugger::Private::GetDataPackPacketRange(DataPack.Header, bHeaderOnly);
	Params.Header.DataOffset = Packet.DataOffset;
	if (Packet.Size > 0)
	{
		Params.Data.Append(DataPack.Data.GetData() + Packet.DataOffset, Packet.Size);
	}

	UE_LOGF(LogGameplayDebugReplication, Verbose, "  >> replicate data pack[%d] RPC progress:%0.f%% (offset:%d packet:%d)"
		, DataPackIdx, DataPack.Header.DataSize ? (100.0f * (Packet.DataOffset + Packet.Size) / DataPack.Header.DataSize) : 100.0f
		, Packet.DataOffset, Packet.Size);

	ClientDataPackPacket(Params);

	// As we are sending this as a reliable RPC we "ack" it immediately
	if (DataPack.bNeedsConfirmation && !DataPack.bReceived)
	{
		DataPack.OnPacketRequest(Params.Header.DataVersion, Params.Header.DataOffset);
	}
};

void AGameplayDebuggerCategoryReplicator::ClientDataPackPacket_Implementation(const FGameplayDebuggerDataPackRPCParams& Params)
{
	// Does the category exist on the client?
	// using FindLastByPredicate since that's the only Predicate-based find that returns index.
	const FName CategoryName = Params.CategoryName;
	const int32 FoundIndex = Categories.FindLastByPredicate([CategoryName](const TSharedRef<FGameplayDebuggerCategory>& Item) { return (Item->GetCategoryName() == CategoryName);});	
	if (FoundIndex == INDEX_NONE)
	{
		return;
	}

	// receive single packet
	FGameplayDebuggerDataPack DataPacket;

	DataPacket.Header = Params.Header;

	const int32 PacketSize = FMath::Min(FGameplayDebuggerDataPack::PacketSize, DataPacket.Header.DataSize - DataPacket.Header.DataOffset);
	if (PacketSize > 0)
	{
		DataPacket.Data.Append(Params.Data.GetData(), PacketSize);
	}
	
	OnReceivedDataPackPacket(FoundIndex, Params.DataPackIdx, DataPacket);

	const FGameplayDebuggerCategory& CategoryOb = Categories[FoundIndex].Get();
	UE_LOGF(LogGameplayDebugReplication, Verbose, "  >> replicate data pack[%d] progress:%.0f%%", Params.DataPackIdx, CategoryOb.ReplicatedDataPacks[Params.DataPackIdx].GetProgress() * 100.0f);	
}

bool AGameplayDebuggerCategoryReplicator::GetViewPoint(FVector& OutViewLocation, FVector& OutViewDirection) const
{
	if (IsViewPointSet())
	{
		OutViewLocation = ViewLocation.GetValue();
		OutViewDirection = ViewDirection.GetValue();
		return true;
	}

	return false;
}

void AGameplayDebuggerCategoryReplicator::SetReplicatorOwner(APlayerController* InOwnerPC)
{
	if (!bIsEnabled)
	{
		// can't use bHasAuthority, BeginPlay was not called yet
		UWorld* World = GetWorld();
		if (FGameplayDebuggerUtils::IsAuthority(World))
		{
			APlayerController* OldOwner = OwnerPC;
			OwnerPC = InOwnerPC;
			NotifyDebuggerOwnerChange.Broadcast(this, OldOwner);

			UE_VLOG_UELOGF(this, LogGameplayDebugReplication, Log, "Set OWNER PC %ls / %ls / %ls"
				, *GetNameSafe(InOwnerPC), InOwnerPC ? *GetNameSafe(InOwnerPC->GetPawn()) : TEXT_EMPTY
				, InOwnerPC ? *InOwnerPC->GetHumanReadableName() : TEXT_EMPTY);
		}
	}
}

void AGameplayDebuggerCategoryReplicator::SetEnabled(bool bEnable)
{
	UE_VLOG_UELOGF(this, LogGameplayDebugReplication, Log, "SetEnabled %ls", TEXT_CONDITION(bEnable));

	if (bHasAuthority)
	{
		bIsEnabled = bEnable;
		bIsEnabledLocal = bEnable;
		SetActorTickEnabled(bEnable);
		if (!bEnable)
		{
			// with the tick off these would wait for the next enable and go out stale
			// their handlers already ran
			for (const FPendingCategoryInputAck& Pending : PendingCategoryInputAcks)
			{
				ClientCategoryInputAck(Pending.Serial, static_cast<uint8>(EGameplayDebuggerInputAck::ToolDisabledAfterRun), {});
			}
			PendingCategoryInputAcks.Reset();
		}
	}
	else
	{
		ServerSetEnabled(bEnable);
	}

	MarkComponentsRenderStateDirty();
	NotifyCategoriesToolState(bEnable);

	// extensions will NOT work with simulate mode, they are meant to handle additional input
	const bool bEnableExtensions = bEnable && !FGameplayDebuggerAddonBase::IsSimulateInEditor();
	NotifyExtensionsToolState(bEnableExtensions);
}

void AGameplayDebuggerCategoryReplicator::SetDebugActor(AActor* Actor, bool bSelectInEditor)
{
	UE_VLOG_UELOGF(this, LogGameplayDebugReplication, Log, "SetDebugActor %ls", *GetNameSafe(Actor));	
	if (bHasAuthority)
	{
		if (DebugActor.Actor != Actor)
		{
			DebugActor.Actor = Actor;
			DebugActor.ActorName = Actor ? Actor->GetFName() : NAME_None;
			DebugActor.SyncCounter++;

#if WITH_EDITOR
			if (bSelectInEditor)
			{
				USelection* SelectedActors = GEditor ? GEditor->GetSelectedActors() : NULL;
				if (SelectedActors && Actor)
				{
					SelectedActors->DeselectAll();
					SelectedActors->Select(Actor);
				}
			}
#endif // WITH_EDITOR
		}
	}
	else
	{
		ServerSetDebugActor(Actor, bSelectInEditor);
	}
}

void AGameplayDebuggerCategoryReplicator::SetViewPoint(const FVector& InViewLocation, const FVector& InViewDirection)
{
	ViewLocation = InViewLocation;
	ViewDirection = InViewDirection;

	if (!bHasAuthority)
	{
		ServerSetViewPoint(InViewLocation, InViewDirection);
	}
}

void AGameplayDebuggerCategoryReplicator::ResetViewPoint()
{
	ViewLocation.Reset();
	ViewDirection.Reset();

	if (!bHasAuthority)
	{
		ServerResetViewPoint();
	}
}

void AGameplayDebuggerCategoryReplicator::SetCategoryEnabled(int32 CategoryId, bool bEnable)
{
	if (!Categories.IsValidIndex(CategoryId))
	{
		return;
	}

	if (bHasAuthority)
	{
		UE_VLOG_UELOGF(this, LogGameplayDebugReplication, Log, "SetCategoryEnabled[%d]:%d (%ls)", CategoryId, bEnable ? 1 : 0, *Categories[CategoryId]->GetCategoryName().ToString());
		Categories[CategoryId]->bIsEnabled = bEnable;
	}
	else
	{
		FName CategoryName = Categories[CategoryId]->GetCategoryName();
		ServerSetCategoryNameEnabled(CategoryName, bEnable);
	}

	MarkComponentsRenderStateDirty();
}

void AGameplayDebuggerCategoryReplicator::SendCategoryInputEvent(int32 CategoryId, int32 HandlerId)
{
	if (HandlerId >= 0 && Categories.IsValidIndex(CategoryId) &&
		HandlerId < Categories[CategoryId]->GetNumInputHandlers())
	{
		// check enabled category only on local (instigating) side
		if (!bIsLocal || IsCategoryEnabled(CategoryId))
		{
			FGameplayDebuggerInputHandler& InputHandler = Categories[CategoryId]->GetInputHandler(HandlerId);
			if (InputHandler.Mode == EGameplayDebuggerInputMode::Local || bHasAuthority)
			{
				InputHandler.Delegate.ExecuteIfBound();
			}
			else
			{
				ServerSendCategoryNameInputEvent(Categories[CategoryId]->GetCategoryName(), HandlerId);
			}
		}
	}
}

void AGameplayDebuggerCategoryReplicator::SendExtensionInputEvent(int32 ExtensionId, int32 HandlerId)
{
	if (HandlerId >= 0 && Extensions.IsValidIndex(ExtensionId) &&
		HandlerId < Extensions[ExtensionId]->GetNumInputHandlers())
	{
		FGameplayDebuggerInputHandler& InputHandler = Extensions[ExtensionId]->GetInputHandler(HandlerId);
		if (InputHandler.Mode == EGameplayDebuggerInputMode::Local || bHasAuthority)
		{
			InputHandler.Delegate.ExecuteIfBound();
		}
		else
		{
			ServerSendExtensionInputEvent(ExtensionId, HandlerId);
		}
	}
}

void AGameplayDebuggerCategoryReplicator::NotifyCategoriesToolState(bool bIsActive)
{
	for (int32 Idx = 0; Idx < Categories.Num(); Idx++)
	{
		FGameplayDebuggerCategory& CategoryOb = Categories[Idx].Get();
		if (bIsActive)
		{
			CategoryOb.OnGameplayDebuggerActivated();
		}
		else
		{
			CategoryOb.OnGameplayDebuggerDeactivated();
		}
	}
}

void AGameplayDebuggerCategoryReplicator::NotifyExtensionsToolState(bool bIsActive)
{
	for (int32 Idx = 0; Idx < Extensions.Num(); Idx++)
	{
		FGameplayDebuggerExtension& ExtensionOb = Extensions[Idx].Get();
		if (bIsActive)
		{
			ExtensionOb.OnGameplayDebuggerActivated();
		}
		else
		{
			ExtensionOb.OnGameplayDebuggerDeactivated();
		}
	}
}

bool AGameplayDebuggerCategoryReplicator::IsCategoryEnabled(int32 CategoryId) const
{
	return Categories.IsValidIndex(CategoryId) && Categories[CategoryId]->IsCategoryEnabled(); 
}


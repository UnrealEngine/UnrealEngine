// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Class.h"
#include "GameFramework/Actor.h"
#include "GameplayDebuggerTypes.h"
#include "GameplayDebuggerCategoryReplicator.generated.h"

class AGameplayDebuggerCategoryReplicator;
class APlayerController;
class FGameplayDebuggerCategory;
class FGameplayDebuggerExtension;
class UGameplayDebuggerRenderingComponent;
class UPlayer;

/** Outcome of a name-keyed category input, as the server reports it in ClientCategoryInputAck. */
enum class EGameplayDebuggerInputAck : uint8
{
	/** never sent; the default of an ack not yet filled in */
	Unset,
	Ok,
	UnknownCategory,
	UnknownHandler,
	/** the handler runs on the instigating side only, so the server did nothing */
	LocalHandler,
	/** the tool was off on the server, so nothing ran */
	ToolDisabled,
	/** the handler ran, but the tool went off before the category's packs went out */
	ToolDisabledAfterRun,
	/** the handler ran, but its category was unregistered before its packs went out */
	CategoryRemovedAfterRun,
	/** the server dropped the ack because too many were pending for the client */
	Superseded,
};

/** The server's answer to SendCategoryInputEventByName, held by the local replicator until its requester consumes it. */
struct FGameplayDebuggerCategoryInputAck
{
	uint16 Serial = UE::GameplayDebugger::UnsetInputSerial;
	EGameplayDebuggerInputAck Result = EGameplayDebuggerInputAck::Unset;
	/** DataVersion of each of the category's packs once the server collected the handler's effect; empty unless Result is Ok */
	TArray<int16> PackDataVersions;
};

// Struct used to send the DataPackPackets as RPC`s instead of using the CustomDeltaNetSerializer.
USTRUCT()
struct FGameplayDebuggerDataPackRPCParams
{
	GENERATED_BODY()

	UPROPERTY()
	FName CategoryName;

	UPROPERTY()
	int32 DataPackIdx = 0;

	UPROPERTY()
	FGameplayDebuggerDataPackHeader Header;

	UPROPERTY()
	TArray<uint8> Data;
};

USTRUCT()
struct FGameplayDebuggerCategoryData
{
	GENERATED_BODY()

	UPROPERTY()
	FName CategoryName;

	UPROPERTY()
	TArray<FString> TextLines;

	UPROPERTY()
	TArray<FGameplayDebuggerShape> Shapes;

	// Either replicated using the NetDeltaSerialize or alternatively as regular RPC`s
	UPROPERTY(NotReplicated)
	TArray<FGameplayDebuggerDataPackHeader> DataPacks;

	UPROPERTY()
	bool bIsEnabled = false;
};

USTRUCT()
struct FGameplayDebuggerNetPack
{
	GENERATED_BODY()

	UPROPERTY(NotReplicated)
	TObjectPtr<AGameplayDebuggerCategoryReplicator> Owner;

	FGameplayDebuggerNetPack() : Owner(nullptr) {}

	bool NetDeltaSerialize(FNetDeltaSerializeInfo & DeltaParms);
	void OnCategoriesChanged();

	// When using Iris we cannot use the same appoach as the current NetSerializeDelta as it does polling of data and also modifies data outside of the replicated state during serialization which is not allowed when using iris.
	// Therefore we need explicit methods to populate the state from the owner and to apply it to the owner which can be invoked before and after serialization as needed.
	void PopulateFromOwner();
	void ApplyToOwner();

private:
	UPROPERTY()
	TArray<FGameplayDebuggerCategoryData> SavedData;

	/** Bumped by OnCategoriesChanged; a delta baseline from an earlier value describes packs that no longer exist. */
	uint32 CategoriesSerial = 0;
};

template<>
struct TStructOpsTypeTraits<FGameplayDebuggerNetPack> : public TStructOpsTypeTraitsBase2<FGameplayDebuggerNetPack>
{
	enum
	{
		WithNetDeltaSerializer = true,
	};
};

USTRUCT()
struct FGameplayDebuggerDebugActor
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY()
	TWeakObjectPtr<AActor> Actor;

	UPROPERTY()
	FName ActorName;

	UPROPERTY()
	int16 SyncCounter = 0;
};

USTRUCT()
struct FGameplayDebuggerVisLogSync
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY()
	FString DeviceIDs;
};

DECLARE_MULTICAST_DELEGATE_TwoParams(FNotifyGameplayDebuggerOwnerChange, AGameplayDebuggerCategoryReplicator*, APlayerController* /** Old Owner */);

UCLASS(NotBlueprintable, NotBlueprintType, notplaceable, noteditinlinenew, hidedropdown, Transient, MinimalAPI)
class AGameplayDebuggerCategoryReplicator : public AActor
{
	GENERATED_UCLASS_BODY()

	GAMEPLAYDEBUGGER_API virtual class UNetConnection* GetNetConnection() const override;
	GAMEPLAYDEBUGGER_API virtual bool IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const override;

protected:
	GAMEPLAYDEBUGGER_API virtual void BeginPlay() override;

	GAMEPLAYDEBUGGER_API virtual void OnReplicationStartedForIris(const FOnReplicationStartedParams&) override;

	GAMEPLAYDEBUGGER_API virtual const AActor* GetNetOwner() const override;
	GAMEPLAYDEBUGGER_API virtual UPlayer* GetNetOwningPlayer() override;
	GAMEPLAYDEBUGGER_API virtual UPlayer* GetNetOwningPlayerAnyRole() override;

public:
	GAMEPLAYDEBUGGER_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	GAMEPLAYDEBUGGER_API virtual void TickActor(float DeltaTime, enum ELevelTick TickType, FActorTickFunction& ThisTickFunction) override;
	GAMEPLAYDEBUGGER_API virtual void PostNetReceive() override;

	GAMEPLAYDEBUGGER_API virtual void PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker) override;

	/** [AUTH] set new owner */
	GAMEPLAYDEBUGGER_API void SetReplicatorOwner(APlayerController* InOwnerPC);
	static GAMEPLAYDEBUGGER_API FNotifyGameplayDebuggerOwnerChange NotifyDebuggerOwnerChange;

	/** [ALL] set replicator state */
	GAMEPLAYDEBUGGER_API void SetEnabled(bool bEnable);

	/** [ALL] set category state */
	GAMEPLAYDEBUGGER_API void SetCategoryEnabled(int32 CategoryId, bool bEnable);

	/** [ALL] set actor for debugging */
	GAMEPLAYDEBUGGER_API void SetDebugActor(AActor* Actor, bool bSelectInEditor = false);

	/** [ALL] set view matrix that should be used for culling and picking instead of the associated controller view point */
	GAMEPLAYDEBUGGER_API void SetViewPoint(const FVector& InViewLocation, const FVector& InViewDirection);

	/** Indicates that a view matrix has been set for culling and picking instead of the associated controller view point */
	bool IsViewPointSet() const { return ViewLocation.IsSet() && ViewDirection.IsSet(); }

	/** [ALL] reset view matrix that should be used for culling and picking to revert on the associated controller view point */
	GAMEPLAYDEBUGGER_API void ResetViewPoint();

	/** [ALL] send input event to category */
	GAMEPLAYDEBUGGER_API void SendCategoryInputEvent(int32 CategoryId, int32 HandlerId);

	/** [ALL] send input event to extension */
	GAMEPLAYDEBUGGER_API void SendExtensionInputEvent(int32 ExtensionId, int32 HandlerId);

	/**
	 * [ALL] Sends a category input by category and handler name.
	 * The server answers with ClientCategoryInputAck carrying Serial.
	 * Names resolve on the server's own instance, so the handler indices of both sides need not match.
	 * The ack carries the category's pack versions after the server collected the handler's effect.
	 * It is held until no pack of the category waits for the client's confirmation, checked when the collect ends and as each later tick starts.
	 * A replicator without an owner outside the editor world, or a category that is not authority-enabled, gets no collect.
	 * Its ack then carries the current versions as soon as no pack waits.
	 * This is checked again at every flush, so a later flush may still collect.
	 * The handler runs whether or not the category is enabled, as SendCategoryInputEvent's server side does.
	 * Serial must be unique among the replicator's requests in flight, since ConsumeCategoryInputAck drops every ack carrying it.
	 * UGameplayDebuggerSubsystem counts serials, and drops a held ack carrying a serial before it reuses that serial.
	 */
	GAMEPLAYDEBUGGER_API void SendCategoryInputEventByName(const FName CategoryName, const FName HandlerName, const uint16 Serial);

	/** [LOCAL] acks received and not yet consumed, oldest first */
	TConstArrayView<FGameplayDebuggerCategoryInputAck> GetCategoryInputAcks() const { return CategoryInputAcks; }

	/** [LOCAL] drops every ack carrying Serial, read or not, and is a no-op for an unknown Serial */
	GAMEPLAYDEBUGGER_API void ConsumeCategoryInputAck(const uint16 Serial);

	/** [AUTH] starts data collection */
	GAMEPLAYDEBUGGER_API void CollectCategoryData(bool bForce = false);

	/** get current debug actor */
	AActor* GetDebugActor() const { return DebugActor.Actor.IsStale() ? nullptr : DebugActor.Actor.Get(); }
	
	/** get name of debug actor */
	FName GetDebugActorName() const { return DebugActor.ActorName; }

	/** get sync counter, increased with every change of DebugActor */
	int16 GetDebugActorCounter() const { return DebugActor.SyncCounter; }

	/** get view point information */
	GAMEPLAYDEBUGGER_API bool GetViewPoint(FVector& OutViewLocation, FVector& OutViewDirection) const;

	const FGameplayDebuggerVisLogSync& GetVisLogSyncData() const { return VisLogSync; }

	/** get player controller owning this replicator */
	TObjectPtr<APlayerController> GetReplicationOwner() const { return OwnerPC; }

	/** get replicator state */
	bool IsEnabled() const { return bIsEnabled; }

	/** returns true if this replicator has been created for an editor world */
	bool IsEditorWorldReplicator() const { return bIsEditorWorldReplicator; }

	/** get category state */
	GAMEPLAYDEBUGGER_API bool IsCategoryEnabled(int32 CategoryId) const;

	/** check if debug actor was selected */
	bool HasDebugActor() const { return DebugActor.ActorName != NAME_None; }

	/** get category count */
	int32 GetNumCategories() const { return Categories.Num(); }

	/** get extension count */
	int32 GetNumExtensions() const { return Extensions.Num(); }

	/** get category object */
	TSharedRef<FGameplayDebuggerCategory> GetCategory(int32 CategoryId) const { return Categories[CategoryId]; }

	/** get category object */
	TSharedRef<FGameplayDebuggerExtension> GetExtension(int32 ExtensionId) const { return Extensions[ExtensionId]; }

	/**
	 * @return The index in Categories of the category named CategoryName, or INDEX_NONE.
	 * The id is good only until OnCategoriesChanged rebuilds Categories.
	 * Look the name up again rather than caching it.
	 */
	GAMEPLAYDEBUGGER_API int32 FindCategoryIdByName(FName CategoryName) const;

	/** returns true if object was created for local player (client / standalone) */
	bool IsLocal() const { return bIsLocal; }

#if WITH_EDITOR
	GAMEPLAYDEBUGGER_API void InitForEditor();
#endif // WITH_EDITOR

protected:
	UFUNCTION()
	GAMEPLAYDEBUGGER_API void OnRep_ReplicatedData();


	friend FGameplayDebuggerNetPack;

	UPROPERTY(Replicated)
	TObjectPtr<APlayerController> OwnerPC;

	UPROPERTY(Replicated)
	bool bIsEnabled;

	UPROPERTY(Replicated, ReplicatedUsing=OnRep_ReplicatedData)
	FGameplayDebuggerNetPack ReplicatedData;

	UPROPERTY(Replicated)
	FGameplayDebuggerDebugActor	DebugActor;

	UPROPERTY(Replicated)
	FGameplayDebuggerVisLogSync	VisLogSync;

	/** rendering component needs to attached to some actor, and this is as good as any */
	UPROPERTY()
	TObjectPtr<UGameplayDebuggerRenderingComponent> RenderingComp;

	/** category objects */
	TArray<TSharedRef<FGameplayDebuggerCategory> > Categories;

	/** extension objects */
	TArray<TSharedRef<FGameplayDebuggerExtension> > Extensions;

	TOptional<FVector> ViewLocation;
	TOptional<FVector> ViewDirection;

	uint32 bIsEnabledLocal : 1;
	uint32 bHasAuthority : 1;
	uint32 bIsLocal : 1;
	uint32 bIsEditorWorldReplicator : 1;
	uint32 bSendDataPacksUsingRPC : 1;

	/** notify about changes in known category set */
	GAMEPLAYDEBUGGER_API void OnCategoriesChanged();

	/** notify about changes in known extensions set */
	GAMEPLAYDEBUGGER_API void OnExtensionsChanged();

	/** send notifies to all categories about current tool state */
	GAMEPLAYDEBUGGER_API void NotifyCategoriesToolState(bool bIsActive);

	/** send notifies to all categories about current tool state */
	GAMEPLAYDEBUGGER_API void NotifyExtensionsToolState(bool bIsActive);

	UFUNCTION(Server, Reliable, WithValidation, meta = (CallInEditor = "true"))
	GAMEPLAYDEBUGGER_API void ServerSetEnabled(bool bEnable);

	UFUNCTION(Server, Reliable, WithValidation, meta = (CallInEditor = "true"))
	GAMEPLAYDEBUGGER_API void ServerSetDebugActor(AActor* Actor, bool bSelectInEditor);

	UFUNCTION(Server, Reliable, WithValidation, meta = (CallInEditor = "true"))
	GAMEPLAYDEBUGGER_API void ServerSetViewPoint(const FVector& InViewLocation, const FVector& InViewDirection);

	UFUNCTION(Server, Reliable, WithValidation, meta = (CallInEditor = "true"))
	GAMEPLAYDEBUGGER_API void ServerResetViewPoint();

	UE_DEPRECATED(5.8, "ServerSetCategoryEnabled by CategoryId does not work when server/client mismatch indices, use ServerSetCategoryNameEnabled")
	UFUNCTION(Server, Reliable, WithValidation, meta = (CallInEditor = "true"))
	GAMEPLAYDEBUGGER_API void ServerSetCategoryEnabled(int32 CategoryId, bool bEnable);

	UFUNCTION(Server, Reliable, WithValidation, meta = (CallInEditor = "true"))
	GAMEPLAYDEBUGGER_API void ServerSetCategoryNameEnabled(FName CategoryName, bool bEnable);

	/** helper function for replicating input for category handlers */
	UE_DEPRECATED(5.8, "ServerSendCategoryInputEvent by CategoryId does not work when server/client mismatch indices, use ServerSendCategoryNameInputEvent")
	UFUNCTION(Server, Reliable, WithValidation, meta = (CallInEditor = "true"))
	GAMEPLAYDEBUGGER_API void ServerSendCategoryInputEvent(int32 CategoryId, int32 HandlerId);

	UFUNCTION(Server, Reliable, WithValidation, meta = (CallInEditor = "true"))
	GAMEPLAYDEBUGGER_API void ServerSendCategoryNameInputEvent(FName CategoryName, int32 HandlerId);

	/** Name-keyed category input request from SendCategoryInputEventByName, answered by ClientCategoryInputAck. */
	UFUNCTION(Server, Reliable, WithValidation, meta = (CallInEditor = "true"))
	GAMEPLAYDEBUGGER_API void ServerSendCategoryInputEventByHandlerName(FName CategoryName, FName HandlerName, uint16 Serial);

	/** answer to ServerSendCategoryInputEventByHandlerName, its Result an EGameplayDebuggerInputAck */
	UFUNCTION(Client, Reliable)
	GAMEPLAYDEBUGGER_API void ClientCategoryInputAck(uint16 Serial, uint8 Result, const TArray<int16>& PackDataVersions);

	/** helper function for replicating input for extension handlers */
	UFUNCTION(Server, Reliable, WithValidation, meta = (CallInEditor = "true"))
	GAMEPLAYDEBUGGER_API void ServerSendExtensionInputEvent(int32 ExtensionId, int32 HandlerId);

	/** helper function for optionally sending DataPackPackets as RPC's */
	UFUNCTION(Client, Reliable)
	GAMEPLAYDEBUGGER_API void ClientDataPackPacket(const FGameplayDebuggerDataPackRPCParams& Params);
	
	/** [LOCAL] notify from CategoryData replication */
	GAMEPLAYDEBUGGER_API void OnReceivedDataPackPacket(int32 CategoryId, int32 DataPackId, const FGameplayDebuggerDataPack& DataPacket);

	/** called both from BeginPlay and InitForEditor to setup instance's internal */
	GAMEPLAYDEBUGGER_API void Init();

private:
	/** Sends the next packet of DataPack's payload with its header. */
	GAMEPLAYDEBUGGER_API void SendDataPackPacket(FName CategoryName, int32 DataPackIdx, FGameplayDebuggerDataPack& DataPack);

	/** Sends the header without payload, for a sync counter change on content the client already holds. */
	void SendDataPackHeaderPacket(FName CategoryName, int32 DataPackIdx, FGameplayDebuggerDataPack& DataPack);

	/**
	 * Sends the next packet of DataPack.
	 * With bHeaderOnly, sends the header alone, its offset at the end of the payload.
	 */
	void SendDataPackPacketInternal(FName CategoryName, int32 DataPackIdx, FGameplayDebuggerDataPack& DataPack, bool bHeaderOnly);

	/** [AUTH] collects one category now, regardless of its interval, and requires a valid CategoryId and an authority-enabled category */
	void CollectCategoryDataById(const int32 CategoryId);

	/** [AUTH] one category's collect: pack reset, CollectData, pack replication, then the acks its collect unblocked */
	void CollectOneCategory(const int32 CategoryId, const double GameTime);

	/**
	 * [AUTH] Runs the named handler and queues the ack for Serial.
	 * It then collects the category where IsCollectingCategoryInput holds, and flushes its acks otherwise.
	 * Resolution failures are acked at once.
	 */
	void RunCategoryInputByName(const FName CategoryName, const FName HandlerName, const uint16 Serial);

	/**
	 * [AUTH] Sends the queued acks of CategoryName once no pack awaits confirmation.
	 * An ack whose handler ran while a pack was in flight first gets a collect, so the versions it reports hold the handler's effect.
	 * Where IsCollectingCategoryInput is false at the flush, the category gets no collect and is acked with its current versions.
	 * The ack then reports only that the handler ran.
	 */
	void FlushCategoryInputAcks(const FName CategoryName);

	/** [AUTH] whether an input on the category gets a collect: TickActor's rule (an owner, or the editor-world replicator), authority, enabled */
	bool IsCollectingCategoryInput(const FGameplayDebuggerCategory& CategoryOb) const;

	/** [AUTH] sends Result with PackDataVersions for every queued ack of CategoryName and removes them from the queue */
	void AnswerPendingCategoryInputAcks(const FName CategoryName, const EGameplayDebuggerInputAck Result, const TArray<int16>& PackDataVersions);

	/** [AUTH] FlushCategoryInputAcks for every category with a queued ack, run by the tick before the collect, as packets go out in replication */
	void FlushPendingCategoryInputAcks();

	/** [AUTH] an ack waiting for the category's packs to go out; keyed by name since category indices are rebuilt on registry changes */
	struct FPendingCategoryInputAck
	{
		uint16 Serial = UE::GameplayDebugger::UnsetInputSerial;
		FName CategoryName;
		/**
		 * Set by the first collect after the handler that serialized every pack.
		 * A pack in flight then still carries its pre-handler content.
		 * A category for which IsCollectingCategoryInput is false at the flush is acked without it.
		 */
		bool bCollectedAfterHandler = false;
	};
	TArray<FPendingCategoryInputAck> PendingCategoryInputAcks;

	/** [LOCAL] acks received and not yet consumed */
	TArray<FGameplayDebuggerCategoryInputAck> CategoryInputAcks;
};

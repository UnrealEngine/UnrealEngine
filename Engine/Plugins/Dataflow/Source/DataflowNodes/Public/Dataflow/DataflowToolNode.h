// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowFunctionProperty.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "InteractiveToolChange.h"
#include "UObject/NameTypes.h"
#include "Delegates/IDelegateInstance.h"


#include "DataflowToolNode.generated.h"

#define UE_API DATAFLOWNODES_API

/**
* Represents data for tool node to store when the user press accept or explictly store a snapshot
*
*/
USTRUCT()
struct FDataflowToolNodeSnapshot
{
	GENERATED_BODY()
public:
	explicit FDataflowToolNodeSnapshot(const FDateTime& CreationDate = FDateTime())
		: Date(CreationDate)
	{}

	/** Returns the approximate amount of memory taken by the snapshot in bytes */
	uint64 GetAllocatedSize() const;

	const FDateTime& GetDate() const { return Date; }
	bool IsLocked() const { return bLocked; }
	void SetLocked(bool bInLocked) { bLocked = bInLocked; }

	/** Display name of the snapshot */
	UPROPERTY(EditAnywhere, Category = Snapshots)
	FString Name;

	/** description of the snapshot , not user editable */
	UPROPERTY(VisibleAnywhere, Category = Snapshots)
	FString Description;

	/** collection that stores the data of the snapshot */
	UPROPERTY()
	FManagedArrayCollection Data;

private:
	/** Date time at when the snapshot was created - Read-only */
	UPROPERTY(VisibleAnywhere, Category = Snapshots)
	FDateTime Date;

	/** When true, this snapshot cannot be dropped if the maximum number of snapshot is reached and room needs to be made for a new one */
	UPROPERTY(EditAnywhere, Category = Snapshots)
	bool bLocked = false;
};

/**
* This represent a set of snapshots
*/
USTRUCT()
struct FDataflowToolNodeSnapshotSet
{
	GENERATED_BODY()
public:
	UE_API TConstArrayView<FDataflowToolNodeSnapshot> GetSnapshots() const;
	UE_API const FDataflowToolNodeSnapshot* GetActiveSnapshot() const;
	UE_API bool IsActiveSnapshot(int32 SnapshotIndex) const;

	UE_API FDataflowToolNodeSnapshot& AddSnapshot(bool bNotify = false);
	UE_API void SetActiveSnapshot(int32 ActiveIndex, bool bNotify = false);
	UE_API bool RemoveSnapshot(int32 Index, bool bNotify = false);
	UE_API void ClearSnapshots(bool bNotify = false);
	UE_API int32 FindOldestUnlockedSnapShot();

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnSnapshotSetChanged, FDataflowToolNodeSnapshotSet&);
	FOnSnapshotSetChanged OnSnapshotSetChanged;

private:
	void NotifyChanged();

	UPROPERTY(EditAnywhere, Category = Snapshots)
	int32 ActiveSnapshot = INDEX_NONE;

	UPROPERTY(EditAnywhere, Category = Snapshots, meta = (EditFixedSize, TitleProperty = "{Name} {Date}"))
	TArray<FDataflowToolNodeSnapshot> Snapshots;
};

/**
* Base class for a node that can bring up a tool 
*/
USTRUCT()
struct FDataflowToolNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()

	FDataflowToolNode() = default;

	UE_API FDataflowToolNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
	UE_API virtual ~FDataflowToolNode();

	UE_API static const FName StaticTypeName;
	UE_API static FName StaticType();

	UE_API virtual bool IsA(FName InType) const override;

	/** Copy/paste-time payload for state that has no text serializer (the FManagedArrayCollection inside each snapshot). */
	UE_API virtual void SerializeCopyPasteExtras(FArchive& Ar) override;

public:
	UE_API TConstArrayView<FDataflowToolNodeSnapshot> GetSnapshots(const UE::Dataflow::FContext& Context) const;
	UE_API const FDataflowToolNodeSnapshot* GetActiveSnapshot(const UE::Dataflow::FContext& Context) const;

	static UE_API void ClearSnapshotOverrides(UObject* BoundAsset, const FGuid& NodeGuid);
	static UE_API void AddSnapshotOverrides(UObject* BoundAsset, const FGuid& NodeGuid);
	static UE_API FDataflowToolNodeSnapshotSet* GetSnapshotOverrides(UObject* BoundAsset, const FGuid& NodeGuid);
	static UE_API bool IsSnapshotOverridesSupported(UObject* BoundAsset, const FGuid& NodeGuid);

	/** Invalidate the tool node so downstream evaluation picks up snapshot mutations made via the override property bag. */
	static UE_API void InvalidateNode(UObject* BoundAsset, const FGuid& NodeGuid);

	/** Editor-side accessor for the node-owned (non-override) snapshot set. Returns nullptr if the node cannot be resolved. */
	static UE_API FDataflowToolNodeSnapshotSet* GetNodeOwnedSnapshots(UObject* BoundAsset, const FGuid& NodeGuid);

	UE_API virtual bool HasPropertyOverride(const UE::Dataflow::FContext& Context) const override;

protected:
	UE_API FDataflowToolNodeSnapshot& AddSnapshot(UE::Dataflow::FContext& Context);
	UE_API bool RemoveSnapshot(UE::Dataflow::FContext& Context, int32 Index);
	UE_API int32 FindOldestUnlockedSnapShot();

	class FSnapshotToolChange : public FToolCommandChange
	{
	public:
		UE_API FSnapshotToolChange(FDataflowToolNode& Node, TSharedPtr<UE::Dataflow::FContext> Context);

	protected:
		UE_API virtual FString ToString() const override;
		UE_API virtual void Apply(UObject* Object) override;
		UE_API virtual void Revert(UObject* Object) override;

		UE_API virtual void SwapApplyRevert(UObject* Object, FDataflowToolNode& Node);

	private:
		TWeakPtr<FDataflowToolNode> WeakNode;
		TWeakPtr<UE::Dataflow::FContext> WeakContext;
		FDataflowToolNodeSnapshotSet SavedSnapshots;
		/** Pins the storage identity at record time so undo/redo can re-resolve to the same set
		 *  even if the user toggles the override in between; without this the swap can bleed
		 *  data between override and node-owned storage. */
		bool bWasOverride = false;
	};

private:
	const FDataflowToolNodeSnapshotSet& GetSnapshotSet(const UE::Dataflow::FContext& Context) const;
	FDataflowToolNodeSnapshotSet& GetMutableSnapshotSet(const UE::Dataflow::FContext& Context);

	void RegisterNotifyChanged();
	void UnregisterNotifyChanged();
	FDelegateHandle OnNotifyChangedHandle;
	void OnSnapshotSetChanged(FDataflowToolNodeSnapshotSet& Set);

	UPROPERTY()
	FDataflowToolNodeSnapshotSet Snapshots;
};

#undef UE_API

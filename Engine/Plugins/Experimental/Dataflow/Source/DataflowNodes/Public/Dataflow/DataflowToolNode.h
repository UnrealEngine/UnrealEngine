// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "InteractiveToolChange.h"
#include "UObject/NameTypes.h"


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
	/** Returns the approximate amount of memory taken by the snapshot in bytes */
	uint64 GetAllocatedSize() const;

public:
	/** Display name of the snapshot */
	UPROPERTY(EditAnywhere, Category = Snapshots)
	FString Name;

	UPROPERTY(VisibleAnywhere, Category = Snapshots)
	FDateTime Date = FDateTime::Now();

	/** collection that stores the data of the snapshot */
	UPROPERTY()
	FManagedArrayCollection Data;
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

public:
	UE_API TConstArrayView<FDataflowToolNodeSnapshot> GetSnapshots() const;
	UE_API const FDataflowToolNodeSnapshot* GetLastSnapshot() const;

protected:
	UE_API FDataflowToolNodeSnapshot& AddSnapshot();
	UE_API bool RemoveSnapshot(int32 Index);

	class FSnapshotToolChange : public FToolCommandChange
	{
	public:
		UE_API FSnapshotToolChange(FDataflowToolNode& Node);

	protected:
		UE_API virtual FString ToString() const override;
		UE_API virtual void Apply(UObject* Object) override;
		UE_API virtual void Revert(UObject* Object) override;

		UE_API virtual void SwapApplyRevert(UObject* Object, FDataflowToolNode& Node);

	private:
		TWeakPtr<FDataflowToolNode> WeakNode;
		TArray<FDataflowToolNodeSnapshot> SavedSnapshots;
	};

private:
	UE_API void SwapSnapshots(TArray<FDataflowToolNodeSnapshot>& InOutSnapshots);

	UPROPERTY(EditAnywhere, Category = Snapshots, meta = (EditFixedSize, TitleProperty = "{Name} {Date}"))
	TArray<FDataflowToolNodeSnapshot> Snapshots;
};

#undef UE_API

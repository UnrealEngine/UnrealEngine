// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Rigs/RigHierarchyDefines.h"
#include "Rigs/RigSpawnKey.h"
#include "Templates/TypeHash.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

#include "RigPromise.generated.h"

#define UE_API CONTROLRIG_API

namespace UE::ControlRig::Promises
{
	/** Returns true if a promise covers the element type. A connection point carries its contract through the connection it resolves. */
	[[nodiscard]] inline bool IsPromisableElementType(const ERigElementType InElementType)
	{
		// A promise names exactly one type. Masks such as ERigElementType::All carry more than one bit.
		const uint8 TypeValue = static_cast<uint8>(InElementType);
		if (TypeValue == 0 || (TypeValue & (TypeValue - 1)) != 0)
		{
			return false;
		}

		return
			InElementType != ERigElementType::Connector &&
			InElementType != ERigElementType::Socket;
	}
}

/**
 * The nodes reaching a spawn node, outermost node first, with the spawn node itself last.
 * One node spawning in two places states two node paths, which is what tells the two promises apart.
 */
USTRUCT()
struct FRigPromiseNodePath
{
	GENERATED_BODY()

	FRigPromiseNodePath() = default;

#if WITH_EDITORONLY_DATA
	UE_API explicit FRigPromiseNodePath(TConstArrayView<TWeakObjectPtr<UObject>> InCallstack);

	/** Returns the node which spawns, which is the innermost one. Invalid where the path holds no node. */
	UE_API const FSoftObjectPath& GetSpawnNode() const;

	/** Returns every node the path names, outermost first. */
	TConstArrayView<FSoftObjectPath> GetNodes() const { return Nodes; }

	bool IsEmpty() const { return Nodes.IsEmpty(); }

	bool operator==(const FRigPromiseNodePath& InOther) const
	{
		return Nodes == InOther.Nodes;
	}

	friend uint32 GetTypeHash(const FRigPromiseNodePath& InNodePath)
	{
		return GetArrayHash(InNodePath.Nodes.GetData(), InNodePath.Nodes.Num());
	}
#endif

private:
#if WITH_EDITORONLY_DATA
	/** One soft object path per node, outermost first. The last one is the spawn node. */
	UPROPERTY()
	TArray<FSoftObjectPath> Nodes;
#endif
};

/** Names one spawn of a construction run: the instructions and the nodes which reach it, and whether a run can skip it. */
USTRUCT()
struct FRigPromiseSpawnSite
{
	GENERATED_BODY()

	FRigPromiseSpawnSite() = default;

#if WITH_EDITORONLY_DATA
	FRigPromiseSpawnSite(const FRigSpawnCallPath& InCallPath, const bool bInConditional, const FRigPromiseNodePath& InNodePath)
		: CallPath(InCallPath)
		, bConditional(bInConditional)
		, NodePath(InNodePath)
	{
	}
#endif

	/** Returns the instructions reaching the spawn. They tell the call sites apart where one node runs in more than one place. */
	const FRigSpawnCallPath& GetCallPath() const { return CallPath; }

	/** Returns true where a run can skip the spawn node, because a block upstream of it can be skipped. */
	bool IsConditional() const { return bConditional; }

#if WITH_EDITORONLY_DATA
	/** Returns the nodes reaching the spawn node. A load leaves it empty. */
	const FRigPromiseNodePath& GetNodePath() const { return NodePath; }

	/** Returns the soft object path of the spawn node. */
	const FSoftObjectPath& GetSpawnNode() const { return NodePath.GetSpawnNode(); }
#endif

	/**
	 * Returns true if both name the same spawn site.
	 *
	 * The call path is the identity, since it is what separates two call sites of one spawn node.
	 * bConditional states when a site runs, not which site it is. The node path names those same sites
	 * in graph terms and is transient, so a loaded site holds none. Neither adds to the identity.
	 */
	bool operator==(const FRigPromiseSpawnSite& InOther) const
	{
		return CallPath == InOther.CallPath;
	}

private:
	UPROPERTY()
	FRigSpawnCallPath CallPath;

	UPROPERTY()
	bool bConditional = false;

#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient)
	FRigPromiseNodePath NodePath;
#endif
};

/** Describes an element, or a range of elements, a rig will contain after construction. */
USTRUCT(BlueprintType)
struct FRigPromise
{
	GENERATED_BODY()

	/** The unique id of this promise */
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	FGuid ID;

	/** 
	 * The name of this promise. 
	 * 
	 * Mind, this is not necessarily the element's name, it could be spawned with a procedurally generated name.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	FName Name = NAME_None;

	/** The promised element type, exactly one and never a mask */
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	ERigElementType ElementType = ERigElementType::None;

	/** If this is a range of elements, the min num elements. Mind this does not imply if the promise is tenable. */
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	int32 MinCount = 1;

	/** If this is a range of elements, the max num elements. Unset means no ceiling. */
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	TOptional<int32> MaxCount = 1;

	/** A description of this promise, useful for AI to understand the promised element */
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	FString Description;

	/** The module instance that makes the promise, none when the rig makes it itself. */
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	FName ModuleName = NAME_None;

	/** 
	 * Identifies where in the graph this promise was spawned. 
	 * Only set if the promise is spawned procedurally.
	 */
	UPROPERTY()
	TOptional<FRigPromiseSpawnSite> SpawnSite;

	/** True if the skeleton supplies the elements. */
	UPROPERTY()
	bool bImportedFromSkeleton = false;

	bool operator==(const FRigPromise& InOther) const
	{
		return
			ID == InOther.ID &&
			Name == InOther.Name &&
			ElementType == InOther.ElementType &&
			MinCount == InOther.MinCount &&
			MaxCount == InOther.MaxCount &&
			Description == InOther.Description &&
			ModuleName == InOther.ModuleName &&
			SpawnSite == InOther.SpawnSite &&
			bImportedFromSkeleton == InOther.bImportedFromSkeleton;
	}
};

#undef UE_API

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

class URigHierarchy;

namespace UE::ControlRig::Promises
{
	/** Returns true if the element type can be promised. */
	[[nodiscard]] inline bool IsPromisableElementType(const ERigElementType InElementType)
	{
		// A promise covers exactly one type. Exclude masks such as ERigElementType::All.
		const uint8 TypeValue = static_cast<uint8>(InElementType);
		if (TypeValue == 0 || (TypeValue & (TypeValue - 1)) != 0)
		{
			return false;
		}

		// A connector is what narrows a promise rather than content a rig produces. 
		return
			InElementType != ERigElementType::Connector &&
			InElementType != ERigElementType::Curve &&
			InElementType != ERigElementType::Physics &&
			InElementType != ERigElementType::Reference;
	}

	/** Returns the metadata name a static element's promise ID is stored under */
	[[nodiscard]] inline FName GetPromiseIDMetadataName()
	{
		static const FName PromiseIDMetadataName = "UE_PromiseID";
		return PromiseIDMetadataName;
	}

	/** Returns the promise ID stored on a static element, invalid if the element has no promise ID yet. */
	[[nodiscard]] UE_API FGuid FindStaticElementPromiseID(
		const URigHierarchy& InHierarchy,
		const FRigElementKey& InElementKey);
}

/**
 * The nodes reaching a spawn node, outermost node first, with the spawn node itself last.
 * One node spawning in two places yields two node paths, which is what separates the two promises.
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

	/** Returns every node the path holds, outermost first. */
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

/** One spawn of a construction run: the instructions and the nodes which reach it. */
USTRUCT()
struct FRigPromiseSpawnSite
{
	GENERATED_BODY()

	FRigPromiseSpawnSite() = default;

#if WITH_EDITORONLY_DATA
	FRigPromiseSpawnSite(
		const FRigSpawnCallPath& InCallPath,
		const bool bInConditional,
		const FRigPromiseNodePath& InNodePath)
		: CallPath(InCallPath)
		, bConditional(bInConditional)
		, NodePath(InNodePath)
	{
	}
#endif

	/** Returns the instructions reaching the spawn. They separate the call sites where one node runs in more than one place. */
	const FRigSpawnCallPath& GetCallPath() const { return CallPath; }

	/** Returns true where a run can skip the spawn node, because a block upstream of it can be skipped. */
	bool IsConditional() const { return bConditional; }

#if WITH_EDITORONLY_DATA
	/** Returns the nodes reaching the spawn node. */
	const FRigPromiseNodePath& GetNodePath() const { return NodePath; }

	/** Returns the soft object path of the spawn node. */
	const FSoftObjectPath& GetSpawnNode() const { return NodePath.GetSpawnNode(); }
#endif

	/** Returns true if both hold the same spawn site state. */
	bool operator==(const FRigPromiseSpawnSite& InOther) const
	{
		const bool bSameCall = CallPath == InOther.CallPath && bConditional == InOther.bConditional;

#if WITH_EDITORONLY_DATA
		return bSameCall && NodePath == InOther.NodePath;
#else
		return bSameCall;
#endif
	}

private:
	UPROPERTY()
	FRigSpawnCallPath CallPath;

	UPROPERTY()
	bool bConditional = false;

#if WITH_EDITORONLY_DATA
	/** The nodes reaching the spawn. Serialized, so a derived promise still matches a stored one after a load. */
	UPROPERTY()
	FRigPromiseNodePath NodePath;
#endif
};

/** References a promise by its module instance and its promise ID. */
USTRUCT(BlueprintType)
struct FRigPromiseKey
{
	GENERATED_BODY()

	FRigPromiseKey() = default;

	FRigPromiseKey(const FName InModuleName, const FGuid& InID)
		: ModuleName(InModuleName)
		, ID(InID)
	{
	}

	/** The module instance which promised it. None where the rig promised for itself. */
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	FName ModuleName = NAME_None;

	/** The ID of the promise. Mind two instances of one module use the same promise ID. */
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	FGuid ID;

	bool operator==(const FRigPromiseKey& InOther) const
	{
		return ModuleName == InOther.ModuleName && ID == InOther.ID;
	}

	friend uint32 GetTypeHash(const FRigPromiseKey& InKey)
	{
		return HashCombine(GetTypeHash(InKey.ModuleName), GetTypeHash(InKey.ID));
	}
};

/** Describes an element or a range of elements a rig will contain after construction. */
USTRUCT(BlueprintType)
struct FRigPromise
{
	GENERATED_BODY()
		
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	FRigPromiseKey Key;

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

	/** If this is a range of elements, the min num elements. Zero makes the promise conditional. */
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	int32 MinCount = 1;

	/** If this is a range of elements, the max num elements. Unset means no ceiling. */
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	TOptional<int32> MaxCount = 1;

	/** A description of this promise, useful for AI to understand the promised element */
	UPROPERTY(BlueprintReadOnly, Category = "Control Rig|Promises")
	FString Description;

	/**
	 * Identifies where in the graph this promise was spawned.
	 * Only set if the promise is spawned procedurally.
	 */
	UPROPERTY()
	TOptional<FRigPromiseSpawnSite> SpawnSite;

	/** True where an import skeleton node spawns the elements, so the bound mesh supplies how many. */
	UPROPERTY()
	bool bWithImportSkeletonNode = false;

	/** Returns true when byte code derivation found that the promised elements are not always spawned */
	bool IsConditional() const
	{
		return (SpawnSite.IsSet() && SpawnSite->IsConditional()) || MinCount == 0;
	}

	bool operator==(const FRigPromise& InOther) const
	{
		return
			Key == InOther.Key &&
			Name == InOther.Name &&
			ElementType == InOther.ElementType &&
			MinCount == InOther.MinCount &&
			MaxCount == InOther.MaxCount &&
			Description == InOther.Description &&
			SpawnSite == InOther.SpawnSite &&
			bWithImportSkeletonNode == InOther.bWithImportSkeletonNode;
	}
};

#undef UE_API

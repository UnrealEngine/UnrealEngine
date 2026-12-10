// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Math/MathFwd.h"

#include "InterchangeLODMeshData.generated.h"

/**
* This helper struct is placed here, so that we can implement support for it in AttributeStorage.h
*/
USTRUCT(BlueprintType)
struct FInterchangeLODMeshData
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | LOD | MeshData")
	FString MeshUid;

	/*
	* Node this contribution came from. Which node supplies it depends on the stage: an entry written for a
	* translated LOD container carries the scene node that placed that LOD, while an entry written for a factory's
	* LOD data carries the node the contribution was resolved against - that same scene node, or the mesh node
	* itself where nothing instances it.
	*
	* Empty where neither is available: the children of an FBX LOD group are folded in without a node of their own,
	* as is anything stored before LODMeshDataHasContributingNodeUid. Unlike SceneNodeName, which is a display
	* label, this identifies the entry: a factory combining several meshes into one asset tells their contributions
	* apart by it, and it is the only way to reach the material overrides of an entry that the node placing the
	* whole container does not carry. A consumer reads empty as no node to offer and falls back, never as a uid
	* that failed to resolve.
	*
	* Identity rather than address: node uids are unique, so one of them is enough wherever a node named this
	* contribution, but where none can the uid carries a suffix that separates them - contributions through an ISM
	* component are all processed against the one node parenting it, which answers for neither the component nor the
	* instance. Nothing resolves this back to a node, and nothing should.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | LOD | MeshData")
	FString ContributingNodeUid;

	/*
	* Used for Rigid to RiggedMesh conversions to identify the bone targeting given Mesh.
	* Also used for Rigid mesh instanced in a Skeleton to identify the bone targeting the given Mesh.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | LOD | MeshData")
	FString SceneNodeName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | LOD | MeshData")
	FTransform Transform;

	/*
	* Specifically and only used for re-skinning meshes to T0.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | LOD | MeshData")
	FTransform GeometricTransform;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | LOD | MeshData")
	FTransform PivotTransform;

	FInterchangeLODMeshData()
	{
	}

	FInterchangeLODMeshData(
		const FString& InMeshUid)
		: MeshUid(InMeshUid)
	{
	}

	FInterchangeLODMeshData(
		const FString& InMeshUid,
		const FTransform& InTransform)
		: MeshUid(InMeshUid)
		, Transform(InTransform)
	{
	}

	FInterchangeLODMeshData(
		const FString& InMeshUid, const FString& InSceneNodeName,
		const FTransform& InTransform, const FTransform& InGeometricTransform,
		const FTransform& InPivotTransform = FTransform::Identity,
		const FString& InContributingNodeUid = FString())
		: MeshUid(InMeshUid)
		, ContributingNodeUid(InContributingNodeUid)
		, SceneNodeName(InSceneNodeName)
		, Transform(InTransform)
		, GeometricTransform(InGeometricTransform)
		, PivotTransform(InPivotTransform)
	{
	}

	FString ToString() const
	{
		return FString::Printf(TEXT("MeshUID=%s SceneNodeName=%s Transform=%s GeometricTransform=%s PivotTransform=%s ContributingNodeUid=%s"),
			*MeshUid, *SceneNodeName, *Transform.ToString(), *GeometricTransform.ToString(), *PivotTransform.ToString(), *ContributingNodeUid);
	}

	/*
	* 3 FString, 3 FTransform.
	*
	* AttributeStorage packs this struct positionally. A read picks the stride from the FInterchangeCustomVersion the
	* allocation carries, not from this count - see GetLODMeshDataAttributeCount - because a count cannot identify a
	* layout on its own, 20 allocations being 5 elements at stride 4 or 4 at stride 5. A write always uses this
	* count, upgrading an older allocation in place. The storage order is therefore append-only and does NOT follow
	* the declaration order above: ContributingNodeUid is stored last, at index 5, even though it is declared
	* second. Add future
	* fields at the end of the storage order and add a matching FInterchangeCustomVersion entry, or reading
	* previously saved containers breaks.
	*/
	static constexpr int32 NumberOfAttributes() { return 6; };
};
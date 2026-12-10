// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "MeshBuilder.h"

#define UE_API MESHBUILDER_API

DECLARE_LOG_CATEGORY_EXTERN(LogSkeletalMeshBuilder, Log, All);

class UStaticMesh;
class FStaticMeshRenderData;
class FStaticMeshLODGroup;
class USkeletalMesh;
class FSkeletalMeshRenderData;
class ITargetPlatform;

class FSkeletalMeshBuilder : public FMeshBuilder
{
public:
	UE_API FSkeletalMeshBuilder();

	//No support for static mesh build in this class
	virtual bool Build(FStaticMeshRenderData& OutRenderData, const struct FStaticMeshBuildParameters& BuildParameters) override
	{
		bool No_Support_For_StaticMesh_Build_In_FSkeletalMeshBuilder_Class = false;
		check(No_Support_For_StaticMesh_Build_In_FSkeletalMeshBuilder_Class);
		return false;
	}

	virtual bool BuildMeshVertexPositions(
		UStaticMesh* StaticMesh,
		TArray<uint32>& Indices,
		TArray<FVector3f>& Vertices,
		FStaticMeshSectionArray& Sections) override
	{
		bool No_Support_For_StaticMesh_Build_In_FSkeletalMeshBuilder_Class = false;
		check(No_Support_For_StaticMesh_Build_In_FSkeletalMeshBuilder_Class);
		return false;
	}
	
	UE_API virtual bool Build(FSkeletalMeshRenderData& OutRenderData, const struct FSkeletalMeshBuildParameters& SkeletalMeshBuildParameters) override;

	/**
	 * Builds the LOD models of every LOD of a mesh that builds its render mesh directly from its mesh descriptions, along with the
	 * Nanite data of LOD 0. LODs that are reduced, whether in place or from another LOD, are reduced as mesh descriptions.
	 * LODs that do not depend on each other are built in parallel.
	 * @return false if Nanite or any of the LODs could not be built. A LOD that could not be built keeps its previous LOD model.
	 */
	UE_API bool BuildLODs(FSkeletalMeshRenderData& OutRenderData, USkeletalMesh* SkeletalMesh, const ITargetPlatform* TargetPlatform);

	virtual ~FSkeletalMeshBuilder() = default;

private:

};

#undef UE_API

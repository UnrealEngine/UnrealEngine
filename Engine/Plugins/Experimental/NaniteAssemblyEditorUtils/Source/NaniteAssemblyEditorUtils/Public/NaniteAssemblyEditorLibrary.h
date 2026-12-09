// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/NaniteAssemblyData.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "NaniteAssemblyEditorLibrary.generated.h"

class USkeletalMesh;
class UStaticMesh;

/**
 * Blueprint methods for Nanite Assembly creation/inspection
 */
UCLASS(MinimalAPI)
class UNaniteAssemblyEditorLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Returns the assembly data of the specified Static Mesh, or empty data if the mesh is not a Nanite Assembly. */
	UFUNCTION(BlueprintCallable, Category = "Nanite Assembly")
	static NANITEASSEMBLYEDITORUTILS_API FNaniteAssemblyData GetStaticMeshAssemblyData(const UStaticMesh* Mesh);

	/** Returns the assembly data of the specified Skeletal Mesh, or empty data if the mesh is not a Nanite Assembly. */
	UFUNCTION(BlueprintCallable, Category = "Nanite Assembly")
	static NANITEASSEMBLYEDITORUTILS_API FNaniteAssemblyData GetSkeletalMeshAssemblyData(const USkeletalMesh* Mesh);

	/** Returns whether the specified Static Mesh or Skeletal Mesh is a Nanite Assembly. */
	UFUNCTION(BlueprintCallable, Category = "Nanite Assembly")
	static NANITEASSEMBLYEDITORUTILS_API bool IsNaniteAssembly(const UObject* Mesh);

	/** Returns the transform of the specified assembly node or identity if the index is out of range. */
	UFUNCTION(BlueprintCallable, Category = "Nanite Assembly")
	static NANITEASSEMBLYEDITORUTILS_API FTransform GetAssemblyNodeTransform(const FNaniteAssemblyData& AssemblyData, int32 NodeIndex);
};

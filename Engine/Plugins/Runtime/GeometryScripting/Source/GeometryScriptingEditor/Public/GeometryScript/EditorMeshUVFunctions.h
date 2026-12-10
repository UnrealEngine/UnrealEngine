// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "EditorMeshUVFunctions.generated.h"

#define UE_API GEOMETRYSCRIPTINGEDITOR_API

class UDynamicMesh;


USTRUCT(BlueprintType)
struct FGeometryScriptUVAtlasOptions
{
	GENERATED_BODY()
public:
	/** Maximum amount of stretch, from none to unbounded. If zero stretch is specified, each triangle will likely be its own UV island. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Options, meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float Stretch = 0.11f;

	/** Hint at the number of UV islands. The default of 0 means it is determined automatically. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Options, meta = (UIMin = "0", UIMax = "100", ClampMin = "0", ClampMax = "10000"))
	int NumCharts = 0;

	/** Expected resolution of the output textures; this controls spacing left between UV islands to avoid interpolation artifacts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Options, meta = (UIMin = "64", UIMax = "2048", ClampMin = "2", ClampMax = "4096"))
	int TextureResolution = 1024;

	/** Texel spacing left between UV islands, at the given Texture Resolution. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Options, meta = (UIMin = "0", UIMax = "8", ClampMin = "0"))
	float Gutter = 2.5f;

	/** Constrain UV island boundaries to the PolyGroup boundaries of the given Group Layer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Options)
	bool bRespectInputGroups = false;

	/** PolyGroup layer used when Respect Input Groups is enabled. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Options)
	FGeometryScriptGroupLayer GroupLayer;

	/** Lay out the resulting UV islands on UDIM tiles by PolyGroup. Only used when Respect Input Groups is enabled. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Options)
	bool bLayoutUDIMPerPolygroup = false;
};


UCLASS(MinimalAPI, meta = (ScriptName = "GeometryScript_EditorMeshUVs"))
class UGeometryScriptLibrary_EditorMeshUVFunctions : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:

	/**
	 * Computes new UVs for the specified UV Channel using the UVAtlas method, and packs the resulting islands based on the Texture Resolution and Gutter options. 
	 * UVAtlas is only available on platforms that provide the ProxyLOD plugin (currently Win64 editor); elsewhere an error is appended and the mesh is unchanged.
	 */
	UFUNCTION(BlueprintCallable, Category = "GeometryScript|UVs", meta = (ScriptMethod, HidePin = "Debug"))
	static UE_API UPARAM(DisplayName = "Target Mesh") UDynamicMesh*
	AutoGenerateUVAtlasMeshUVs(
		UDynamicMesh* TargetMesh,
		UPARAM(DisplayName = "UV Channel") int UVSetIndex,
		FGeometryScriptUVAtlasOptions Options,
		UGeometryScriptDebug* Debug = nullptr);
};

#undef UE_API

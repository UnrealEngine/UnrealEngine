// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "MaterialPropertyEx.h"
#include "PixelFormat.h"
#include "SceneTypes.h"

class UTextureRenderTarget2D;
class UMaterialOptions;
class UMaterialInterface;

class FExportMaterialProxy;
class FTextureRenderTargetResource;

/**
 * Resolves the source UMaterialInterface to invalidate from an arbitrary modified object (e.g. an editor-only
 * material instance wrapper). Bound by the editor so MaterialBaking needn't depend on UnrealEd.
 */
DECLARE_DELEGATE_RetVal_OneParam(UMaterialInterface*, FMaterialBakingResolveSourceMaterialDelegate, UObject*);
MATERIALBAKING_API FMaterialBakingResolveSourceMaterialDelegate& GetMaterialBakingResolveSourceMaterialDelegate();

class SWindow;

/**
 * Returns the window to parent MaterialBaking's modal options dialog to. Bound by the editor (MainFrame) so
 * MaterialBaking needn't depend on UnrealEd/MainFrame.
 */
DECLARE_DELEGATE_RetVal(TSharedPtr<SWindow>, FMaterialBakingGetParentWindowDelegate);
MATERIALBAKING_API FMaterialBakingGetParentWindowDelegate& GetMaterialBakingGetParentWindowDelegate();

struct FMaterialData; 
struct FMaterialDataEx;
struct FMeshData;
struct FBakeOutput;
struct FBakeOutputEx;

/**
 * Uses the GPU to bake material outputs and reads them back into arrays of pixels
 */
class IMaterialBakingModule : public IModuleInterface
{
public:
	/** Returns the largest accepted width or height of a material-property bake, in texels. */
	static MATERIALBAKING_API int32 GetMaxBakeTextureSize();

	/** Returns whether a material property can be baked. */
	static MATERIALBAKING_API bool IsPropertySupported(const FMaterialPropertyEx& Property);

	/** Bakes out material properties according to MaterialSettings using MeshSettings and stores the output in Output */
	virtual void BakeMaterials(const TArray<FMaterialData*>& MaterialSettings, const TArray<FMeshData*>& MeshSettings, TArray<FBakeOutput>& Output) = 0;

	/** Bakes out material properties according to extended MaterialSettings using MeshSettings and stores the output in Output */
	virtual void BakeMaterials(const TArray<FMaterialDataEx*>& MaterialSettings, const TArray<FMeshData*>& MeshSettings, TArray<FBakeOutputEx>& Output) = 0;

	/** Bakes out material properties according to MaterialSettings using MeshSettings and stores the output in Output */
	virtual void BakeMaterials(const TArray<FMaterialData*>& MaterialSettings, const TArray<FMeshData*>& MeshSettings, FBakeOutput& Output) = 0;

	/** Bakes out material properties according to extended MaterialSettings using MeshSettings and stores the output in Output */
	virtual void BakeMaterials(const TArray<FMaterialDataEx*>& MaterialSettings, const TArray<FMeshData*>& MeshSettings, FBakeOutputEx& Output) = 0;

	/** Promps a slate window to allow the user to populate specific material baking settings used while baking out materials */
	virtual  bool SetupMaterialBakeSettings(TArray<TWeakObjectPtr<UObject>>& OptionObjects, int32 NumLODs) = 0;

	/** 
	 * If bHDR is true, emissive color will additionally be output as raw HDR.
	 * 
	 * "Raw" in this context means not processed for border smearing or shrinking.
	 * 
	 * This global setting can be overridden on a request by adding an Emissive entry to PerPropertyOutputMode.
	 */
	virtual void SetEmissiveHDR(bool bHDR) = 0;

	/**
	 * Selects the linear bake mode for requests that specify EMaterialBakeLinearMode::Default.
	 * 
	 * Setting false preserves the historical behavior, where outputs such as Roughness, Metallic, 
	 * Specular and Ambient Occlusion incorrectly used sRGB space.
	 * 
	 * Setting true puts these outputs correctly in linear space.
	 */
	virtual void SetLinearBake(bool bCorrectLinear) = 0;

	/** Returns true if the SDR bake output of this property would be linear under the current settings. */
	virtual bool IsLinearBake(FMaterialPropertyEx Property) = 0;

	/** Obtain a CRC than can help trigger a rebake if code/global settings impacting the bake result change */
	virtual uint32 GetCRC() const = 0;

	/**
	 * Release cached resources without requiring garbage collection. 
	 * 
	 * Call on the game thread after baking has completed. The next bake recreates released resources.
	 */
	virtual void ReleaseResources() 
	{
	}
};

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "LandscapeComponent.h"
#include "UObject/ObjectMacros.h"
#include "LandscapeProxy.h"
#include "LandscapeBlueprintBrushBase.h"
#include "LandscapeEditTypes.h"


#include "Delegates/DelegateCombinations.h"
#include "Templates/SubclassOf.h"
#include "Algo/Transform.h"
#include "LandscapeLayerInfoObject.h"

#include "Landscape.generated.h"


// ----------------------------------------------------------------------------------
// Forward declarations

class FTextureRenderTargetResource;
class ULandscapeComponent;
class ILandscapeEdModeInterface;
class SNotificationItem;
class UStreamableRenderAsset;
class UTextureRenderTarget;
class ULandscapeEditLayerBase;
class FMaterialResource;
struct FLandscapeEditLayerComponentReadbackResult;
struct FLandscapeNotification;
struct FTextureToComponentHelper;
struct FUpdateLayersContentContext;
struct FEditLayersHeightmapMergeParams;
struct FEditLayersWeightmapMergeParams;
struct FOnLandscapeEditLayerDataChangedParams;
enum class ELandscapeNotificationType;

namespace EditLayersHeightmapLocalMerge_RenderThread
{
	struct FMergeInfo;
}

namespace EditLayersWeightmapLocalMerge_RenderThread
{
	struct FMergeInfo;
}

namespace UE::Landscape::EditLayers
{
	struct FMergeRenderParams;
}

#if WITH_EDITOR
extern LANDSCAPE_API TAutoConsoleVariable<int32> CVarLandscapeSplineFalloffModulation;
#endif

UENUM()
enum class ERTDrawingType : uint8
{
	RTAtlas,
	RTAtlasToNonAtlas,
	RTNonAtlasToAtlas,
	RTNonAtlas,
	RTMips
};

UENUM()
enum class EHeightmapRTType : uint8
{
	HeightmapRT_CombinedAtlas,
	HeightmapRT_CombinedNonAtlas,
	HeightmapRT_Scratch1,
	HeightmapRT_Scratch2,
	HeightmapRT_Scratch3,
	// Mips RT
	HeightmapRT_Mip1,
	HeightmapRT_Mip2,
	HeightmapRT_Mip3,
	HeightmapRT_Mip4,
	HeightmapRT_Mip5,
	HeightmapRT_Mip6,
	HeightmapRT_Mip7,
	HeightmapRT_Count
};

UENUM()
enum class EWeightmapRTType : uint8
{
	WeightmapRT_Scratch_RGBA,
	WeightmapRT_Scratch1,
	WeightmapRT_Scratch2,
	WeightmapRT_Scratch3,

	// Mips RT
	WeightmapRT_Mip0,
	WeightmapRT_Mip1,
	WeightmapRT_Mip2,
	WeightmapRT_Mip3,
	WeightmapRT_Mip4,
	WeightmapRT_Mip5,
	WeightmapRT_Mip6,
	WeightmapRT_Mip7,
	
	WeightmapRT_Count
};

#if WITH_EDITOR
enum ELandscapeLayerUpdateMode : uint32;
#endif

USTRUCT()
struct FLandscapeLayerBrush
#if CPP && WITH_EDITOR // UHT doesn't support inheriting from namespaced class
	: public UE::Landscape::EditLayers::IEditLayerRendererProvider
#endif // CPP && WITH_EDITOR
{
	GENERATED_USTRUCT_BODY()

	FLandscapeLayerBrush() = default;

	FLandscapeLayerBrush(ALandscapeBlueprintBrushBase* InBlueprintBrush)
#if WITH_EDITORONLY_DATA
		: BlueprintBrush(InBlueprintBrush)
#endif // WITH_EDITORONLY_DATA
	{}

	virtual ~FLandscapeLayerBrush() = default;

#if WITH_EDITOR
	LANDSCAPE_API ALandscapeBlueprintBrushBase* GetBrush() const;
	bool AffectsHeightmap() const;
	bool AffectsWeightmapLayer(const FName& InWeightmapLayerName) const;
	bool AffectsVisibilityLayer() const;
	void SetOwner(ALandscape* InOwner);

	//~ Begin UE::Landscape::EditLayers::IEditLayerRendererProvider implementation
	LANDSCAPE_API virtual TArray<UE::Landscape::EditLayers::FEditLayerRendererState> GetEditLayerRendererStates(const UE::Landscape::EditLayers::FMergeContext* InMergeContext) override;
	//~ End UE::Landscape::EditLayers::IEditLayerRendererProvider implementation
#endif // WITH_EDITOR

private:

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TObjectPtr<ALandscapeBlueprintBrushBase> BlueprintBrush;
#endif // WITH_EDITORONLY_DATA
};

// TODO [jonathan.bard] : deprecate this
UENUM()
enum ELandscapeBlendMode : int
{
	LSBM_AdditiveBlend,
	LSBM_AlphaBlend,
	LSBM_MAX,
};

USTRUCT()
struct FLandscapeLayer
#if CPP && WITH_EDITOR // UHT doesn't support inheriting from namespaced class
	: public UE::Landscape::EditLayers::IEditLayerRendererProvider
#endif // CPP && WITH_EDITOR
{
	GENERATED_USTRUCT_BODY()

	FLandscapeLayer()
	{}

	virtual ~FLandscapeLayer() = default;

#if WITH_EDITOR
	//~ Begin UE::Landscape::EditLayers::IEditLayerRendererProvider implementation
	LANDSCAPE_API virtual TArray<UE::Landscape::EditLayers::FEditLayerRendererState> GetEditLayerRendererStates(const UE::Landscape::EditLayers::FMergeContext* InMergeContext) override;
	//~ End UE::Landscape::EditLayers::IEditLayerRendererProvider implementation
#endif // WITH_EDITOR
public:
	UPROPERTY(meta = (IgnoreForMemberInitializationTest))
	FGuid Guid_DEPRECATED = FGuid::NewGuid();

	UPROPERTY()
	FName Name_DEPRECATED = NAME_None;

	UPROPERTY(Transient)
	bool bVisible_DEPRECATED = true;

	UPROPERTY()
	bool bLocked_DEPRECATED = false;

	UPROPERTY()
	float HeightmapAlpha_DEPRECATED = 1.0f;

	UPROPERTY()
	float WeightmapAlpha_DEPRECATED = 1.0f;

	UPROPERTY()
	TEnumAsByte<enum ELandscapeBlendMode> BlendMode_DEPRECATED = ELandscapeBlendMode::LSBM_AdditiveBlend;

	UPROPERTY()
	TArray<FLandscapeLayerBrush> Brushes;

	UPROPERTY()
	TMap<TObjectPtr<ULandscapeLayerInfoObject>, bool> WeightmapLayerAllocationBlend_DEPRECATED; // True -> Substractive, False -> Additive

	UPROPERTY(Instanced)
	TObjectPtr<ULandscapeEditLayerBase> EditLayer;
};

// TODO [jonathan.bard] : When global merge is a thing of the past, we should pass FOnRenderBatchTargetGroupDoneParams here, or extract some of its higher-level information, because there
//  is a lot more useful information accessible in there (components being rendered, target layers, validity render targets, etc.)
struct FOnLandscapeEditLayersMergedParams
{
	FOnLandscapeEditLayersMergedParams(UTextureRenderTarget* InRenderTarget, const FIntPoint& InRenderAreaResolution, bool bInIsHeightmapMerge)
		: RenderTarget(InRenderTarget)
		, RenderAreaResolution(InRenderAreaResolution)
		, bIsHeightmapMerge(bInIsHeightmapMerge)
	{}

	/**
	* Render target of the section of landscape that was rendered (important note: the render target's resolution can be larger than the actual landscape resolution, so RenderAreaResolution must be used.
	* In the case of weightmaps, the render target will actually be a UTextureRenderTarget2DArray
	*/
	UTextureRenderTarget* RenderTarget = nullptr;

	/** Actual resolution of this render : render targets are usually sized larger than the effective resolution at this point, so this needs to be used instead.
	 *  Note : it's the true resolution of the landscape : at this point, there are no duplicate vertices in the render target. */
	FIntPoint RenderAreaResolution = FIntPoint(ForceInit);

	bool bIsHeightmapMerge = false;
};

struct FLandscapeEditLayerRenderCommonParams
{
	// Region to render, in Landscape coordinates
	FIntRect Bounds;

	// Which edit layers to include.  Order matches ALandscape::GetEditLayers().
	TBitArray<> ActiveEditLayers;

	bool bRenderBrushes = true;
};

// Parameters to describe a subset of a landscape heightmap to render.  Can select a subset of edit layers and a subregion of the landscape coordinates.
struct FLandscapeEditLayerRenderHeightParams : public FLandscapeEditLayerRenderCommonParams
{
	// Provide either a cpu buffer or render target to receive the data.  Buffer should be allocated large enough to receive the samples in Bounds.
	TArrayView<uint16> CpuResult;
	UTextureRenderTarget2D* RTResult = nullptr;
};

// Parameters to describe a subset of a landscape weightmaps to render.  Can select a subset of edit layers and a subregion of the landscape coordinates, for a list of weightmaps.
struct FLandscapeEditLayerRenderWeightParams : public FLandscapeEditLayerRenderCommonParams
{
	TArrayView<FName> WeightmapNames;

	// Provide either a cpu buffer or render target to receive the data.  Buffer should be allocated large enough to receive the samples in Bounds.
	TArrayView<uint8> CpuResult;
	UTextureRenderTarget2D* RTResult = nullptr;
};

UCLASS(MinimalAPI, showcategories=(Display, Movement, Collision, Lighting, LOD, Input), hidecategories=(Mobility))
class ALandscape : public ALandscapeProxy
#if CPP && WITH_EDITOR // UHT doesn't support inheriting from namespaced class
	, public UE::Landscape::EditLayers::IEditLayerRendererProvider
#endif // CPP && WITH_EDITOR
{
	GENERATED_BODY()

	friend class FLandscapeConfigHelper; // For copying/manipulating internal data

public:
	ALandscape(const FObjectInitializer& ObjectInitializer);

	//~ Begin ALandscapeProxy Interface
	LANDSCAPE_API virtual ALandscape* GetLandscapeActor() override;
	LANDSCAPE_API virtual const ALandscape* GetLandscapeActor() const override;
	//~ End ALandscapeProxy Interface

#if WITH_EDITOR
	static LANDSCAPE_API FName AffectsLandscapeActorDescProperty;

	LANDSCAPE_API bool HasAllComponent(); // determine all component is in this actor
	
	// Include Components with overlapped vertices
	// X2/Y2 Coordinates are "inclusive" max values
	LANDSCAPE_API static void CalcComponentIndicesOverlap(const int32 X1, const int32 Y1, const int32 X2, const int32 Y2, const int32 ComponentSizeQuads, 
		int32& ComponentIndexX1, int32& ComponentIndexY1, int32& ComponentIndexX2, int32& ComponentIndexY2);

	// Exclude Components with overlapped vertices
	// X2/Y2 Coordinates are "inclusive" max values
	LANDSCAPE_API static void CalcComponentIndicesNoOverlap(const int32 X1, const int32 Y1, const int32 X2, const int32 Y2, const int32 ComponentSizeQuads,
		int32& ComponentIndexX1, int32& ComponentIndexY1, int32& ComponentIndexX2, int32& ComponentIndexY2);

	LANDSCAPE_API static void SplitHeightmap(ULandscapeComponent* Comp, ALandscapeProxy* TargetProxy = nullptr, class FMaterialUpdateContext* InOutUpdateContext = nullptr, TArray<class FComponentRecreateRenderStateContext>* InOutRecreateRenderStateContext = nullptr, bool InReregisterComponent = true);
	
	//~ Begin APartitionActor Interface
	virtual bool IsPartitionActorNameAffectedByDataLayers() const override { return false; }
	//~ End APartitionActor Interface

	//~ Begin UObject Interface.
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditMove(bool bFinished) override;
	virtual void PostEditUndo() override;
	virtual void UnregisterAllComponents(bool bForReregister = false) override;
	virtual void PostRegisterAllComponents() override;
	virtual void PostActorCreated() override;
	virtual bool ShouldImport(FStringView ActorPropString, bool IsMovingLevel) override;
	virtual void PostEditImport() override;
	virtual void PostDuplicate(bool bDuplicateForPIE) override;
	virtual bool CanDeleteSelectedActor(FText& OutReason) const override;
	virtual bool CanChangeIsSpatiallyLoadedFlag() const override { return false; }
#endif // WITH_EDITOR

	virtual void PostLoad() override;
	//~ End UObject Interface

	/** Computes & returns bounds containing all currently loaded landscape proxies (if any) or this landscape's bounds otherwise */
	UFUNCTION(meta = (PythonCallable))
	LANDSCAPE_API FBox GetLoadedBounds() const;

	LANDSCAPE_API bool IsUpToDate() const;
	LANDSCAPE_API void TickLayers(float DeltaTime);

	LANDSCAPE_API void SetLODGroupKey(uint32 InLODGroupKey);
	LANDSCAPE_API uint32 GetLODGroupKey();

	UE_DEPRECATED(all, "Use ALandscapeProxy::IsGrassEnabled instead")
	bool GetGrassEnabled() const;

	UE_DEPRECATED(all, "Use ALandscapeProxy::EnableGrass instead")
	LANDSCAPE_API void SetGrassEnabled(bool bEnabled, bool bFlushGrassMaps = true);

	LANDSCAPE_API virtual bool EnableGrass(bool bEnabled, bool bRegenerateGrass = true) override;

	/**
	* Render the final heightmap in the requested top-down window as one -atlased- texture in the provided render target 2D
	*  Can be called at runtime.
	* @param InWorldTransform World transform of the area where the texture should be rendered
	* @param InExtents Extents of the area where the texture should be rendered (local to InWorldTransform). If size is zero, then the entire loaded landscape will be exported.
	* @param OutRenderTarget Render target in which the texture will be rendered. The size/format of the render target will be respected.
	* @return false in case of failure (e.g. invalid inputs, incompatible render target format...)
	*/
	UFUNCTION(BlueprintCallable, Category = "Landscape|Runtime")
	LANDSCAPE_API bool RenderHeightmap(FTransform InWorldTransform, FBox2D InExtents, UTextureRenderTarget2D* OutRenderTarget);

	/**
	* Render the final weightmap for the requested layer, in the requested top-down window, as one -atlased- texture in the provided render target 2D
	*  Can be called at runtime.
	* @param InWorldTransform World transform of the area where the texture should be rendered
	* @param InExtents Extents of the area where the texture should be rendered (local to InWorldTransform). If size is zero, then the entire loaded landscape will be exported.
	* @param InWeightmapLayerName Weightmap layer that is being requested to render
	* @param OutRenderTarget Render target in which the texture will be rendered. The size/format of the render target will be respected.
	* @return false in case of failure (e.g. invalid inputs, incompatible render target format...)
	*/
	UFUNCTION(BlueprintCallable, Category = "Landscape|Runtime")
	LANDSCAPE_API bool RenderWeightmap(FTransform InWorldTransform, FBox2D InExtents, FName InWeightmapLayerName, UTextureRenderTarget2D* OutRenderTarget);

	/**
	* Render the final weightmaps for the requested layers, in the requested top-down window, as one -atlased- texture in the provided render target (2D or 2DArray) 
	*  Can be called at runtime.
	* @param InWorldTransform World transform of the area where the texture should be rendered
	* @param InExtents Extents of the area where the texture should be rendered (local to InWorldTransform). If size is zero, then the entire loaded landscape will be exported.
	* @param InWeightmapLayerNames List of weightmap layers that are being requested to render
	* @param OutRenderTarget Render target in which the texture will be rendered. The size/format of the render target will be respected.
	*  - If a UTextureRenderTarget2D is passed, the requested layers will be packed in the RGBA channels in order (up to the number of channels available with the render target's format).
	*  - If a UTextureRenderTarget2DArray is passed, the requested layers will be packed in the RGBA channels of each slice (up to the number of channels * slices available with the render target's format and number of slices).
	* @return false in case of failure (e.g. invalid inputs, incompatible render target format...)
	*/
	UFUNCTION(BlueprintCallable, Category = "Landscape|Runtime")
	LANDSCAPE_API bool RenderWeightmaps(FTransform InWorldTransform, FBox2D InExtents, const TArray<FName>& InWeightmapLayerNames, UTextureRenderTarget* OutRenderTarget);

	/** 
	* Retrieves the names of valid paint layers on this landscape (editor-only : returns nothing at runtime) 
	* @Param bInIncludeVisibilityLayer whether the visibility layer's name should be included in the list or not
	* @return the list of paint layer names
	*/
	UFUNCTION(BlueprintCallable, BlueprintPure=false, Category = "Landscape|Editor", meta=(DevelopmentOnly, ScriptNoExport))
	LANDSCAPE_API TArray<FName> GetTargetLayerNames(bool bInIncludeVisibilityLayer = false) const;

#if WITH_EDITOR
	/**
	 * Lists every target layer of this landscape, including those that have no layer info asset yet
	 * @param bInIncludeVisibilityLayer : whether the visibility layer's name should be included in the list or not. A landscape only has the
	 *  visibility layer as a target layer once it was loaded from a saved level, so this changes nothing for a newly created landscape
	 * @return the names of the target layers of this landscape
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetTargetLayerNames"))
	UE_INTERNAL LANDSCAPE_API TArray<FName> GetTargetLayerNames_Script(bool bInIncludeVisibilityLayer = false) const;

	/**
	 * Raises a script error when the landscape has no target layer of that name.
	 * @param InTargetLayerName : the name of the target layer
	 * @return the layer info asset assigned to the target layer, null when it has none yet
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetTargetLayerInfo"))
	UE_INTERNAL LANDSCAPE_API ULandscapeLayerInfoObject* GetTargetLayerInfo_Script(FName InTargetLayerName) const;

	/**
	 * Assigns a layer info asset to an existing target layer. Weight data painted with the previous asset moves to the new one. A layer info
	 *  asset is for one layer name, so it cannot serve target layers of different names.
	 * Raises a script error for an unknown target layer, the visibility layer, a null layer info, a layer info for another layer name and a
	 *  landscape with unloaded streaming proxies.
	 * @param InTargetLayerName : the name of the target layer
	 * @param InLayerInfo : the layer info asset to assign, whose layer name must be the name of the target layer
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "SetTargetLayerInfo"))
	UE_INTERNAL LANDSCAPE_API void SetTargetLayerInfo_Script(FName InTargetLayerName, ULandscapeLayerInfoObject* InLayerInfo);

	/**
	 * Adds a target layer. Weight data can only be written once the target layer has a layer info asset.
	 * @param InTargetLayerName : the name of the new target layer, which must be a layer the landscape material samples to have any effect
	 * @param InLayerInfo : the layer info asset to assign, null to add the target layer without one
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "AddTargetLayer"))
	UE_INTERNAL LANDSCAPE_API void AddTargetLayer_Script(FName InTargetLayerName, ULandscapeLayerInfoObject* InLayerInfo = nullptr);

	/**
	 * Removes a target layer and its weight data on every edit layer : adding a target layer of the same name afterwards does not bring the
	 *  weights back.
	 * Raises a script error for an unknown target layer, the visibility layer and a landscape with unloaded streaming proxies.
	 * @param InTargetLayerName : the name of the target layer
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "RemoveTargetLayer"))
	UE_INTERNAL LANDSCAPE_API void RemoveTargetLayer_Script(FName InTargetLayerName);

	/**
	 * Creates a new edit layer on top of the edit layer stack
	 * @param InName : the name of the new edit layer, which no other edit layer of this landscape may have. None generates a unique name ("Layer1", "Layer2", ...)
	 * @param InEditLayerClass : the class of the edit layer to create, which must not be abstract. Null creates a standard layer of type ULandscapeEditLayer
	 * @return the newly-created edit layer
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "CreateEditLayer"))
	UE_INTERNAL LANDSCAPE_API ULandscapeEditLayerBase* CreateEditLayer_Script(FName InName = NAME_None, TSubclassOf<ULandscapeEditLayerBase> InEditLayerClass = nullptr);

	/**
	 * Deletes an edit layer and its data.
	 * Raises a script error for an edit layer of another landscape, the only edit layer of the landscape and a locked edit layer.
	 * @param InEditLayer : the edit layer to delete
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "DeleteEditLayer"))
	UE_INTERNAL LANDSCAPE_API void DeleteEditLayer_Script(const ULandscapeEditLayerBase* InEditLayer);

	/**
	 * Moves an edit layer to another position in the edit layer stack, shifting the edit layers in between, locked or not.
	 * Raises a script error for an edit layer of another landscape, an index outside the stack, and a locked edit layer whose index would change.
	 * @param InEditLayer : the edit layer to move
	 * @param InNewIndex : the new index of the edit layer in the list GetEditLayers returns : 0 is the bottom of the stack, merged first
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "ReorderEditLayer"))
	UE_INTERNAL LANDSCAPE_API void ReorderEditLayer_Script(const ULandscapeEditLayerBase* InEditLayer, int32 InNewIndex);

	/**
	 * Returns the vertices covered by the loaded components, as the region the height and weight data functions take.
	 * A region is in landscape vertex coordinates : vertex (X, Y) sits at (X, Y, 0) in the landscape actor's local space, one unit per quad, and
	 *  both Min and Max are inside the region, so it holds (Max.X - Min.X + 1) * (Max.Y - Min.Y + 1) vertices. Min is not always (0, 0).
	 * A world position converts to these coordinates with the landscape actor's transform : GetActorTransform().InverseTransformPosition(WorldPosition)
	 *  gives (X, Y) as fractional vertex coordinates, and TransformPosition converts back. The landscape of a World Composition level can have
	 *  a section offset of its own, and its coordinates are then shifted by that offset.
	 * Raises a script error when no component is loaded.
	 * @return the region between the lowest and the highest loaded vertex, which contains unloaded vertices when the loaded components do not
	 *  form a rectangle
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetLoadedExtent"))
	UE_INTERNAL LANDSCAPE_API FIntRect GetLoadedExtent_Script() const;

	/**
	 * Returns the vertices covered by the whole landscape, including the streaming proxies of a World Partition landscape that are not loaded.
	 *  A streaming proxy that is not loaded counts for its whole World Partition grid cell, so the region can extend past the last vertex of
	 *  the landscape until that proxy is loaded.
	 * Outside World Partition, the landscape does not know about the levels that are not loaded : the region covers the loaded components
	 *  only, and the vertices of an unloaded level that lie inside a region read and write as those of a deleted component, without an error.
	 * Raises a script error when the landscape has no components.
	 * @return the region of the whole landscape, in the coordinates GetLoadedExtent describes
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetCompleteExtent"))
	UE_INTERNAL LANDSCAPE_API FIntRect GetCompleteExtent_Script() const;

	/**
	 * Reads the heights stored on one edit layer. The bottom edit layer holds the terrain height ; on any other edit layer, the landscape
	 *  actor's Z means no change and the edit layer adds (height - actor Z) to the edit layers below.
	 * Vertices of deleted components read as the lowest representable height.
	 * Raises a script error for an edit layer without stored data (a computed one), a landscape that is tilted or has a zero Z scale, and a
	 *  region that is not entirely inside the landscape and loaded.
	 * @param InEditLayerName : the name of the edit layer to read
	 * @param InRegion : the vertices to read, in the coordinates GetLoadedExtent describes
	 * @return the world-space heights in cm, one per vertex, row by row from InRegion.Min : index = (Y - Min.Y) * (Max.X - Min.X + 1) + (X - Min.X)
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetEditLayerHeightData"))
	UE_INTERNAL LANDSCAPE_API TArray<double> GetEditLayerHeightData_Script(FName InEditLayerName, const FIntRect& InRegion) const;

	/**
	 * Replaces the heights stored on one edit layer. The merged result updates when the landscape ticks or on the next read of it.
	 * Raises a script error for a locked or computed edit layer, a landscape that is tilted or has a zero Z scale, a region that is not
	 *  entirely inside the landscape and loaded, a wrong number of heights and a NaN.
	 * @param InEditLayerName : the name of the edit layer to write
	 * @param InRegion : the vertices to write, in the coordinates GetLoadedExtent describes
	 * @param InHeights : the world-space heights in cm, in the layout GetEditLayerHeightData returns. They are stored in steps of
	 *  (actor Z scale / 128) cm and clamped to the representable range, actor Z - 256 * Z scale to actor Z + 255.992 * Z scale (one step
	 *  below + 256)
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "SetEditLayerHeightData"))
	UE_INTERNAL LANDSCAPE_API void SetEditLayerHeightData_Script(FName InEditLayerName, const FIntRect& InRegion, const TArray<double>& InHeights);

	/**
	 * Reads the heights of the merged result of all edit layers, which is what the landscape renders. A pending merge is run first, so the
	 *  result is current right after a write. It cannot be written : it is rebuilt from the edit layers.
	 * Raises a script error without rendering (commandlet or -NullRHI), and as GetEditLayerHeightData.
	 * @param InRegion : the vertices to read, in the coordinates GetLoadedExtent describes
	 * @return the world-space heights in cm, in the layout GetEditLayerHeightData returns
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetMergedHeightData"))
	UE_INTERNAL LANDSCAPE_API TArray<double> GetMergedHeightData_Script(const FIntRect& InRegion);

	/**
	 * Reads the weights of one target layer stored on one edit layer.
	 * Raises a script error for a target layer without a layer info, an edit layer without stored data (a computed one) and a region that is
	 *  not entirely inside the landscape and loaded.
	 * @param InEditLayerName : the name of the edit layer to read
	 * @param InTargetLayerName : the name of the target layer
	 * @param InRegion : the vertices to read, in the coordinates GetLoadedExtent describes
	 * @return the weights, 0 to 1, in the layout GetEditLayerHeightData returns
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetEditLayerWeightData"))
	UE_INTERNAL LANDSCAPE_API TArray<float> GetEditLayerWeightData_Script(FName InEditLayerName, FName InTargetLayerName, const FIntRect& InRegion) const;

	/**
	 * Replaces the weights of one target layer stored on one edit layer. The edit layer stores the weights as given and the other target
	 *  layers keep theirs : blending between target layers (the blend method of their layer info) applies to the merged result only, so a
	 *  target layer that should replace others needs zeros written to them. The merged result updates when the landscape ticks or on the
	 *  next read of it.
	 * Raises a script error for a target layer without a layer info, a locked or computed edit layer, a region that is not entirely inside
	 *  the landscape and loaded, a wrong number of weights and a NaN.
	 * @param InEditLayerName : the name of the edit layer to write
	 * @param InTargetLayerName : the name of the target layer
	 * @param InRegion : the vertices to write, in the coordinates GetLoadedExtent describes
	 * @param InWeights : the weights, in the layout GetEditLayerHeightData returns. They are clamped to 0 to 1 and stored in 255 steps
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "SetEditLayerWeightData"))
	UE_INTERNAL LANDSCAPE_API void SetEditLayerWeightData_Script(FName InEditLayerName, FName InTargetLayerName, const FIntRect& InRegion, const TArray<float>& InWeights);

	/**
	 * Reads the weights of one target layer in the merged result of all edit layers. A pending merge is run first.
	 * Raises a script error without rendering (commandlet or -NullRHI), and as GetEditLayerWeightData.
	 * @param InTargetLayerName : the name of the target layer
	 * @param InRegion : the vertices to read, in the coordinates GetLoadedExtent describes
	 * @return the weights, 0 to 1, in the layout GetEditLayerHeightData returns
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetMergedWeightData"))
	UE_INTERNAL LANDSCAPE_API TArray<float> GetMergedWeightData_Script(FName InTargetLayerName, const FIntRect& InRegion);
#endif // WITH_EDITOR

	/**
	* @return the list of edit layers on this landscape (editor-only : returns nothing at runtime)
	*/
	UFUNCTION(BlueprintCallable, DisplayName = GetEditLayers, Category = "Landscape|Editor", meta = (DevelopmentOnly, ScriptNoExport))
	LANDSCAPE_API const TArray<ULandscapeEditLayerBase*> GetEditLayersBP() const;

	/**
	* @return the edit layer whose name matches the parameter on this landscape (editor-only : returns nothing at runtime)
	*/
	UFUNCTION(BlueprintCallable, DisplayName = GetEditLayer, Category = "Landscape|Editor", meta = (DevelopmentOnly, ScriptNoExport))
	LANDSCAPE_API const ULandscapeEditLayerBase* GetEditLayerByNameBP(const FName& InLayerName) const;

	/**
	 * Requests all the render resources (textures, materials) necessary for rendering edit layers to be ready (fully streamed-in textures, fully compiled materials).
	 * This is essential for determinism and is done automatically when updating landscape. However, this function can be useful for BPs that render things that 
	 * will participate to edit layers eventually but outside of the landscape update process (e.g. a landscape texture patch that renders a render target in its construction 
	 * script : if the required render resources are properly declared on that patch, then this function can be used to allow the patch to wait until all those resources 
	 * are ready before allowing rendering into the render target)
	 * (editor-only : ineffective at runtime)
	 * 
	 * @param bInWaitForStreaming if true, the function will actively wait until all resources are ready (and return true when they are). If false, it will simply return false in such a case.
	 * Prefer the latter if possible (to avoid a blocking wait until all landscape render resources are ready). 
	 * 
	 * @return true if edit layers are ready to be updated, or false if at least one render resource is not ready for being rendered.
	 */
	UFUNCTION(BlueprintCallable, DisplayName = PrepareEditLayersResources, Category = "Landscape|Editor", meta = (DevelopmentOnly))
	LANDSCAPE_API bool PrepareEditLayersResourcesBP(bool bInWaitForStreaming);

	bool IsValidRenderTargetFormatHeightmap(EPixelFormat InRenderTargetFormat, bool& bOutCompressHeight);
	bool IsValidRenderTargetFormatWeightmap(EPixelFormat InRenderTargetFormat, int32& OutNumChannels);

#if WITH_EDITOR

	/** Computes & returns bounds containing all landscape proxies (if any) or this landscape's bounds otherwise. Note that in non-WP worlds this will call GetLoadedBounds(). */
	LANDSCAPE_API FBox GetCompleteBounds() const;
	void RegisterLandscapeEdMode(ILandscapeEdModeInterface* InLandscapeEdMode) { LandscapeEdMode = InLandscapeEdMode; }
	void UnregisterLandscapeEdMode() { LandscapeEdMode = nullptr; }
	bool HasLandscapeEdMode() const { return LandscapeEdMode != nullptr; }
	LANDSCAPE_API void RequestSplineLayerUpdate();
	LANDSCAPE_API void RequestLayersInitialization(bool bInRequestContentUpdate = true, bool bInForceLayerResourceReset = true);
	LANDSCAPE_API void RequestLayersContentUpdateForceAll(ELandscapeLayerUpdateMode InModeMask = ELandscapeLayerUpdateMode::Update_All, bool bInUserTriggered = false, bool bInAllowDebounce = false);
	LANDSCAPE_API void RequestLayersContentUpdate(ELandscapeLayerUpdateMode InModeMask, bool bInAllowDebounce = false);
	LANDSCAPE_API bool ReorderLayer(int32 InStartingLayerIndex, int32 InDestinationLayerIndex);
	LANDSCAPE_API FLandscapeLayer* DuplicateLayerAndMoveBrushes(const FLandscapeLayer& InOtherLayer);

	/** 
	* Creates a new edit layer
	* @Param InName is the name of the new edit layer
	* @Param InEditLayerClass is the class of the edit layer to create. Passing null will create a standard layer of type ULandscapeEditLayer
	* @Param bInIgnoreLayerCountLimit create the layer even if this would exceed MaxNumberOfLayers
	* @return the index of the newly-created layer
	*/
	LANDSCAPE_API int32 CreateLayer(FName InName = NAME_None, const TSubclassOf<ULandscapeEditLayerBase>& InEditLayerClass = TSubclassOf<ULandscapeEditLayerBase>(), bool bInIgnoreLayerCountLimit = false);
	LANDSCAPE_API void CreateDefaultLayer();

	LANDSCAPE_API void CopyOldDataToDefaultLayer();
	LANDSCAPE_API void CopyOldDataToDefaultLayer(ALandscapeProxy* InProxy);

	/**
	 * Copies edit layer data from each of the InProxy's landscape components to the given edit layer. Overwrites existing data in the destination edit layer
	 * @param InProxy is the Proxy to copy Landscape Component data from
	 * @param InSourceEditLayerGuid is the source edit layer Guid. When valid, copies data from the given edit layer. If invalid, copies each components final merged data
	 * @param InDestEditLayerGuid is the destination edit layer Guid. When valid, must represent a ULandscapeEditLayerPersistent on the ALandscape. If invalid, the default edit layer is used
	 * @param bInUseObsoleteLayerData When true, uses obsolete or duplicated final layer data stored during initial registration. Landscape components only duplicate final data when they have >= 1 obsolete layer on load
	 */
	LANDSCAPE_API void CopyDataToEditLayer(ALandscapeProxy* InProxy, const FGuid& InSourceEditLayerGuid = FGuid(), const FGuid& InDestEditLayerGuid = FGuid(), bool bInUseObsoleteLayerData = false);

	LANDSCAPE_API void AddLayersToProxy(ALandscapeProxy* InProxy);
	LANDSCAPE_API FIntPoint ComputeComponentCounts() const;
	LANDSCAPE_API bool IsLayerNameUnique(const FName& InName) const;

	// FLandscapeLayer accessors : only the const version is provided because we don't want to let them be mutated freely without the landscape being aware
	LANDSCAPE_API TArrayView<const FLandscapeLayer> GetLayersConst() const;
	LANDSCAPE_API const FLandscapeLayer* GetLayerConst(int32 InLayerIndex) const;
	LANDSCAPE_API const FLandscapeLayer* GetLayerConst(const FGuid& InLayerGuid) const;
	LANDSCAPE_API const FLandscapeLayer* GetLayerConst(const FName& InLayerName) const;
	LANDSCAPE_API const FLandscapeLayer* FindLayerOfTypeConst(const TSubclassOf<ULandscapeEditLayerBase>& InLayerClass) const;
	LANDSCAPE_API TArray<const FLandscapeLayer*> GetLayersOfTypeConst(const TSubclassOf<ULandscapeEditLayerBase>& InLayerClass) const;
	LANDSCAPE_API int32 GetLayerIndex(const FGuid& InLayerGuid) const;
	LANDSCAPE_API int32 GetLayerIndex(FName InLayerName) const;
	LANDSCAPE_API int32 GetLayerIndex(const ULandscapeEditLayerBase* InEditLayer) const;

	// ULandscapeEditLayerBase accessors : both const and non-const versions are provided because the landscape listens to data changes on the edit layer object 
	//  and can therefore react to any change
	LANDSCAPE_API const TArray<const ULandscapeEditLayerBase*> GetEditLayersConst() const;
	/**
	 * @return the edit layers of this landscape, from the bottom of the edit layer stack (index 0, merged first) to the top
	 */
	UFUNCTION(meta = (PythonCallable))
	LANDSCAPE_API const TArray<ULandscapeEditLayerBase*> GetEditLayers() const;
	LANDSCAPE_API const ULandscapeEditLayerBase* GetEditLayerConst(int32 InLayerIndex) const;
	LANDSCAPE_API ULandscapeEditLayerBase* GetEditLayer(int32 InLayerIndex) const;
	LANDSCAPE_API const ULandscapeEditLayerBase* GetEditLayerConst(const FGuid& InLayerGuid) const;
	LANDSCAPE_API ULandscapeEditLayerBase* GetEditLayer(const FGuid& InLayerGuid) const;
	LANDSCAPE_API const ULandscapeEditLayerBase* GetEditLayerConst(const FName& InLayerName) const;
	LANDSCAPE_API ULandscapeEditLayerBase* GetEditLayer(const FName& InLayerName) const;

	/**
	 * Gets an edit layer by name. Raises a script error when no edit layer has that name.
	 * @param InEditLayerName : the name of the edit layer, compared case-insensitively
	 * @return the edit layer of that name
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetEditLayer"))
	UE_INTERNAL LANDSCAPE_API ULandscapeEditLayerBase* GetEditLayer_Script(FName InEditLayerName) const;

	LANDSCAPE_API const ULandscapeEditLayerBase* FindEditLayerOfTypeConst(const TSubclassOf<ULandscapeEditLayerBase>& InLayerClass) const;
	LANDSCAPE_API ULandscapeEditLayerBase* FindEditLayerOfType(const TSubclassOf<ULandscapeEditLayerBase>& InLayerClass) const;
	LANDSCAPE_API TArray<const ULandscapeEditLayerBase*> GetEditLayersOfTypeConst(const TSubclassOf<ULandscapeEditLayerBase>& InLayerClass) const;
	LANDSCAPE_API TArray<ULandscapeEditLayerBase*> GetEditLayersOfType(const TSubclassOf<ULandscapeEditLayerBase>& InLayerClass) const;

	/**
	 * Runs the given function on each edit layer, with the possibility of early exit
	 * Most easily used with a lambda as follows:
	 * ForEachLayerConst([](const FLandscapeLayer& InLayer) -> bool
	 * {
	 *     return continueLoop ? true : false;
	 * });
	 */
	LANDSCAPE_API void ForEachLayerConst(TFunctionRef<bool(const FLandscapeLayer&)> Fn);
	LANDSCAPE_API void ForEachEditLayerConst(TFunctionRef<bool(const ULandscapeEditLayerBase*)> Fn);

	LANDSCAPE_API void GetUsedPaintLayers(int32 InLayerIndex, TArray<ULandscapeLayerInfoObject*>& OutUsedLayerInfos) const;
	LANDSCAPE_API void GetUsedPaintLayers(const FGuid& InLayerGuid, TArray<ULandscapeLayerInfoObject*>& OutUsedLayerInfos) const;
	LANDSCAPE_API void ClearPaintLayer(int32 InLayerIndex, ULandscapeLayerInfoObject* InLayerInfo);
	LANDSCAPE_API void ClearPaintLayer(const FGuid& InLayerGuid, ULandscapeLayerInfoObject* InLayerInfo);

	LANDSCAPE_API void ClearEditLayer(int32 InLayerIndex, TSet<TObjectPtr<ULandscapeComponent>>* InComponents = nullptr, ELandscapeToolTargetTypeFlags InClearMode = ELandscapeToolTargetTypeFlags::All);
	LANDSCAPE_API void ClearEditLayer(const FGuid& InLayerGuid, TSet<TObjectPtr<ULandscapeComponent>>* InComponents = nullptr, ELandscapeToolTargetTypeFlags InClearMode = ELandscapeToolTargetTypeFlags::All, bool bMarkPackageDirty = true);
	
	LANDSCAPE_API bool DeleteLayer(int32 InLayerIndex);
	LANDSCAPE_API void CollapseLayer(int32 InLayerIndex);
	LANDSCAPE_API void CollapseAllEditLayers();
	LANDSCAPE_API void SetEditingLayer(const FGuid& InLayerGuid = FGuid());
	LANDSCAPE_API void SetGrassUpdateEnabled(bool bInGrassUpdateEnabled);
	LANDSCAPE_API const FGuid& GetEditingLayer() const;
	LANDSCAPE_API bool IsMaxLayersReached() const;
	LANDSCAPE_API void ShowOnlySelectedLayer(int32 InLayerIndex);
	LANDSCAPE_API void ShowAllLayers();
	LANDSCAPE_API void UpdateAllLandscapeSplines(const FGuid& InLayerGuid = FGuid(), bool bInForceUpdateAllCompoments = false);
	LANDSCAPE_API void SetSelectedEditLayerIndex(const int32 InEditLayerIndex);
	LANDSCAPE_API const int32 GetSelectedEditLayerIndex() const;

	LANDSCAPE_API void ReplaceLayerSubstractiveBlendStatus(ULandscapeLayerInfoObject* InFromLayerInfo, ULandscapeLayerInfoObject* InToLayerInfo, bool bInShouldDirtyPackage);

	LANDSCAPE_API int32 GetBrushLayer(const ALandscapeBlueprintBrushBase* InBrush) const;
	LANDSCAPE_API void AddBrushToLayer(int32 InLayerIndex, class ALandscapeBlueprintBrushBase* InBrush);
	LANDSCAPE_API void RemoveBrush(class ALandscapeBlueprintBrushBase* InBrush);
	LANDSCAPE_API void RemoveBrushFromLayer(int32 InLayerIndex, class ALandscapeBlueprintBrushBase* InBrush);
	LANDSCAPE_API void RemoveBrushFromLayer(int32 InLayerIndex, int32 InBrushIndex);
	LANDSCAPE_API int32 GetBrushIndexForLayer(int32 InLayerIndex, class ALandscapeBlueprintBrushBase* InBrush);
	LANDSCAPE_API bool ReorderLayerBrush(int32 InLayerIndex, int32 InStartingLayerBrushIndex, int32 InDestinationLayerBrushIndex);
	LANDSCAPE_API class ALandscapeBlueprintBrushBase* GetBrushForLayer(int32 InLayerIndex, int32 BrushIndex) const;
	LANDSCAPE_API TArray<class ALandscapeBlueprintBrushBase*> GetBrushesForLayer(int32 InLayerIndex) const;
	LANDSCAPE_API void OnBlueprintBrushChanged();
	LANDSCAPE_API void OnLayerInfoSplineFalloffModulationChanged(const ULandscapeLayerInfoObject* InLayerInfo);
	LANDSCAPE_API void OnPreSave();

	void ClearDirtyData(ULandscapeComponent* InLandscapeComponent);
	
	LANDSCAPE_API void ConvertNonEditLayerLandscape();
	LANDSCAPE_API void ForceUpdateLayersContent();

	LANDSCAPE_API bool SelectiveRenderEditLayersHeightmaps(const FLandscapeEditLayerRenderHeightParams& InSelectiveRenderParams);
	LANDSCAPE_API bool SelectiveRenderEditLayersWeightmaps(const FLandscapeEditLayerRenderWeightParams& InSelectiveRenderParams);

	void FlushLayerContentThisFrame();

	UFUNCTION(BlueprintCallable, Category = "Landscape")
	LANDSCAPE_API void ForceLayersFullUpdate();

	LANDSCAPE_API void InitializeLandscapeLayersWeightmapUsage();

	LANDSCAPE_API bool ComputeLandscapeLayerBrushInfo(FTransform& OutLandscapeTransform, FIntPoint& OutLandscapeSize, FIntPoint& OutLandscapeRenderTargetSize);
	void UpdateProxyLayersWeightmapUsage();
	void ValidateProxyLayersWeightmapUsage() const;

	LANDSCAPE_API void SetUseGeneratedLandscapeSplineMeshesActors(bool bInEnabled);
	LANDSCAPE_API bool GetUseGeneratedLandscapeSplineMeshesActors() const;
	LANDSCAPE_API bool PrepareTextureResources(bool bInWaitForStreaming);

	enum class EPrepareTextureResourcesLimitedMode : uint8
	{
		Default = 0,				// Default operation
		WaitForStreaming = 1 << 0,	// Block until streaming completes
		BypassRateLimit = 1 << 1	// Bypass rate limit and always call PrepareTextureResources
	};
	FRIEND_ENUM_CLASS_FLAGS(EPrepareTextureResourcesLimitedMode);
	bool PrepareTextureResourcesLimited(EPrepareTextureResourcesLimitedMode Mode = EPrepareTextureResourcesLimitedMode::Default);

	bool GetVisibilityLayerAllocationIndex() const { return 0; }
	
	LANDSCAPE_API virtual void DeleteUnusedLayers() override;

	LANDSCAPE_API void EnableNaniteSkirts(bool bInEnable, float InSkirtDepth, bool bInShouldDirtyPackage);

	/** Set the target precision on nanite vertex position.  Precision is set to approximately (2^-InPrecision) in world units. */
	LANDSCAPE_API void SetNanitePositionPrecision(int32 InPrecision,  bool bInShouldDirtyPackage);

	LANDSCAPE_API void SetDisableRuntimeGrassMapGeneration(bool bInDisableRuntimeGrassMapGeneration);

	LANDSCAPE_API FName GenerateUniqueLayerName(FName InName = NAME_None) const;

private:
	FLandscapeLayer* GetLayerInternal(int32 InLayerIndex);
	void OnLayerCreatedInternal(ULandscapeEditLayerBase* EditLayer);
	ULandscapeEditLayerBase* GetEditLayerInternal(int32 InLayerIndex);

	void UpdateLayersContent(bool bInWaitForStreaming, bool bInSkipMonitorLandscapeEdModeChanges, bool bFlushRender);
	bool CanUpdateLayersContent() const;
	bool ShouldDeferLayerContentUpdate() const;
	void MonitorLandscapeEdModeChanges();
	
	//~ Begin UE::Landscape::EditLayers::IEditLayerRendererProvider implementation
	virtual TArray<UE::Landscape::EditLayers::FEditLayerRendererState> GetEditLayerRendererStates(const UE::Landscape::EditLayers::FMergeContext* InMergeContext) override;
	//~ End UE::Landscape::EditLayers::IEditLayerRendererProvider implementation
	TArray<UE::Landscape::EditLayers::FEditLayerRendererState> GetEditLayerRendererStatesEnableOverride(const UE::Landscape::EditLayers::FMergeContext* InMergeContext, const TBitArray<>& InLayerEnableOverride);

	UE::Landscape::EditLayers::FMergeRenderContext PrepareEditLayersMergeRenderContext(const UE::Landscape::EditLayers::FMergeContext& InMergeContext, const UE::Landscape::EditLayers::FMergeRenderParams& InParams);

	int32 RegenerateLayersHeightmaps(const FUpdateLayersContentContext& InUpdateLayersContentContext);
	int32 PerformLayersHeightmapsBatchedMerge(const FUpdateLayersContentContext& InUpdateLayersContentContext, const FEditLayersHeightmapMergeParams& InMergeParams);
	void ResolveLayersHeightmapTexture(const FTextureToComponentHelper& MapHelper, const TSet<UTexture2D*>& HeightmapsToResolve, TArray<FLandscapeEditLayerComponentReadbackResult>& InOutComponentReadbackResults);

	bool PerformSelectiveRenderEditLayersHeightmapsCPU(const FUpdateLayersContentContext& InUpdateLayersContentContext, const FLandscapeEditLayerRenderHeightParams& InSelectiveRenderParams);
	bool PerformSelectiveRenderEditLayersHeightmapsRT(const FUpdateLayersContentContext& InUpdateLayersContentContext, const FLandscapeEditLayerRenderHeightParams& InSelectiveRenderParams);

	int32 RegenerateLayersWeightmaps(FUpdateLayersContentContext& InUpdateLayersContentContext);
	int32 PerformLayersWeightmapsBatchedMerge(FUpdateLayersContentContext& InUpdateLayersContentContext, const FEditLayersWeightmapMergeParams& InMergeParams);
	bool PerformSelectiveRenderEditLayersWeightmapsCPU(FUpdateLayersContentContext& InUpdateLayersContentContext, const FLandscapeEditLayerRenderWeightParams& InSelectiveRenderParams);
	void ResolveLayersWeightmapTexture(const FTextureToComponentHelper& MapHelper, const TSet<UTexture2D*>& WeightmapsToResolve, TArray<FLandscapeEditLayerComponentReadbackResult>& InOutComponentReadbackResults);

	bool ResolveLayersTexture(FTextureToComponentHelper const& MapHelper, FLandscapeEditLayerReadback* InCPUReadBack, UTexture2D* InOutputTexture,
		TArray<FLandscapeEditLayerComponentReadbackResult>& InOutComponentReadbackResults, bool bIsWeightmap);

	static bool IsUpdateFlagEnabledForModes(ELandscapeComponentUpdateFlag InFlag, uint32 InUpdateModes);
	void UpdateForChangedHeightmaps(const TArrayView<FLandscapeEditLayerComponentReadbackResult>& InComponentReadbackResults);
	void UpdateForChangedWeightmaps(const TArrayView<FLandscapeEditLayerComponentReadbackResult>& InComponentReadbackResults);
	uint32 UpdateCollisionAndClients(const TArrayView<FLandscapeEditLayerComponentReadbackResult>& Components);
	uint32 UpdateAfterReadbackResolves(const TArrayView<FLandscapeEditLayerComponentReadbackResult>& Components);

	bool PrepareLayersTextureResources(bool bInWaitForStreaming);
	bool PrepareLayersTextureResources(const TArray<FLandscapeLayer>& InLayers, bool bInWaitForStreaming);
	bool PrepareLayersResources(EShaderPlatform InShaderPlatform, bool bInWaitForStreaming);
	void InvalidateRVTForTextures(const TSet<UTexture2D*>& InTextures);

	void UpdateLayersMaterialInstances(const TArray<ULandscapeComponent*>& InLandscapeComponents);

	void ReallocateLayersWeightmaps(FUpdateLayersContentContext& InUpdateLayersContentContext, 
		const TMap<ULandscapeComponent*, TArray<ULandscapeLayerInfoObject*>>& InPerComponentAllocations, 
		const TSet<ULandscapeComponent*>& InRestrictTextureSharingToComponents);
	void InitializeLayers();
	
	void UpdateWeightDirtyData(ULandscapeComponent* InLandscapeComponent, UTexture2D const* InWeightmap, FColor const* InOldData, FColor const* InNewData, uint8 InChannel);
	void OnDirtyWeightmap(FTextureToComponentHelper const& MapHelper, UTexture2D const* InWeightmap, FColor const* InOldData, FColor const* InNewData, int32 InMipLevel, uint8 ChangedChannelsMask);
	void UpdateHeightDirtyData(ULandscapeComponent* InLandscapeComponent, UTexture2D const* InHeightmap, FColor const* InOldData, FColor const* InNewData);
	void OnDirtyHeightmap(FTextureToComponentHelper const& MapHelper, UTexture2D const* InWeightmap, FColor const* InOldData, FColor const* InNewData, int32 InMipLevel);

	static bool IsMaterialResourceCompiled(FMaterialResource* InMaterialResource, bool bInWaitForCompilation);

	void OnEditLayerDataChanged(const FOnLandscapeEditLayerDataChangedParams& InParams);
#endif // WITH_EDITOR

private:
	void MarkAllLandscapeRenderStateDirty();
	bool RenderMergedTextureInternal(const FTransform& InRenderAreaWorldTransform, const FBox2D& InRenderAreaExtents, const TArray<FName>& InWeightmapLayerNames, UTextureRenderTarget* OutRenderTarget);

	UPROPERTY()
	bool bGrassEnabled_DEPRECATED = true;

public:

#if WITH_EDITORONLY_DATA
	/** Landscape actor has authority on default streaming behavior for new actors : LandscapeStreamingProxies & LandscapeSplineActors */
	UPROPERTY(EditAnywhere, Category = WorldPartition)
	bool bAreNewLandscapeActorsSpatiallyLoaded = true;

	/** If true, LandscapeStreamingProxy actors have the grid size included in their name, for backward compatibility we also check the AWorldSettings::bIncludeGridSizeInNameForPartitionedActors */
	UPROPERTY()
	bool bIncludeGridSizeInNameForLandscapeActors = false;

	UE_DEPRECATED(5.7, "Non-edit layer landscapes are deprecated, all landscapes use the edit layer system now.")
	UPROPERTY()
	bool bCanHaveLayersContent_DEPRECATED = false;

	/*
	 * If true, WorldPartitionLandscapeSplineMeshesBuilder is responsible of generating partitioned actors of type ALandscapeSplineMeshesActor that will contain all landscape spline/controlpoints static meshes. 
	 * Source components will be editor only and hidden in game for PIE.
	 */
	UPROPERTY()
	bool bUseGeneratedLandscapeSplineMeshesActors = false;

	DECLARE_EVENT(ALandscape, FLandscapeBlueprintBrushChangedDelegate);
	FLandscapeBlueprintBrushChangedDelegate& OnBlueprintBrushChangedDelegate() { return LandscapeBlueprintBrushChangedDelegate; }

	/** Called when an edit layer was created, deleted or reordered (CreateLayer, DeleteLayer, ReorderLayer), so that a UI listing the edit layers can refresh */
	DECLARE_MULTICAST_DELEGATE(FOnEditLayersChangedDelegate);
	FOnEditLayersChangedDelegate::RegistrationType& OnEditLayersChanged() const { return OnEditLayersChangedDelegate; }

	/**
	 * Called when a script added or removed a target layer or changed its layer info, so that a UI listing the target layers can refresh.
	 * Only the script functions broadcast it : the C++ functions they call change the target layers in several steps (e.g. ULandscapeInfo::ReplaceLayer
	 *  removes then adds), and a UI refreshing in between would see a target layer missing.
	 */
	DECLARE_MULTICAST_DELEGATE(FOnTargetLayersChangedDelegate);
	FOnTargetLayersChangedDelegate::RegistrationType& OnTargetLayersChanged() const { return OnTargetLayersChangedDelegate; }

	/** Delegate that will be called whenever an edit layers merge is done */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnEditLayersMergedDelegate, const FOnLandscapeEditLayersMergedParams& /*InParams*/);
	FOnEditLayersMergedDelegate::RegistrationType& OnEditLayersMerged() const { return OnEditLayersMergedDelegate; }

	/** Target Landscape Layer for Landscape Splines */
	UE_DEPRECATED(all, "This has been refactored into the generic ULandscapeEditLayerBase system. Please check for the presence of a ULandscapeEditLayerSplines layer instead")
	UPROPERTY()
	FGuid LandscapeSplinesTargetLayerGuid_DEPRECATED;
	
	/** Current Editing Landscape Layer*/
	// TODO this is used as shared global state for the landscape editor mode. FLandscapeToolStrokeBase::SetEditLayer should manage the shared editor state instead
	FGuid EditingLayer;

	/** Current Selected Edit Layer of this landscape. Used by landscape editor mode to track the current selection */
	UPROPERTY(Transient, DuplicateTransient)
	int32 SelectedEditLayerIndex = 0;

	/** Used to temporarily disable Grass Update in Editor */
	bool bGrassUpdateEnabled;

	UPROPERTY(Transient)
	bool bEnableEditorLayersTick = true;

	UE_DEPRECATED(all, "This property has moved to private. Use the public accessors instead")
	UPROPERTY()
	TArray<FLandscapeLayer> LandscapeLayers_DEPRECATED;

	/** List of textures that are not fully streamed in yet (updated every frame to track textures that have finished streaming in) */
	UPROPERTY(Transient, DuplicateTransient, TextExportTransient)	
	TArray<TWeakObjectPtr<UTexture2D>> TrackedStreamingInTextures;

	/** Display Order of the targets */
	UPROPERTY(NonTransactional)
	TArray<FName> TargetDisplayOrderList;

	/** Display Order mode for the targets */
	UPROPERTY(NonTransactional)
	ELandscapeLayerDisplayMode TargetDisplayOrder = ELandscapeLayerDisplayMode::Default;

private:
	UPROPERTY()
	TArray<FLandscapeLayer> LandscapeEditLayers;

	FLandscapeBlueprintBrushChangedDelegate LandscapeBlueprintBrushChangedDelegate;
	mutable FOnEditLayersChangedDelegate OnEditLayersChangedDelegate;
	mutable FOnTargetLayersChangedDelegate OnTargetLayersChangedDelegate;
	mutable FOnEditLayersMergedDelegate OnEditLayersMergedDelegate;

	/** Components affected by landscape splines (used to partially clear Layer Reserved for Splines) */
	UPROPERTY(Transient)
	TSet<TObjectPtr<ULandscapeComponent>> LandscapeSplinesAffectedComponents;

	/** Provides information from LandscapeEdMode */
	ILandscapeEdModeInterface* LandscapeEdMode;

	/** Information provided by LandscapeEdMode */
	struct FLandscapeEdModeInfo
	{
		FLandscapeEdModeInfo();

		int32 ViewMode;
		FGuid SelectedLayer;
		TWeakObjectPtr<ULandscapeLayerInfoObject> SelectedLayerInfoObject;
		ELandscapeToolTargetType ToolTarget;
	};

	FLandscapeEdModeInfo LandscapeEdModeInfo;

	// TODO [jonathan.bard] : remove : this isn't really used anymore
	UPROPERTY(Transient)
	bool bLandscapeLayersAreInitialized; 

	UE_DEPRECATED(5.8, "WasCompilingShaders property is no longer used.")
	UPROPERTY(Transient)
	bool WasCompilingShaders_DEPRECATED = false;

	UPROPERTY(Transient, NonTransactional)
	uint32 LayerContentUpdateModes;
		
	UPROPERTY(Transient)
	bool bSplineLayerUpdateRequested;

	bool bWarnedGlobalMergeDimensionsExceeded = false;
	bool bWarnedNumComponentsPerBatchExceeded = false;
	bool bWarnedLayerMergeResolution = false;

	struct FWaitingForResourcesNotificationHelper
	{
		void Notify(ALandscape* InLandscape, class FLandscapeNotificationManager* InNotificationManager, ELandscapeNotificationType InNotificationType, const FText& InNotificationText);
		void Reset();

		/** Time since waiting for resources to be ready */
		double WaitingForResourcesStartTime = -1.0;

		/** Non-stackable user notification for landscape editor */
		TSharedPtr<FLandscapeNotification> Notification;
	};

	/** Non-stackable user notifications for landscape editor */
	FWaitingForResourcesNotificationHelper WaitingForTexturesNotificationHelper;
	FWaitingForResourcesNotificationHelper WaitingForEditLayerResourcesNotificationHelper;

	uint32 LastFlushedLayerUpdateFrame = 0;

	// Edit-layer update debounce (see ShouldDeferLayerContentUpdate)
	double LastLayerContentUpdateRequestTime = 0.0;
	uint32 LastLayerContentUpdateRequestFrame = 0;
	bool bAllowLayerContentUpdateDebounce = true;

	uint32 LastPrepareTextureResourcesCalled = 0;
	bool bLastPrepareTextureResourcesResult = false;
	bool bHasWarnedAboutInvalidShadingModel = false;

	// Counter to detect re-entrance
	uint32 LayerUpdateCount = 0;
#endif
};

#if WITH_EDITOR
class FScopedSetLandscapeEditingLayer
{
public:
	LANDSCAPE_API FScopedSetLandscapeEditingLayer(ALandscape* InLandscape, const FGuid& InLayerGUID, TFunction<void()> InCompletionCallback = TFunction<void()>());
	LANDSCAPE_API ~FScopedSetLandscapeEditingLayer();

private:
	TWeakObjectPtr<ALandscape> Landscape;
	FGuid PreviousLayerGUID;
	TFunction<void()> CompletionCallback;
};
#endif

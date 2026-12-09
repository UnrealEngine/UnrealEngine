// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/PCGMeshPartitionModifierSpawnerElementBase.h"
#include "Helpers/PCGTextureHelpers.h"
#include "PCGContext.h"
#include "PCGSettings.h"

#include "PCGMeshPartitionTexturePatchInstanceSpawner.generated.h"

class UTexture2D;

namespace UE::MeshPartition
{
class AMeshPartition;
class UInstancedTexturePatchModifier;
class UPCGTexturePatchChannelData;

//~ These mirror the MeshPartitionEditor texture patch tessellation enums, which can't be used by this runtime module's properties.

/** Tessellation applied by the texture patch. See ETexturePatchTessellationMode. */
UENUM(BlueprintType)
enum class EPCGTexturePatchTessellationMode : uint8
{
	/** Vertex displacement only. */
	NonAdaptive UMETA(DisplayName = "None"),
	/** Adaptive tessellation (high quality). */
	Adaptive,
	/** Parallel adaptive tessellation (fast). */
	AdaptiveFast
};

/** How the tessellation error tolerance is interpreted. See ETexturePatchTessellationErrorMode. */
UENUM(BlueprintType)
enum class EPCGTexturePatchTessellationErrorMode : uint8
{
	/** Target error specified in scene units. */
	Absolute,
	/** Scale-invariant tessellation detail, relative to object bounds. */
	Relative
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPCGTexturePatchInstanceSpawnerSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MeshPartitionTexturePatchInstanceSpawner")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGMeshPartitionTexturePatchInstanceSpawner", "NodeTitle", "Mesh Partition Texture Patch Instance Spawner"); }
	virtual FText GetNodeTooltipText() const override
	{
		return NSLOCTEXT("PCGMeshPartitionTexturePatchInstanceSpawner", "NodeTooltip",
			"Spawns an instanced texture patch modifier with one patch instance per input point. The height and weight channels come from the "
			"'Channels' pin (see Make Texture Patch Channel), and their textures are copied into textures owned by the modifier.\n"
			"Note: This node is editor only.");
	}
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Spawner; }
#endif

	virtual EPCGNodeCapabilities GetNodeCapabilities() const override { return EPCGNodeCapabilities::GeneratesArtifacts | EPCGNodeCapabilities::AccessesActors; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override { return Super::DefaultPointOutputPinProperties(); }
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

public:
	/** Mesh partition affected by the modifier. When not set, the closest mesh partition to the execution source is used. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable))
	TSoftObjectPtr<AMeshPartition> AffectedMegaMesh;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable))
	FName Type = TEXT("Patch");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable))
	double Priority = 0.;

	/** Size of each patch instance (at scale 1), measured between the centers of the outermost texture pixels. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Patch, meta = (PCG_Overridable, ClampMin = "1"))
	FVector2D UnscaledPatchCoverage = FVector2D(1000, 1000);

	/** How far above each patch instance vertices are affected. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Patch, meta = (PCG_Overridable, ClampMin = "0"))
	float VerticalPatchExtentUp = 10000.f;

	/** How far below each patch instance vertices are affected. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Patch, meta = (PCG_Overridable, ClampMin = "0"))
	float VerticalPatchExtentDown = 10000.f;

	/** Tessellation mode to apply. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AdaptiveTessellation, DisplayName = "Tessellation Mode", meta = (PCG_Overridable))
	EPCGTexturePatchTessellationMode TessellationMode = EPCGTexturePatchTessellationMode::NonAdaptive;

	/** Primary parameter controlling tessellation detail (lower values produce finer meshes). In absolute error mode, corresponds to world units. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AdaptiveTessellation, DisplayName = "Tessellation Error Tolerance", meta = (PCG_Overridable, ClampMin = "0",
		EditCondition = "TessellationMode != EPCGTexturePatchTessellationMode::NonAdaptive"))
	float TessellationError = 50.f;

	/** Whether the error tolerance is in world units (absolute) or scale-invariant (relative). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AdaptiveTessellation, DisplayName = "Tessellation Error Mode", AdvancedDisplay, meta = (PCG_Overridable,
		EditCondition = "TessellationMode != EPCGTexturePatchTessellationMode::NonAdaptive"))
	EPCGTexturePatchTessellationErrorMode TessellationErrorMode = EPCGTexturePatchTessellationErrorMode::Absolute;

	/** Tessellation will not refine edges smaller than this value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AdaptiveTessellation, DisplayName = "Tessellation Minimum Edge Length", AdvancedDisplay, meta = (PCG_Overridable, ClampMin = "0",
		EditCondition = "TessellationMode != EPCGTexturePatchTessellationMode::NonAdaptive"))
	float MinimumEdgeLength = 0.f;

	/** Tessellation will always refine edges larger than this value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AdaptiveTessellation, DisplayName = "Tessellation Maximum Edge Length", AdvancedDisplay, meta = (PCG_Overridable, ClampMin = "0",
		EditCondition = "TessellationMode != EPCGTexturePatchTessellationMode::NonAdaptive"))
	float MaximumEdgeLength = 10000.f;

	/** Whether additional mesh regularization is applied after tessellation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AdaptiveTessellation, DisplayName = "Tessellation Mesh Optimization", AdvancedDisplay, meta = (PCG_Overridable,
		EditCondition = "TessellationMode != EPCGTexturePatchTessellationMode::NonAdaptive"))
	bool bTessellationMeshRegularization = false;

	/** Sensitivity to features, higher values refine more in high curvature areas. Only applies in Adaptive Fast mode. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AdaptiveTessellation, DisplayName = "Tessellation Feature Sensitivity", AdvancedDisplay, meta = (PCG_Overridable,
		ClampMin = "0", ClampMax = "1", EditCondition = "TessellationMode == EPCGTexturePatchTessellationMode::AdaptiveFast"))
	float TessellationFeatureSensitivity = 0.75f;

	/** Optional weight channel adjusting tessellation detail. Positive values increase detail, negative values decrease it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AdaptiveTessellation, DisplayName = "Tessellation Detail Adjustment Channel", AdvancedDisplay, meta = (PCG_Overridable,
		EditCondition = "TessellationMode != EPCGTexturePatchTessellationMode::NonAdaptive"))
	FName DetailAdjustmentChannelName;
};

struct FPCGTexturePatchInstanceSpawnerContext : public FPCGContext
{
#if WITH_EDITOR
	TWeakObjectPtr<UInstancedTexturePatchModifier> Modifier;

	/** Modifier component location when the inputs CRC (which includes the execution actor location) was computed. */
	FVector InitialComponentLocation = FVector::ZeroVector;
#endif

	/** Set by the first execution step, which acquires the modifier and starts the readback. */
	bool bInitialized = false;

	/** Channels to configure, gathered from the 'Channels' pin. Index 0 is the height channel (null if there is none), index 1 + i is weight channel i. */
	TArray<TObjectPtr<const UPCGTexturePatchChannelData>> Channels;

	/** Readback of the channel textures, same indexing as Channels. Null source where there is no height channel. */
	PCGTextureHelpers::FReadbackBatch Readback;

	/** Textures owned by the modifier receiving the readback images, same indexing as Channels. Null where there is no texture. */
	TArray<TObjectPtr<UTexture2D>> ChannelTextures;

	/** Set once ChannelTextures were created and initialized from the readback. */
	bool bTexturesInitialized = false;

	/** Set if any channel texture could not be set up, in which case the modifier is not committed for reuse. */
	bool bChannelTexturesFailed = false;

protected:
	virtual void AddExtraStructReferencedObjects(FReferenceCollector& Collector) override;
};

class FPCGTexturePatchInstanceSpawnerElement : public FPCGMegaMeshModifierSpawnerElementBase
{
protected:
	virtual FPCGContext* CreateContext() override { return new FPCGTexturePatchInstanceSpawnerContext(); }
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
	virtual void GetDependenciesCrc(const FPCGGetDependenciesCrcParams& InParams, FPCGCrc& OutCrc) const override;
};
}

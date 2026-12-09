// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Modifiers/MeshPartitionTexturePatchModifier.h"
#include "Modifiers/CodeReusableMeshPartitionModifierInterface.h"

#include "MeshPartitionInstancedTexturePatchModifier.generated.h"

#define UE_API MESHPARTITIONEDITOR_API

namespace UE::MeshPartition
{
struct FTexturePatchChannelConfig
{
	UTexture2D* Texture = nullptr;
	int32 TextureChannelIndex = 0;
	ETexturePatchAlphaMode AlphaMode = ETexturePatchAlphaMode::SelfMask;
	int32 AlphaChannelIndex = 3;
	double SelfMaskTolerance = 0.001;
	ETexturePatchBlendMode BlendMode = ETexturePatchBlendMode::Set;
	ETexturePatchFalloffMode FalloffMode = ETexturePatchFalloffMode::Smooth;
	float FalloffDistance = 0.f;
	float CornerRadius = 0.f;
	double EncodingScale = 1.0;
	double ZeroInEncoding = 0.0;
	// Weight channels only, ignored for the height channel.
	FName WeightChannelName;
	bool bApplyHeightMinMaxBlend = false;
	double HeightMinMaxBlendDistance = 0.0;
};

struct FInstancedTexturePatchConfig
{
	FVector2D UnscaledPatchCoverage = FVector2D(1000, 1000);
	float VerticalPatchExtentUp = 10000.f;
	float VerticalPatchExtentDown = 10000.f;
	FTexturePatchChannelConfig HeightChannel = { .EncodingScale = 1000.0, .ZeroInEncoding = 0.5 };
	TArray<FTexturePatchChannelConfig> WeightChannels;

	ETexturePatchTessellationMode TessellationMode = ETexturePatchTessellationMode::NonAdaptive;
	ETexturePatchTessellationErrorMode TessellationErrorMode = ETexturePatchTessellationErrorMode::Absolute;
	float TessellationError = 50.f;
	float MinimumEdgeLength = 0.f;
	float MaximumEdgeLength = 10000.f;
	float TessellationFeatureSensitivity = 0.75f;
	bool bTessellationMeshRegularization = false;
	FName DetailAdjustmentChannelName;
};

UCLASS(MinimalAPI, PrioritizeCategories = ("Modifier", "HeightDisplacement", "WeightChannels", "AdaptiveTessellation", "Instance"), meta = (BlueprintSpawnableComponent, MegaMeshClassVersion = "1"))
class UInstancedTexturePatchModifier : public MeshPartition::UTexturePatchModifier
	, public ICodeReusableModifier
{
	GENERATED_BODY()
public:
	UE_API UInstancedTexturePatchModifier();
	
	// UObject
	UE_API virtual void PreEditUndo() override;
	UE_API virtual void PostEditUndo() override;
	
	// ICodeReusableModifier
	UE_API virtual void SetDisabledByCode(bool bDisabledByCode) override;
	virtual bool IsDisabledByCode() const override { return bDisabledByCode; }
	UE_API virtual void ResetForReuse() override;
	UE_API virtual bool IsUsed() const override;

	// Begin MeshPartition::UModifierComponent Implementation
	UE_API virtual TArray<FBox> ComputeBounds() const override;
	UE_API virtual TSharedPtr<const MeshPartition::IModifierBackgroundOp> CreateBackgroundOp(const MeshPartition::EBuildType InBuildType) const override;
	UE_API virtual FGuid GetCodeVersionKey() const override;
	UE_API virtual bool IsTemporarilyDisabledInEditor() const override;
	UE_API virtual void DrawVisualization(const FSceneView* View, FPrimitiveDrawInterface* PDI) const override;
	// End MeshPartition::UModifierComponent Implementation

	/**
	 * Sets the patch extent, tessellation and all height/weight channel settings. Entry settings the config doesn't cover are reset:
	 * there are no curves or alpha texture, so CustomCurve falloff becomes Smooth and OtherAlphaChannel alpha becomes SelfMask.
	 */
	UE_API void Configure(const FInstancedTexturePatchConfig& InConfig);

	/**
	 * Adds one patch instance per location. Locations are world space offsets from the component location, applied after the
	 * component transform (not rotated or scaled by it).
	 */
	UE_API void AddInstances(const TArray<FVector>& InNewInstances);
	UE_API void ClearInstances();
	int32 NumInstances() const { return Instances.Num(); }

protected:
	UE_API FTransform GetInstanceWorldspaceTransform(int InInstanceID) const;
	/** @return Bounds of instance in worldspace */
	UE_API FBox GetInstanceWorldspaceBounds(int InInstanceID) const;
	
	UE_API virtual void GatherDependencies(MeshPartition::IDependencyInterface& Dependencies) const override;

private:
	UPROPERTY(EditAnywhere, Category = Instance)
	TArray<FTransform> Instances;

	bool bDisabledByCode = false;
};
}

#undef UE_API
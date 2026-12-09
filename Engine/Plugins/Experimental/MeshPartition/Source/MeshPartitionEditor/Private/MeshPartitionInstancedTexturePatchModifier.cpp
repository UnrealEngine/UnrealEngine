// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modifiers/MeshPartitionInstancedTexturePatchModifier.h"
#include "Modifiers/Ops/MeshPartitionTexturePatchOp.h"

#include "Curves/CurveFloat.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneView.h"

namespace UE::MeshPartition
{
	
UInstancedTexturePatchModifier::UInstancedTexturePatchModifier()
{
}

void UInstancedTexturePatchModifier::SetDisabledByCode(bool bInDisabledByCode)
{
	if (bDisabledByCode == bInDisabledByCode)
	{
		return;
	}
	bDisabledByCode = bInDisabledByCode;

	// ComputeBounds() will give us empty bounds once we're disabled.
	OnChanged(ComputeBounds(), bInDisabledByCode ? EChangeType::TransientStateChange : EChangeType::StateChange);
}

void UInstancedTexturePatchModifier::ResetForReuse()
{
	ClearInstances();
}

bool UInstancedTexturePatchModifier::IsUsed() const
{
	return NumInstances() != 0;
}

TArray<FBox> UInstancedTexturePatchModifier::ComputeBounds() const
{
	TArray<FBox> BoundingBoxes;
	for (int32 Index = 0; Index < Instances.Num(); ++Index)
	{
		BoundingBoxes.Emplace(GetInstanceWorldspaceBounds(Index));
	}
	return BoundingBoxes;
}

TSharedPtr<const MeshPartition::IModifierBackgroundOp> UInstancedTexturePatchModifier::CreateBackgroundOp(const MeshPartition::EBuildType InBuildType) const
{
	if (!HasScalarField() || Instances.Num() == 0)
	{
		return nullptr;
	}

	TSharedPtr<FTexturePatchModifierOp> Op = AllocateBackgroundOp<FTexturePatchModifierOp>(GetFName());

	FTransform BaseTransform = GetComponentTransform();
	if (!bApplyComponentZScale)
	{
		FVector3d Scale = BaseTransform.GetScale3D();
		Scale.Z = 1.0;
		BaseTransform.SetScale3D(Scale);
	}
	
	Op->GlobalBounds.SetNum(Instances.Num());
	Op->PatchTransforms.SetNum(Instances.Num());
	for (int32 InstanceID = 0; InstanceID < Instances.Num(); ++InstanceID)
	{
		Op->GlobalBounds[InstanceID] = GetInstanceWorldspaceBounds(InstanceID);
		Op->PatchTransforms[InstanceID] = BaseTransform * Instances[InstanceID];
	}

	Op->UnscaledPatchCoverage = UnscaledPatchCoverage;
	Op->VerticalPatchExtentUp = VerticalPatchExtentUp;
	Op->VerticalPatchExtentDown = VerticalPatchExtentDown;
	Op->TessellationMode = TessellationMode;
	Op->TessellationErrorMode = TessellationErrorMode;
	Op->TessellationError = TessellationError;
	Op->MinimumEdgeLength = MinimumEdgeLength;
	Op->MaximumEdgeLength = MaximumEdgeLength;
	Op->FeatureSensitivity = TessellationFeatureSensitivity;
	Op->bMeshRegularization = bTessellationMeshRegularization;
	Op->DetailAdjustmentChannelName = DetailAdjustmentChannelName;

	// Helper to avoid duplicating copied curve data across weight/height entries.
	// TODO: Could have a cache to share across modifiers, but might not be worth it
	TMap<UCurveFloat*, TSharedPtr<const FRichCurve>> CopiedCurves;
	auto CopyCurve = [&CopiedCurves](UCurveFloat* CurveIn) -> TSharedPtr<const FRichCurve>
	{
		if (!CurveIn)
		{
			return nullptr;
		}

		if (const TSharedPtr<const FRichCurve>* Existing = CopiedCurves.Find(CurveIn))
		{
			return *Existing;
		}

		TSharedPtr<const FRichCurve> CopiedCurve = MakeShared<FRichCurve>(CurveIn->FloatCurve);
		CopiedCurves.Add(CurveIn, CopiedCurve);
		
		return CopiedCurve;
	};

	auto UpdateOpTextureEntry = [this, &CopyCurve](const UTexturePatchEntry& Source, FTexturePatchModifierOp::FTextureEntry& Dest)
	{
		Dest.BlendMode = Source.BlendMode;
		Dest.SoftnessParameter = Source.SoftnessParameter;
		Dest.AlphaMode = Source.AlphaMode;
		Dest.SelfMaskTolerance = Source.SelfMaskTolerance;

		if (Source.bUseValueCurve)
		{
			Dest.ValueCurve = CopyCurve(Source.ValueCurve);
			Dest.ValueCurveOffset = Source.ValueCurveOffset;
			Dest.ValueCurveScale = Source.ValueCurveScale;
		}

		Dest.FalloffMode = Source.FalloffMode;
		Dest.FalloffDistance = Source.FalloffDistance;
		Dest.CornerRadius = Source.CornerRadius;
		if (Source.FalloffMode == MeshPartition::ETexturePatchFalloffMode::CustomCurve)
		{
			Dest.FalloffCurve = CopyCurve(Source.FalloffCurve);
		}
	};

	if (HeightChannel && HeightChannelField)
	{
		Op->HeightChannel.Emplace(HeightChannelField.ToSharedRef(), FilteredDisplacementMap.ToSharedRef());
		UpdateOpTextureEntry(*HeightChannel, *Op->HeightChannel);
		Op->HeightChannel->ZeroInEncoding = HeightChannel->ZeroInEncoding;
		Op->HeightChannel->EncodingScale = HeightChannel->EncodingScale;
		Op->HeightChannel->HeightScaleWeightChannel = HeightChannel->HeightScaleWeightChannel.GetName();
	}
	for (int32 Index = 0, Num = FMath::Min(WeightChannels.Num(), WeightChannelFields.Num()); Index < Num; ++Index)
	{
		const TObjectPtr<MeshPartition::UTexturePatchWeightEntry>& WeightChannelEntry = WeightChannels[Index];
		const TSharedPtr<const FChannelFieldData>& WeightChannelField = WeightChannelFields[Index];

		if (!WeightChannelEntry || !WeightChannelField)
		{
			continue;
		}
		FTexturePatchModifierOp::FWeightEntry& Entry = Op->WeightChannels.Emplace_GetRef(WeightChannelFields[Index].ToSharedRef());
		UpdateOpTextureEntry(*WeightChannelEntry, Entry);
		Entry.WeightChannelName = WeightChannelEntry->WeightChannelName;
		Entry.bApplyHeightMinMaxBlend = WeightChannelEntry->bApplyHeightMinMaxBlend;
		Entry.HeightMinMaxBlendDistance = WeightChannelEntry->HeightMinMaxBlendDistance;
		Entry.ZeroInEncoding = WeightChannelEntry->ZeroInEncoding;
		Entry.EncodingScale = WeightChannelEntry->EncodingScale;
	}

	return Op;
}

FGuid UInstancedTexturePatchModifier::GetCodeVersionKey() const
{
	return FTexturePatchModifierOp::GetCodeVersionKey();
}

bool UInstancedTexturePatchModifier::IsTemporarilyDisabledInEditor() const
{
	return Super::IsTemporarilyDisabledInEditor() || bDisabledByCode;
}

void UInstancedTexturePatchModifier::DrawVisualization(const FSceneView* View, FPrimitiveDrawInterface* PDI) const
{
	// Same visualization as UTexturePatchModifier, drawn once per instance.
	if ((!bDrawPatchRectangle && !bDrawAffectedBox) || Instances.IsEmpty())
	{
		return;
	}

	const FColor RectangleColor = FColor::Red;
	const FColor LocalBoundsColor = FColor::Yellow;
	constexpr float RectangleThickness = 3;
	constexpr float BoundsThickness = 1;
	constexpr float DepthBias = 1;
	constexpr bool bScreenSpace = true;

	const FVector2d Coverage = GetUnscaledCoverage();
	const FBox LocalBounds(
		FVector3d(-Coverage / 2, -VerticalPatchExtentDown),
		FVector3d( Coverage / 2,  VerticalPatchExtentUp));

	// Match the transform used by CreateBackgroundOp so we draw what is actually applied.
	FTransform BaseTransform = GetComponentTransform();
	if (!bApplyComponentZScale)
	{
		FVector3d Scale = BaseTransform.GetScale3D();
		Scale.Z = 1.0;
		BaseTransform.SetScale3D(Scale);
	}

	for (int32 InstanceID = 0; InstanceID < Instances.Num(); ++InstanceID)
	{
		const FTransform PatchToWorld = BaseTransform * Instances[InstanceID];

		// Skip off-screen instances. Culls with PatchToWorld, as GetInstanceWorldspaceBounds also drops the instance's own Z scale.
		if (View)
		{
			const FBox InstanceBounds = LocalBounds.TransformBy(PatchToWorld);
			if (!View->ViewFrustum.IntersectBox(InstanceBounds.GetCenter(), InstanceBounds.GetExtent()))
			{
				continue;
			}
		}

		if (bDrawPatchRectangle)
		{
			const FVector3d Scale = PatchToWorld.GetScale3D();
			DrawRectangle(PDI, PatchToWorld.GetTranslation(), PatchToWorld.GetUnitAxis(EAxis::X), PatchToWorld.GetUnitAxis(EAxis::Y),
				RectangleColor, Coverage.X * Scale.X, Coverage.Y * Scale.Y, SDPG_Foreground,
				RectangleThickness, DepthBias, bScreenSpace);
		}

		if (bDrawAffectedBox)
		{
			DrawWireBox(PDI, PatchToWorld.ToMatrixWithScale(), LocalBounds,
				LocalBoundsColor, SDPG_World, BoundsThickness, DepthBias, bScreenSpace);
		}
	}
}

void UInstancedTexturePatchModifier::Configure(const FInstancedTexturePatchConfig& InConfig)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInstancedTexturePatchModifier::Configure);

	Modify();

	// The displacement map filtering and the vertex sampling divide by the coverage.
	constexpr double MinPatchCoverage = 1.0;
	UnscaledPatchCoverage = FVector2D(FMath::Max(InConfig.UnscaledPatchCoverage.X, MinPatchCoverage), FMath::Max(InConfig.UnscaledPatchCoverage.Y, MinPatchCoverage));
	VerticalPatchExtentUp = InConfig.VerticalPatchExtentUp;
	VerticalPatchExtentDown = InConfig.VerticalPatchExtentDown;

	// Set before UpdateAllTextureData(), the displacement map filtering depends on the tessellation mode.
	TessellationMode = InConfig.TessellationMode;
	TessellationErrorMode = InConfig.TessellationErrorMode;
	TessellationError = InConfig.TessellationError;
	MinimumEdgeLength = FMath::Max(InConfig.MinimumEdgeLength, 0.f);
	MaximumEdgeLength = FMath::Max(InConfig.MaximumEdgeLength, 0.f);
	TessellationFeatureSensitivity = FMath::Clamp(InConfig.TessellationFeatureSensitivity, 0.f, 1.f);
	bTessellationMeshRegularization = InConfig.bTessellationMeshRegularization;
	DetailAdjustmentChannelName = FChannelName(InConfig.DetailAdjustmentChannelName);

	auto ApplyChannelConfig = [](UTexturePatchEntry& Entry, const FTexturePatchChannelConfig& Config)
	{
		Entry.Modify();

		// Entries may be reused across Configure() calls: reset the settings the config doesn't cover. Curves are cleared, so detach their listeners.
		Entry.DetachCurveListeners();
		Entry.AlphaTextureAsset = nullptr;
		Entry.SoftnessParameter = 0.0;
		Entry.FalloffCurve = nullptr;
		Entry.bUseValueCurve = false;
		Entry.ValueCurve = nullptr;
		Entry.ValueCurveOffset = 0.0;
		Entry.ValueCurveScale = 1.0;

		Entry.TextureAsset = Config.Texture;
		Entry.TextureChannelIndex = FMath::Clamp(Config.TextureChannelIndex, 0, 3);
		// The config has no alpha texture: OtherAlphaChannel falls back to SelfMask.
		Entry.AlphaMode = (Config.AlphaMode == ETexturePatchAlphaMode::OtherAlphaChannel) ? ETexturePatchAlphaMode::SelfMask : Config.AlphaMode;
		Entry.AlphaChannelIndex = FMath::Clamp(Config.AlphaChannelIndex, 0, 3);
		Entry.SelfMaskTolerance = FMath::Max(Config.SelfMaskTolerance, 0.0);
		Entry.BlendMode = Config.BlendMode;
		// The config has no falloff curve: CustomCurve falls back to Smooth, as the op does without a curve.
		Entry.FalloffMode = (Config.FalloffMode == ETexturePatchFalloffMode::CustomCurve) ? ETexturePatchFalloffMode::Smooth : Config.FalloffMode;
		Entry.FalloffDistance = FMath::Max(Config.FalloffDistance, 0.f);
		Entry.CornerRadius = FMath::Max(Config.CornerRadius, 0.f);
	};

	if (!HeightChannel)
	{
		HeightChannel = NewObject<UTexturePatchHeightEntry>(this, MakeUniqueObjectName(this, UTexturePatchHeightEntry::StaticClass(), TEXT("HeightChannel")), RF_Transactional);
	}

	ApplyChannelConfig(*HeightChannel, InConfig.HeightChannel);
	HeightChannel->EncodingScale = InConfig.HeightChannel.EncodingScale;
	HeightChannel->ZeroInEncoding = InConfig.HeightChannel.ZeroInEncoding;
	HeightChannel->HeightScaleWeightChannel = FChannelName();

	// Remove extra weight entries, then create missing ones.
	for (int32 Index = InConfig.WeightChannels.Num(); Index < WeightChannels.Num(); ++Index)
	{
		if (WeightChannels[Index])
		{
			WeightChannels[Index]->DetachCurveListeners();
		}
	}

	WeightChannels.SetNum(InConfig.WeightChannels.Num());

	for (int32 Index = 0; Index < WeightChannels.Num(); ++Index)
	{
		TObjectPtr<UTexturePatchWeightEntry>& Entry = WeightChannels[Index];

		if (!Entry)
		{
			Entry = NewObject<UTexturePatchWeightEntry>(this, MakeUniqueObjectName(this, UTexturePatchWeightEntry::StaticClass(), TEXT("MegaMeshTexturePatchWeightEntry")), RF_Transactional);
		}

		const FTexturePatchChannelConfig& Config = InConfig.WeightChannels[Index];
		ApplyChannelConfig(*Entry, Config);
		Entry->EncodingScale = Config.EncodingScale;
		Entry->ZeroInEncoding = Config.ZeroInEncoding;
		Entry->WeightChannelName = FChannelName(Config.WeightChannelName);
		Entry->bApplyHeightMinMaxBlend = Config.bApplyHeightMinMaxBlend;
		Entry->HeightMinMaxBlendDistance = FMath::Max(Config.HeightMinMaxBlendDistance, 0.0);
	}

	// Coverage changes are picked up by the displacement map rebuild done when reading the height texture.
	UpdateAllTextureData();

	// Without a height texture the displacement map isn't rebuilt, don't keep the previous one around.
	if (!HeightChannelField)
	{
		FilteredDisplacementMap.Reset();
	}

	OnChanged(ComputeBounds(), EChangeType::StateChange);
}

void UInstancedTexturePatchModifier::PreEditUndo()
{
	// Listener handles aren't transacted and undo/redo can replace entries or their curves: detach from the current ones here,
	// PostEditUndo() attaches to the restored ones.
	if (HeightChannel)
	{
		HeightChannel->DetachCurveListeners();
	}

	for (UTexturePatchWeightEntry* Entry : WeightChannels)
	{
		if (Entry)
		{
			Entry->DetachCurveListeners();
		}
	}

	Super::PreEditUndo();
}

void UInstancedTexturePatchModifier::PostEditUndo()
{
	// Refreshes the texture data of the restored entries.
	Super::PostEditUndo();

	if (IsRegistered())
	{
		if (HeightChannel)
		{
			HeightChannel->AttachCurveListeners();
		}

		for (UTexturePatchWeightEntry* Entry : WeightChannels)
		{
			if (Entry)
			{
				Entry->AttachCurveListeners();
			}
		}
	}

	// Super::PostEditUndo() notifies before refreshing the texture data: notify again so the cache key uses the refreshed data.
	OnChanged(ComputeBounds(), EChangeType::StateChange);
}

void UInstancedTexturePatchModifier::AddInstances(const TArray<FVector>& InNewInstances)
{
	Instances.Reserve(Instances.Num() + InNewInstances.Num());

	TArray<FBox> NewBounds;
	for (const FVector& InstanceLocation : InNewInstances)
	{
		const int InstanceID = Instances.Emplace(InstanceLocation);
		NewBounds.Emplace(GetInstanceWorldspaceBounds(InstanceID));
	}
	OnChanged(NewBounds, EChangeType::StateChange);
}

void UInstancedTexturePatchModifier::ClearInstances()
{
	Instances.Empty();
}

FTransform UInstancedTexturePatchModifier::GetInstanceWorldspaceTransform(int InInstanceID) const
{
	const bool bValidInstanceID = Instances.IsValidIndex(InInstanceID);
	
	if (!ensure(bValidInstanceID))
	{
		return FTransform::Identity;
	}

	return GetComponentTransform() * Instances[InInstanceID];
}
FBox UInstancedTexturePatchModifier::GetInstanceWorldspaceBounds(int InInstanceID) const
{
	if (!ensure(Instances.IsValidIndex(InInstanceID)))
	{
		return {};
	}

	FVector2d Coverage = GetUnscaledCoverage();

	const float Padding = 0.2f;

	Geometry::FAxisAlignedBox3d LocalBounds(
		FVector3d(-Coverage / 2. * (1. + Padding), -VerticalPatchExtentDown),
		FVector3d( Coverage / 2. * (1. + Padding),  VerticalPatchExtentUp));

	FTransform PatchToWorld = GetComponentTransform() * Instances[InInstanceID];
	if (!bApplyComponentZScale)
	{
		FVector3d Scale = PatchToWorld.GetScale3D();
		Scale.Z = 1.0;
		PatchToWorld.SetScale3D(Scale);
	}

	FBox GlobalBounds;
	for (int i = 0; i < 8; ++i)
	{
		GlobalBounds += PatchToWorld.TransformPosition(LocalBounds.GetCorner(i));
	}

	return { GlobalBounds };
}


void UInstancedTexturePatchModifier::GatherDependencies(MeshPartition::IDependencyInterface& Dependencies) const
{
	Super::GatherDependencies(Dependencies);

	Dependencies += Instances;
}

}
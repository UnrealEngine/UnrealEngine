// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "MeshPartitionWaterModifier.h"

#include "MeshPartition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionModule.h" // FCustomVersion
#include "MeshPartitionCompiledSection.h" // MeshPartition::RegisterComponentIfOwnerRegistered
#include "MeshPartitionDependencyInterface.h"
#include "WaterBodyActor.h"
#include "WaterBodyComponent.h"
#include "WaterSplineComponent.h"
#include "WaterSplineMetadata.h"
#include "WaterTerrainComponent.h"
#include "ScopedTransaction.h"
#include "Engine/World.h"
#include "Logging/MessageLog.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/UObjectToken.h"
#include "PrimitiveDrawingUtils.h"

#define LOCTEXT_NAMESPACE "MegaMeshWaterModifier"

namespace UE::MeshPartition
{

FName UWaterModifier::InternalWaterWeightChannelName("Water_InternalBlendChannel");

namespace MeshPartitionWaterModifierLocals
{
	float GetFalloffAngleSlope(const FWaterFalloffSettings& FalloffSettings)
	{
		// Angles must be >= 1 degree, to bound falloff (and to match landscape limits)
		const float AngleDegrees = FMath::Clamp(FalloffSettings.FalloffAngle, 1.f, 90.f);
		return FMath::Abs(FMath::Tan(FMath::DegreesToRadians(AngleDegrees)));
	}

	double GetAngleFalloffWidth(const FWaterFalloffSettings& FalloffSettings, double MaxZDistance)
	{
		// Approximate the angle falloff range by its reach at the MaxZDistance height difference; falloff for deeper terrain can be clipped
		return MaxZDistance / GetFalloffAngleSlope(FalloffSettings);
	}

	void SwitchToWidthFalloff(UWaterBodyComponent& WaterBodyComponent)
	{
		WaterBodyComponent.Modify();
		WaterBodyComponent.WaterHeightmapSettings.FalloffSettings.FalloffMode = EWaterBrushFalloffMode::Width;
		FPropertyChangedEvent PropertyChangedEvent(FindFProperty<FProperty>(UWaterBodyComponent::StaticClass(), GET_MEMBER_NAME_CHECKED(UWaterBodyComponent, WaterHeightmapSettings)));
		WaterBodyComponent.PostEditChangeProperty(PropertyChangedEvent);
	}
}

UWaterModifier::UWaterModifier()
{
}

void UWaterModifier::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	const FName ParentPreviousDefaultType = TEXT("Misc");
	if (Ar.IsLoading()
		&& GetLinkerCustomVersion(UE::MeshPartition::FCustomVersion::GUID) < UE::MeshPartition::FCustomVersion::DefaultPriorityLayerSetToNone
		&& GetType() == ParentPreviousDefaultType) // Super::Serialize would set default to this
	{
		const FName PreviousModifierDefaultType = TEXT("WaterBody");
		SetType(PreviousModifierDefaultType);
	}
}

void UWaterModifier::OnRegister()
{
	Super::OnRegister();

	if (AWaterBody* WaterBodyActor = GetWaterBodyActor())
	{
		WaterBodyActor->GetOnWaterBrushActorChangedEvent().AddUObject(this, &MeshPartition::UWaterModifier::OnWaterBodyChanged);
	}
}

void UWaterModifier::OnUnregister()
{
	if (AWaterBody* WaterBodyActor = GetWaterBodyActor())
	{
		WaterBodyActor->GetOnWaterBrushActorChangedEvent().RemoveAll(this);
	}
	Super::OnUnregister();
}


TArray<FBox> UWaterModifier::ComputeBounds() const
{
	FBox Box(ForceInitToZero);

	if (const UWaterBodyComponent* WaterBodyComponent = GetWaterBodyComponent())
	{
		FBox AffectedBounds = WaterBodyComponent->CalcBounds(WaterBodyComponent->GetComponentTransform()).GetBox().ExpandBy(GetMaxFalloffDistance(*WaterBodyComponent));
		Box = AffectedBounds.ExpandBy(FVector(0.f, 0.f, MaxZDistance));
	}
	return { Box }; 
}

void UWaterModifier::GatherDependencies(MeshPartition::IDependencyInterface& Dependencies) const
{
	Super::GatherDependencies(Dependencies);

	if (!IsEnabled())
	{
		return;
	}

	const UWaterBodyComponent* WaterBodyComponent = GetWaterBodyComponent();
	Dependencies += MaxZDistance;
	Dependencies += ComputeCombinedBounds();
	Dependencies += WaterBodyComponent->GetComponentTransform();
	Dependencies += WaterBodyComponent->GetChannelDepth();

	const FWaterFalloffSettings& FalloffSettings = WaterBodyComponent->GetWaterHeightmapSettings().FalloffSettings;
	Dependencies += static_cast<uint8>(FalloffSettings.FalloffMode);
	Dependencies += FalloffSettings.FalloffAngle;
	Dependencies += FalloffSettings.FalloffWidth;
	Dependencies += FalloffSettings.EdgeOffset;

	const FWaterCurveSettings& CurveSettings = WaterBodyComponent->GetWaterCurveSettings();
	Dependencies += CurveSettings.ChannelEdgeOffset;
	Dependencies += CurveSettings.CurveRampWidth;

	for (const TPair<FName, FWaterBodyWeightmapSettings>& WeightmapSetting : WaterBodyComponent->GetLayerWeightmapSettings())
	{
		Dependencies += WeightmapSetting.Key;
		Dependencies += WeightmapSetting.Value.FalloffWidth;
		Dependencies += WeightmapSetting.Value.EdgeOffset;
	}

	if (const UWaterSplineComponent* SplineComp = GetWaterSpline())
	{
		const FSplineCurves SplineCurves = SplineComp->GetSplineCurves();
		Dependencies += SplineComp->GetComponentTransform();
		Dependencies += SplineComp->GetDefaultUpVector(ESplineCoordinateSpace::Local);
		Dependencies += SplineCurves.Position;
		Dependencies += SplineCurves.Rotation;
		Dependencies += SplineCurves.ReparamTable;
	}

	if (const UWaterSplineMetadata* WaterSplineMetadata = WaterBodyComponent->GetWaterSplineMetadata())
	{
		Dependencies += WaterSplineMetadata->RiverWidth;
		Dependencies += WaterSplineMetadata->Depth;
	}
}

double UWaterModifier::GetMaxFalloffDistance(const UWaterBodyComponent& WaterBodyComponent) const
{
	const FWaterFalloffSettings& FalloffSettings = WaterBodyComponent.GetWaterHeightmapSettings().FalloffSettings;
	const double ShapeFalloffWidth = FalloffSettings.FalloffMode == EWaterBrushFalloffMode::Angle
		? MeshPartitionWaterModifierLocals::GetAngleFalloffWidth(FalloffSettings, MaxZDistance)
		: FalloffSettings.FalloffWidth;

	double FalloffDistance = FalloffSettings.EdgeOffset + ShapeFalloffWidth;
	for (const TPair<FName, FWaterBodyWeightmapSettings>& WeightmapSetting : WaterBodyComponent.GetLayerWeightmapSettings())
	{
		// Unnamed weightmaps are skipped by the modifier ops
		if (!WeightmapSetting.Key.IsNone())
		{
			FalloffDistance = FMath::Max(FalloffDistance, WeightmapSetting.Value.FalloffWidth + WeightmapSetting.Value.EdgeOffset);
		}
	}
	// Negative edge offsets can pull the falloff inside the shape, but the shape itself is still modified
	return FMath::Max(FalloffDistance, 0.);
}

FBox UWaterModifier::ComputeLocalBounds(const UWaterBodyComponent& WaterBodyComponent) const
{
	// Matches the ComputeBounds expansion, which is in world units, so undo the component scale
	const FVector InvScale = FTransform::GetSafeScaleReciprocal(WaterBodyComponent.GetComponentScale().GetAbs());
	const double FalloffDistance = GetMaxFalloffDistance(WaterBodyComponent);
	const FVector Expansion = FVector(FalloffDistance, FalloffDistance, FalloffDistance + MaxZDistance) * InvScale;
	return WaterBodyComponent.CalcBounds(FTransform::Identity).GetBox().ExpandBy(Expansion);
}

void UWaterModifier::PostProcessSection(AActor* InSection)
{
	if (InSection->GetComponentByClass(UWaterTerrainComponent::StaticClass()) == nullptr)
	{
		UWaterTerrainComponent* TerrainComponent = NewObject<UWaterTerrainComponent>(InSection, UWaterTerrainComponent::StaticClass(), TEXT("WaterTerrainComponent"));

		InSection->AddInstanceComponent(TerrainComponent);
		TerrainComponent->OnComponentCreated();
		MeshPartition::RegisterComponentIfOwnerRegistered(TerrainComponent);
	}
}

void UWaterModifier::DrawVisualization(const FSceneView* View, FPrimitiveDrawInterface* PDI) const
{
	if (!IsEnabled())
	{
		return;
	}

	constexpr float BoundsThickness = 1;
	constexpr float DepthBias = 1;
	constexpr bool bScreenSpace = true;

	const UWaterBodyComponent* WaterBodyComponent = GetWaterBodyComponent();
	if (bDrawLocalBounds && WaterBodyComponent)
	{
		DrawWireBox(PDI, WaterBodyComponent->GetComponentTransform().ToMatrixWithScale(), ComputeLocalBounds(*WaterBodyComponent),
			FColor::Yellow, SDPG_World, BoundsThickness, DepthBias, bScreenSpace);
	}

	if (bDrawWorldBounds)
	{
		DrawWireBox(PDI, ComputeCombinedBounds(), FColor::Orange, SDPG_World, BoundsThickness, DepthBias, bScreenSpace);
	}
}

bool UWaterModifier::IsEnabled() const
{
	return GetWaterBodyComponent() ? GetWaterBodyComponent()->AffectsLandscape() : false;
}

void UWaterModifier::CheckForErrors()
{
	UWaterBodyComponent* WaterBodyComponent = GetWaterBodyComponent();
	const UWorld* World = GetWorld();
	if (WaterBodyComponent == nullptr)
	{
		FMessageLog("MapCheck").Warning()
			->AddToken(FUObjectToken::Create(this))
			->AddToken(FTextToken::Create(LOCTEXT("MapCheck_MegaMeshWaterModifier_MissingComponent", "Mega Mesh Water Modifier could not find the affecting Water Body Component!")));
	}
	else if (bWarnOnLargeAngleFalloffBounds && World && World->WorldType == EWorldType::Editor && IsEnabled()
		&& WaterBodyComponent->GetWaterHeightmapSettings().FalloffSettings.FalloffMode == EWaterBrushFalloffMode::Angle)
	{
		// Angle falloff bounds are only approximate, so flag when they extend far past the water body itself
		const FVector WaterBodySize = WaterBodyComponent->CalcBounds(WaterBodyComponent->GetComponentTransform()).GetBox().GetSize();
		const FWaterFalloffSettings& FalloffSettings = WaterBodyComponent->GetWaterHeightmapSettings().FalloffSettings;
		const double AngleFalloffDistance = FalloffSettings.EdgeOffset + MeshPartitionWaterModifierLocals::GetAngleFalloffWidth(FalloffSettings, MaxZDistance);
		if (AngleFalloffDistance > AngleFalloffBoundsWarningScale * FMath::Max(WaterBodySize.X, WaterBodySize.Y))
		{
			FMessageLog("MapCheck").Warning()
				->AddToken(FUObjectToken::Create(this))
				->AddToken(FTextToken::Create(FText::Format(LOCTEXT("MapCheck_MeshPartitionWaterModifier_AngleFalloff",
					"Water body's Angle falloff expands the modifier bounds by {0} units, which is large relative to the water body. Reduce Max Z Distance, use a steeper falloff angle, or switch to Width falloff. This warning can be adjusted or disabled with the modifier's Angle Falloff Bounds Warning Scale."),
					FText::AsNumber(FMath::RoundToInt(AngleFalloffDistance)))))
				->AddToken(FActionToken::Create(
					LOCTEXT("MapCheck_MeshPartitionWaterModifier_SwitchToWidth", "Switch to Width falloff"),
					LOCTEXT("MapCheck_MeshPartitionWaterModifier_SwitchToWidthTooltip", "Set the water body's falloff mode to Width"),
					FOnActionTokenExecuted::CreateLambda([WeakWaterBodyComponent = TWeakObjectPtr<UWaterBodyComponent>(WaterBodyComponent)]()
					{
						if (UWaterBodyComponent* PinnedWaterBodyComponent = WeakWaterBodyComponent.Get())
						{
							const FScopedTransaction Transaction(LOCTEXT("SwitchToWidthFalloffTransaction", "Switch Water Body to Width Falloff"));
							MeshPartitionWaterModifierLocals::SwitchToWidthFalloff(*PinnedWaterBodyComponent);
						}
					})));
		}
	}

	Super::CheckForErrors();
}

UWaterBodyComponent* UWaterModifier::GetWaterBodyComponent() const
{
	if (AWaterBody* WaterBodyActor = GetWaterBodyActor())
	{
		return WaterBodyActor->GetWaterBodyComponent();
	}
	return nullptr;
}

AWaterBody* UWaterModifier::GetWaterBodyActor() const
{
	return GetOwner<AWaterBody>();
}

UWaterSplineComponent* UWaterModifier::GetWaterSpline() const
{
	if (const UWaterBodyComponent* WaterBodyComponent = GetWaterBodyComponent())
	{
		return WaterBodyComponent->GetWaterSpline();
	}
	return nullptr;
}

void UWaterModifier::OnWaterBodyChanged(const IWaterBrushActorInterface::FWaterBrushActorChangedEventParams& OnBrushActorChanged)
{
	if (OnBrushActorChanged.WaterBrushActor != GetWaterBodyActor())
	{
		return;
	}

	// Refresh the drawn bounds on any water body change, even when the modifier doesn't affect terrain
	if (ShouldDrawBoundingBox())
	{
		UpdateBounds();
		MarkRenderStateDirty();
	}

	if (!IsEnabled())
	{
		return;
	}
	
	if (OnBrushActorChanged.PropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive)
	{
		OnChanged(ComputeBounds(), UE::MeshPartition::EChangeType::StateChange);
	}
}

float UWaterModifier::CalculateVertexFalloffHeight(float& InOutInternalBlendWeight, bool bIsInside, float WaterHeight, float DistanceFromSpline, float TargetDepth, float MeshZ, const FWaterBodyHeightmapSettings& HeightmapSettings, const FWaterCurveSettings& CurveSettings)
{
	float TargetHeight = 0;
	float TargetInternalWeight = 0;
	float SourceInternalWeight = InOutInternalBlendWeight;
	
	// Find the target water height and weight depending on whether we're inside or outside of the water shape
	if (bIsInside)
	{
		const double Alpha = FMath::Clamp((DistanceFromSpline - CurveSettings.ChannelEdgeOffset) / CurveSettings.CurveRampWidth, 0., 1.0);

		TargetHeight = FMath::Lerp(WaterHeight, WaterHeight - TargetDepth, Alpha);
		// Inside the water, the weight is above 1
		TargetInternalWeight = 1.f + Alpha;
	}
	else
	{
		float FalloffDistance = 0.f;
		if (HeightmapSettings.FalloffSettings.FalloffMode == EWaterBrushFalloffMode::Angle)
		{
			FalloffDistance = FMath::Abs(WaterHeight - MeshZ) / MeshPartitionWaterModifierLocals::GetFalloffAngleSlope(HeightmapSettings.FalloffSettings);
		}
		else
		{
			FalloffDistance = HeightmapSettings.FalloffSettings.FalloffWidth;
		}

		const double Alpha = FMath::Clamp((DistanceFromSpline - HeightmapSettings.FalloffSettings.EdgeOffset) / FalloffDistance, 0., 1.0);

		TargetHeight = WaterHeight;
		// Outside the water, the weight falls off to 0
		TargetInternalWeight = 1.f-Alpha;
	}
	
	// start at the min of terrain and water target height
	float ResultHeight = FMath::Min(TargetHeight, MeshZ);

	// if we're in the outer-blend of old water, blend toward the new water's target height
	if (SourceInternalWeight < 1.f)
	{
		ResultHeight = FMath::Lerp(ResultHeight, TargetHeight, 1.f - SourceInternalWeight);
	}
	// if we're in the outer-blend of new water, blend toward previous landscape height
	if (TargetInternalWeight < 1.f)
	{
		ResultHeight = FMath::Lerp(ResultHeight, MeshZ, 1.f - TargetInternalWeight);
	}

	InOutInternalBlendWeight = FMath::Max(SourceInternalWeight, TargetInternalWeight);
	return ResultHeight;
}

float UWaterModifier::CalculateVertexWeight(bool bIsInside, float DistanceFromSpline, const FWaterBodyWeightmapSettings& WeightmapSettings)
{
	// Note: Not currently using WeightmapSettings's FinalOpacity, Midpoint, ModulationTexture, etc
	return (bIsInside ? 1.f : 1.f - FMath::Clamp((DistanceFromSpline - WeightmapSettings.EdgeOffset) / WeightmapSettings.FalloffWidth, 0.f, 1.f));
}

void UWaterModifier::RegisterWaterWeightmaps(const TMap<FName, FWaterBodyWeightmapSettings>& WeightMaps, FInstanceInfo& Instance)
{
	Instance.UsedChannels.Emplace(InternalWaterWeightChannelName);
	Instance.ReadViewComponents |= EMeshViewComponents::VertexAttributeWeight;
	Instance.WriteViewComponents |= EMeshViewComponents::VertexAttributeWeight;

	for (const TPair<FName, FWaterBodyWeightmapSettings>& WeightChannelEntry : WeightMaps)
	{
		if (!WeightChannelEntry.Key.IsNone())
		{
			Instance.UsedChannels.Emplace(WeightChannelEntry.Key);
		}
	}
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modifiers/MeshPartitionNoiseModifier.h"

#include "MathUtil.h"
#include "MeshPartitionModule.h" // FCustomVersion
#include "PrimitiveDrawingUtils.h"
#include "Math/UnrealMathUtility.h"

namespace UE::MeshPartition
{
namespace MegaMeshNoiseModifierLocals
{

template <typename T>
inline T FallOff1D(const T Value, const T FallOffDist)
{
	ensure(Value <= T(1));
	ensure(Value >= T(0));

	if (Value < FallOffDist)
	{
		return FMath::SmoothStep(0., FallOffDist, Value);
	}
	else if (Value > T(1) - FallOffDist)
	{
		return FMath::SmoothStep(0., FallOffDist, (T(1) - Value));
	}

	return T(1.);
}

Geometry::EFBMMode ToGeometryFBMMode(const MeshPartition::EFBMMode InFBMMode)
{
	switch (InFBMMode)
	{
	case MeshPartition::EFBMMode::Standard:
		return Geometry::EFBMMode::Standard;
	case MeshPartition::EFBMMode::Turbulent:
		return Geometry::EFBMMode::Turbulent;
	case MeshPartition::EFBMMode::Ridge:
		return Geometry::EFBMMode::Ridge;
	default:
		check(false);
		return Geometry::EFBMMode::Standard;
	}
}

struct FFBMParams
{
	int32 Octaves;
	double Lacunarity;
	double Gain;
	double Smoothness;
	double Gamma;
};

// Script writes bypass the properties' ClampMin / ClampMax metadata. Keep these ranges in sync with it.
FFBMParams ClampFBMParams(const int32 InOctaves, const double InLacunarity, const double InGain, const double InSmoothness, const double InGamma)
{
	return {
		FMath::Clamp(InOctaves, 1, 16),
		FMath::Max(InLacunarity, 1.),
		FMath::Clamp(InGain, 0.1, 1.),
		FMath::Clamp(InSmoothness, 0., 1.),
		FMath::Clamp(InGamma, 0.2, 16.)
	};
}

class FNoiseBackgroundOp : public MeshPartition::IModifierBackgroundOp
{
public:
	FNoiseBackgroundOp(const FName& InOperationName)
		: MeshPartition::IModifierBackgroundOp(InOperationName)
	{ }
	
	virtual void GetInstancesInBounds(const FBox& InBounds, TArray<FInstanceInfo>& OutInstanceInfos) const override;

	virtual void ApplyModifications(MeshPartition::FMeshView& InMeshView, const FTransform3d& InTransform,
		const FInstanceInfo& InInstanceDesc) const override;

	Geometry::FAxisAlignedBox3d GetLocalCoverage() const
	{
		return Geometry::FAxisAlignedBox3d(-UnscaledCoverage / 2., UnscaledCoverage / 2.);
	}

	// Generate a new random guid before submitting any code changes to the op
	static FGuid GetCodeVersionKey()
	{
		static constexpr FGuid VersionKey(TEXT("c7b520cb-570e-419f-a3b4-3eceef5ebf25"));
		return VersionKey;
	}

	// Set to true whenever iterating on code changes to prevent any builds including this modifier being picked up by ddc
	// and poisoning the cache/generating lots of unused intermediate data.
	virtual bool DisableDDCWrite() const override { return false; }

	FBox GlobalBounds;
	FTransform ComponentTransform;

	FVector3d UnscaledCoverage;
	FVector2D NoiseTranslate;
	FVector2D NoiseFrequency;
	double NoiseRotation;
	MeshPartition::ENoiseModifierType DisplacementType;
	MeshPartition::ENoiseParameterization ParametrizationType;
	MeshPartition::EFBMMode FBMMode;
	double Intensity;
	double Falloff;
	FFBMParams FBMParams;
	bool bWriteToWeightChannel;
	FName WeightChannelName;
};

void FNoiseBackgroundOp::GetInstancesInBounds(const FBox& InBounds, TArray<FInstanceInfo>& OutInstanceInfos) const
{
	if (GlobalBounds.Intersect(InBounds))
	{
		FInstanceInfo InstanceInfo;

		// we want to both read and write vertex positions
		InstanceInfo.ReadViewComponents = EMeshViewComponents::VertexPos;
		InstanceInfo.WriteViewComponents = EMeshViewComponents::VertexPos;
		InstanceInfo.Bounds = GlobalBounds;
		InstanceInfo.InstanceID = 0;
		
		if (bWriteToWeightChannel && !WeightChannelName.IsNone())
		{
			InstanceInfo.ReadViewComponents |= EMeshViewComponents::VertexAttributeWeight;
			InstanceInfo.WriteViewComponents |= EMeshViewComponents::VertexAttributeWeight;
			InstanceInfo.UsedChannels.Emplace(WeightChannelName);
		}

		OutInstanceInfos.Add(MoveTemp(InstanceInfo));
	}
}

void FNoiseBackgroundOp::ApplyModifications(MeshPartition::FMeshView& InMeshView, const FTransform3d& InTransform, const FInstanceInfo& InInstanceDesc) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::UNoiseModifier::ApplyModifications);

	// local to world
	const Geometry::FAxisAlignedBox3d LocalBounds = GetLocalCoverage();

	const Geometry::EFBMMode FBMNoiseMode = MegaMeshNoiseModifierLocals::ToGeometryFBMMode(FBMMode);

	for (int VertexIndex = 0; VertexIndex < InMeshView.VertexCount(); ++VertexIndex)
	{
		// vertex coordinates in local space of mesh
		FVector3d MeshVertex = InMeshView.GetVertexPos(VertexIndex);

		// world space position
		FVector3d WorldOriginalVertPosition = InTransform.TransformPosition(MeshVertex);

		FVector3d PatchLocalVertPosition = ComponentTransform.InverseTransformPosition(WorldOriginalVertPosition);

		if (!LocalBounds.Contains(PatchLocalVertPosition))
		{
			// Vertex is outside of patch
			continue;
		}

		const FVector2d PatchUV = FVector2d(PatchLocalVertPosition.X / UnscaledCoverage.X,
			PatchLocalVertPosition.Y / UnscaledCoverage.Y);

		// magnitude of offset to apply in component-local Z direction
		double TotalOffset{ 0. };

		const double NoiseRotationRad = FMath::DegreesToRadians(NoiseRotation);
		Geometry::FMatrix2d Rotate{ FMath::Cos(NoiseRotationRad), -FMath::Sin(NoiseRotationRad), FMath::Sin(NoiseRotationRad), FMath::Cos(NoiseRotationRad) };

		// untransformed 
		FVector2d NoiseST = ParametrizationType == MeshPartition::ENoiseParameterization::World ?
			FVector2d(WorldOriginalVertPosition.X, WorldOriginalVertPosition.Y) :
			PatchUV;

		// transform
		NoiseST = NoiseTranslate + Rotate * NoiseST * NoiseFrequency;

		if (DisplacementType == MeshPartition::ENoiseModifierType::SineWave)
		{
			TotalOffset += FMath::Sin(NoiseST.X) * FMath::Sin(NoiseST.Y);
		}
		else if (DisplacementType == MeshPartition::ENoiseModifierType::FBmNoise)
		{
			TotalOffset = Geometry::FractalBrownianMotionNoise(FBMNoiseMode, static_cast<uint32>(FBMParams.Octaves), NoiseST, FBMParams.Lacunarity, FBMParams.Gain, FBMParams.Smoothness, FBMParams.Gamma);
		}

		// Relative distance towards the boundary of the rectangular modifier region.
		const double FallOffDist = 0.5 * FMath::Clamp(Falloff, 0., 1.);

		// Apply falloff  
		TotalOffset *= MegaMeshNoiseModifierLocals::FallOff1D(FMath::Clamp(PatchUV.X + 0.5, 0., 1.), FallOffDist) * MegaMeshNoiseModifierLocals::FallOff1D(FMath::Clamp(PatchUV.Y + 0.5, 0., 1.), FallOffDist);

		if (bWriteToWeightChannel && !WeightChannelName.IsNone())
		{
			// \todo assuming that weights outside [0,1] are allowed and correspondingly handled in the material
			InMeshView.SetVertexAttributeWeight(WeightChannelName, VertexIndex, TotalOffset);
		}

		PatchLocalVertPosition.Z += Intensity * TotalOffset;

		const FVector3d NewVertWorldPosition = ComponentTransform.TransformPosition(PatchLocalVertPosition);
		InMeshView.SetVertexPos(VertexIndex, InTransform.InverseTransformPosition(NewVertWorldPosition));
	}
}

} // UE::MeshPartition::Private

UNoiseModifier::UNoiseModifier()
{
}

void UNoiseModifier::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	const FName ParentPreviousDefaultType = TEXT("Misc");
	if (Ar.IsLoading()
		&& GetLinkerCustomVersion(UE::MeshPartition::FCustomVersion::GUID) < UE::MeshPartition::FCustomVersion::DefaultPriorityLayerSetToNone
		&& GetType() == ParentPreviousDefaultType) // Super::Serialize would set default to this
	{
		const FName PreviousModifierDefaultType = TEXT("Noise");
		SetType(PreviousModifierDefaultType);
	}
}

TArray<FBox> UNoiseModifier::ComputeBounds() const
{
	Geometry::FAxisAlignedBox3d Coverage = GetLocalCoverage();

	const MegaMeshNoiseModifierLocals::FFBMParams FBMParams = MegaMeshNoiseModifierLocals::ClampFBMParams(FBMOctaves, FBMLacunarity, FBMGain, FBMSmoothness, FBMGamma);

	// Vertices inside the coverage move along local Z by up to this distance.
	const double MaxNoiseOffset = (DisplacementType == MeshPartition::ENoiseModifierType::SineWave)
		? 1.
		: Geometry::FractalBrownianMotionNoiseMaxMagnitude(MegaMeshNoiseModifierLocals::ToGeometryFBMMode(FBMMode), static_cast<uint32>(FBMParams.Octaves), FBMParams.Gain, FBMParams.Smoothness, FBMParams.Gamma);
	const double MaxDisplacement = FMath::Abs(Intensity) * MaxNoiseOffset;
	Coverage.Min.Z -= MaxDisplacement;
	Coverage.Max.Z += MaxDisplacement;

	return { FBox(Geometry::FAxisAlignedBox3d(Coverage, GetComponentTransform())) };
}

TSharedPtr<const MeshPartition::IModifierBackgroundOp> UNoiseModifier::CreateBackgroundOp(const MeshPartition::EBuildType InBuildType) const
{
	TSharedPtr<MegaMeshNoiseModifierLocals::FNoiseBackgroundOp> Op = MakeShared<MegaMeshNoiseModifierLocals::FNoiseBackgroundOp>(GetFName());
	
	Op->GlobalBounds = ComputeCombinedBounds();
	Op->ComponentTransform = GetComponentTransform();
	Op->UnscaledCoverage = UnscaledCoverage;
	Op->NoiseTranslate = NoiseTranslate;
	Op->NoiseFrequency = NoiseFrequency;
	Op->NoiseRotation = NoiseRotation;
	Op->DisplacementType = DisplacementType;
	Op->ParametrizationType = ParametrizationType;
	Op->FBMMode = FBMMode;
	Op->Intensity = Intensity;
	Op->Falloff = Falloff;
	Op->FBMParams = MegaMeshNoiseModifierLocals::ClampFBMParams(FBMOctaves, FBMLacunarity, FBMGain, FBMSmoothness, FBMGamma);
	Op->bWriteToWeightChannel = bWriteToWeightChannel;
	Op->WeightChannelName = WeightChannelName;
	
	return Op;
}

void UNoiseModifier::DrawVisualization(const FSceneView* View, FPrimitiveDrawInterface* PDI) const
{
	if (!ShouldRender())
		return;

	const FColor RectangleColor = FColor::Red;
	const FColor LocalBoundsColor = FColor::Yellow;
	const FColor GlobalBoundsColor = FColor::Orange;
	const float RectangleThickness = 3;
	const float BoundsThickness = 1;
	const float DepthBias = 1;
	const bool bScreenSpace = true;

	FTransform PatchToWorld = GetComponentTransform();
	if (bDrawPatchRectangle)
	{
		DrawRectangle(PDI, PatchToWorld.GetTranslation(), PatchToWorld.GetUnitAxis(EAxis::X), PatchToWorld.GetUnitAxis(EAxis::Y),
			RectangleColor, UnscaledCoverage.X * PatchToWorld.GetScale3D().X, UnscaledCoverage.Y * PatchToWorld.GetScale3D().Y, SDPG_Foreground,
			RectangleThickness, DepthBias, bScreenSpace);
	}

	if (bDrawAffectedBox)
	{
		Geometry::FAxisAlignedBox3d LocalCoverage = GetLocalCoverage();

		FBox LocalBounds(LocalCoverage.Min, LocalCoverage.Max);
        
		DrawWireBox(PDI, PatchToWorld.ToMatrixWithScale(), LocalBounds,
			LocalBoundsColor, SDPG_World, BoundsThickness, DepthBias, bScreenSpace);
	}
}

FGuid UNoiseModifier::GetCodeVersionKey() const
{
	return MegaMeshNoiseModifierLocals::FNoiseBackgroundOp::GetCodeVersionKey();
}
} // namespace UE::MeshPartition
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modifiers/MeshPartitionWeightUtilityModifier.h"
#include "Async/ParallelFor.h"
#include "VectorUtil.h"


namespace UE::MeshPartition
{
namespace MegaMeshWeightUtilityModifierLocals
{
	class FBackgroundOp : public MeshPartition::IModifierBackgroundOp
	{
	public:
		FBackgroundOp(const FName& InOperationName) : MeshPartition::IModifierBackgroundOp(InOperationName) {}

		FBox GlobalBounds;
		FVector WorldLocation = FVector::ZeroVector;
		FTransform ComponentTransform;
	
		FName WeightChannelName;
		float Radius;
		float Falloff;
		float InnerValue;
		float OuterValue;
		bool  bCosineWeighted;
	
		virtual void GetInstancesInBounds(const FBox& InBounds, TArray<FInstanceInfo>& OutInstanceInfos) const override;
		virtual void ApplyModifications(MeshPartition::FMeshView& InMeshView, const FTransform3d& InTransform,
			const FInstanceInfo& InInstanceDesc) const override;
	
		// Generate a new random guid before submitting any code changes to the op
		static FGuid GetCodeVersionKey()
		{
			static constexpr FGuid VersionKey(TEXT("3b9e2d71-5c48-4f0a-a6e3-91d7c2b8f05e"));
			return VersionKey;
		}

		// Set to true whenever iterating on code changes to prevent any builds including this modifier being picked up by ddc
		// and poisoning the cache/generating lots of unused intermediate data.
		virtual bool DisableDDCWrite() const override { return false; }
	};
} // end namespace MegaMeshWeightUtilityModifierLocals

UWeightUtilityModifier::UWeightUtilityModifier()
{
	static const FName Name= TEXT("WeightUtility");
	MeshPartition::UModifierComponent::SetType(Name);
}

TArray<FBox> UWeightUtilityModifier::ComputeBounds() const
{
	const FVector PatchLocation = GetComponentLocation();
	return { FBox(PatchLocation - FVector(Radius + Falloff, Radius + Falloff, MaxZDistance / 2.f), PatchLocation + FVector(Radius + Falloff, Radius + Falloff, MaxZDistance / 2.f)) };
}

void MegaMeshWeightUtilityModifierLocals::FBackgroundOp::GetInstancesInBounds(const FBox& InBounds, TArray<FInstanceInfo>& OutInstanceInfos) const
{
	AddDefaultInstanceIfIntersects(GlobalBounds, InBounds, OutInstanceInfos);

	
	if (!WeightChannelName.IsNone() && !OutInstanceInfos.IsEmpty())
	{
		OutInstanceInfos[0].ReadViewComponents  |= EMeshViewComponents::VertexPos;
		if (bCosineWeighted)
		{
			OutInstanceInfos[0].ReadViewComponents |= EMeshViewComponents::VertexNormals;
		}
		OutInstanceInfos[0].ReadViewComponents  |= EMeshViewComponents::VertexAttributeWeight;
		OutInstanceInfos[0].WriteViewComponents |= EMeshViewComponents::VertexAttributeWeight;
		OutInstanceInfos[0].UsedChannels.Emplace(WeightChannelName);
	}
}

TSharedPtr<const MeshPartition::IModifierBackgroundOp> UWeightUtilityModifier::CreateBackgroundOp(const MeshPartition::EBuildType InBuildType) const
{
	using namespace MegaMeshWeightUtilityModifierLocals;

	TSharedPtr<FBackgroundOp> Op = MakeShared<FBackgroundOp>(GetFName());
	Op->GlobalBounds = ComputeCombinedBounds();
	Op->WorldLocation = GetComponentLocation();
	Op->ComponentTransform = GetComponentTransform();
	Op->WeightChannelName = WeightChannelName;
	Op->Radius = Radius;
	Op->Falloff = Falloff;
	Op->InnerValue = InnerValue;
	Op->OuterValue = OuterValue;
	Op->bCosineWeighted = bCosineWeighted;

	return Op;
}

FGuid UWeightUtilityModifier::GetCodeVersionKey() const
{
	return MegaMeshWeightUtilityModifierLocals::FBackgroundOp::GetCodeVersionKey();
}

void MegaMeshWeightUtilityModifierLocals::FBackgroundOp::ApplyModifications(MeshPartition::FMeshView& InMeshView, const FTransform3d& InTransform, const FInstanceInfo& InInstanceDesc) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::UWeightUtilityModifier::ApplyModifications);

	if (WeightChannelName.IsNone())
	{
		return;
	}

	const FVector MeshSpaceLocation = InTransform.InverseTransformPosition(WorldLocation);

	ParallelFor(InMeshView.VertexCount(), [this, &InMeshView, &InTransform, &MeshSpaceLocation](int32 VertexIndex)
	{
		const FVector3d MeshVertex = InMeshView.GetVertexPos(VertexIndex);
		const double Distance = FVector2D::Distance(FVector2D(MeshVertex), FVector2D(MeshSpaceLocation));

		const float FalloffWeight = FMath::SmoothStep<float>(Radius, Radius + Falloff, Distance);
		
		float Weight = (1.f - FalloffWeight) * InnerValue + FalloffWeight * OuterValue;
		
		if (bCosineWeighted)
		{
			const FVector3d MeshNormal = FVector3d(InMeshView.GetVertexNormal(VertexIndex));
			// Leave vertices with no triangle fully inside the view unchanged.
			if (MeshNormal.IsZero())
			{
				return;
			}
			const FVector3d MeshNormalWorld = Geometry::VectorUtil::TransformNormal(InTransform, MeshNormal);
			const FVector3d MeshNormalPatch = Geometry::VectorUtil::InverseTransformNormal(ComponentTransform, MeshNormalWorld);

			const double Cosine = Geometry::Normalized(MeshNormalPatch)[2];

			Weight *= FMath::Max(0., Cosine);
		}

		InMeshView.SetVertexAttributeWeight(WeightChannelName, VertexIndex, Weight);
	});
}

void UWeightUtilityModifier::GatherDependencies(MeshPartition::IDependencyInterface& Dependencies) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UWeightUtilityModifier::GatherDependencies);

	Super::GatherDependencies(Dependencies);

	Dependencies += Radius;
	Dependencies += Falloff;
	Dependencies += MaxZDistance;
	Dependencies += WeightChannelName;
}
} // namespace UE::MeshPartition
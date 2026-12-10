// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PhysicsAssetStateRenderableType.h"

#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dataflow/DataflowEngineUtil.h"
#include "Dataflow/DataflowRenderingViewMode.h"
#include "DataflowRendering/DataflowRenderableComponents.h"
#include "DataflowRendering/DataflowRenderableType.h"
#include "DataflowRendering/DataflowRenderableTypeInstance.h"
#include "DataflowRendering/DataflowRenderableTypeRegistry.h"
#include "DataflowRendering/DataflowRenderableTypeUtils.h"
#include "Drawing/LineSetComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PhysicsAssetDataflowState.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "ReferenceSkeleton.h"

UDataflowPhysicsAssetStateRenderSettings::UDataflowPhysicsAssetStateRenderSettings(const FObjectInitializer& ObjectInitializer)
{
	// Translucent solid shapes over the mesh, the way the Physics Asset Editor presents bodies.
	ColorSettings.Color = FLinearColor(0.3f, 0.6f, 1.0f);
	ColorSettings.bWireframe = false;
	ColorSettings.Transparency = 0.4f;
}

namespace UE::Chaos::RigidAsset
{
namespace
{

static UMaterialInstanceDynamic* CreateMaterialInstance(UObject* Owner, const UDataflowPhysicsAssetStateRenderSettings* Settings)
{
	UMaterialInterface* Material = Settings && Settings->ColorSettings.bWireframe
		? UE::Dataflow::RenderMaterial::GetDataflowColorWireframeMaterial()
		: UE::Dataflow::RenderMaterial::GetDataflowColorMaterial();
	if (!Material)
	{
		return nullptr;
	}

	UMaterialInstanceDynamic* MaterialInstance = UMaterialInstanceDynamic::Create(Material, Owner);
	if (MaterialInstance)
	{
		static const FName ColorParameterName("Color");
		static const FName TransparencyParameterName("Transparency");
		MaterialInstance->SetVectorParameterValue(ColorParameterName, Settings ? Settings->ColorSettings.Color : FLinearColor::White);
		MaterialInstance->SetScalarParameterValue(TransparencyParameterName, Settings ? Settings->ColorSettings.Transparency : 0.f);
	}
	return MaterialInstance;
}

} // anonymous namespace

class FPhysicsAssetStateSurfaceRenderableType : public UE::Dataflow::IRenderableType
{
	UE_DATAFLOW_IRENDERABLE_PRIMARY_TYPE(FPhysicsAssetDataflowState, State);
	UE_DATAFLOW_IRENDERABLE_RENDER_GROUP(Surface);
	UE_DATAFLOW_IRENDERABLE_VIEW_MODE(UE::Dataflow::FDataflowConstruction3DViewMode);
	UE_DATAFLOW_IRENDERABLE_SETTINGS(UDataflowPhysicsAssetStateRenderSettings);

	virtual void GetPrimitiveComponents(const UE::Dataflow::FRenderableTypeInstance& Instance, UE::Dataflow::FRenderableComponents& OutComponents) const override
	{
		const UDataflowPhysicsAssetStateRenderSettings* Settings = Instance.GetTypedRenderSettings<UDataflowPhysicsAssetStateRenderSettings>();

		// Held by value: the accessor's fallback is a defaulted temporary argument, so binding a
		// reference to it dangles the moment this statement ends. The state is copy-on-write, so the
		// copy is cheap.
		const FPhysicsAssetDataflowState AssetState = GetState(Instance);
		if (!AssetState.HasData())
		{
			return;
		}

		USkeletalMesh* const Mesh = AssetState.GetMesh();
		if (!Mesh)
		{
			return;
		}

		static const FName BaseParentName(TEXT("PhysicsAssetState"));
		UPrimitiveComponent* ParentComponent = OutComponents.AddNewComponent<UStaticMeshComponent>(BaseParentName);
		if (!ParentComponent)
		{
			return;
		}

		if (!Settings || Settings->bShowSkeletalMesh)
		{
			static const FName PreviewMeshName(TEXT("PreviewMesh"));
			if (USkeletalMeshComponent* const MeshComponent = OutComponents.AddNewComponent<USkeletalMeshComponent>(PreviewMeshName, ParentComponent))
			{
				// The shapes below are placed with reference-skeleton transforms, so the surface has
				// to stay in the reference pose. No anim instance is created here, but a mesh with a
				// post-process graph would still deform away from it.
				MeshComponent->SetSkeletalMesh(Mesh);
				MeshComponent->SetDisablePostProcessBlueprint(true);
			}
		}

		UMaterialInstanceDynamic* MaterialInstance = CreateMaterialInstance(ParentComponent, Settings);

		const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();

		int32 ShapeCounter = 0;
		for (const TObjectPtr<const USkeletalBodySetup> Body : AssetState.GetBodies())
		{
			if (!Body)
			{
				continue;
			}

			const int32 BoneIndex = RefSkeleton.FindBoneIndex(Body->BoneName);
			if (BoneIndex == INDEX_NONE)
			{
				continue;
			}

			UE::Dataflow::RenderGeometry::AddAggGeomComponents(
				Body->AggGeom, RefSkeleton.GetBoneAbsoluteTransform(BoneIndex), Body->BoneName,
				OutComponents, ParentComponent, MaterialInstance, ShapeCounter);
		}

		if (!Settings || Settings->bShowConstraints)
		{
			const float DrawSize = Settings ? Settings->ConstraintDrawSize : 10.0f;

			TArray<FRenderableLine> ConstraintLines;
			for (const TObjectPtr<UPhysicsConstraintTemplate>& Constraint : AssetState.Constraints)
			{
				if (!Constraint)
				{
					continue;
				}
				const int32 ChildBone = RefSkeleton.FindBoneIndex(Constraint->DefaultInstance.ConstraintBone1);
				const int32 ParentBone = RefSkeleton.FindBoneIndex(Constraint->DefaultInstance.ConstraintBone2);
				if (ChildBone != INDEX_NONE && ParentBone != INDEX_NONE)
				{
					UE::Dataflow::RenderGeometry::AddConstraintLines(Constraint->DefaultInstance,
						RefSkeleton.GetBoneAbsoluteTransform(ChildBone), RefSkeleton.GetBoneAbsoluteTransform(ParentBone), DrawSize, ConstraintLines);
				}
			}

			static const FName ConstraintsName(TEXT("Constraints"));
			UE::Dataflow::RenderGeometry::AddOverlaidLineSetComponent(ConstraintLines, ConstraintsName, OutComponents, ParentComponent);
		}
	}
};

void RegisterPhysicsAssetStateRenderableTypes()
{
	UE_DATAFLOW_REGISTER_RENDERABLE_TYPE(FPhysicsAssetStateSurfaceRenderableType);
}

} // namespace UE::Chaos::RigidAsset

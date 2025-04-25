// Copyright Epic Games, Inc. All Rights Reserved.

#include "MorphTargetVertexSculptTool.h"

#include "ContextObjectStore.h"
#include "ToolBuilderUtil.h"
#include "InteractiveToolManager.h"
#include "ModelingToolTargetUtil.h"
#include "ToolTargetManager.h"
#include "StaticMeshAttributes.h"
#include "Engine/SkeletalMesh.h"
#include "Components/SkeletalMeshComponent.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "DynamicMeshToMeshDescription.h"
#include "IPersonaEditorModeManager.h"
#include "PersonaModule.h"
#include "SkeletalMeshMorphTargetBackedTarget.h"
#include "SkeletalMeshOperations.h"
#include "BaseGizmos/BrushStampIndicator.h"
#include "TargetInterfaces/DynamicMeshCommitter.h"
#include "TargetInterfaces/DynamicMeshProvider.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "AnimationRuntime.h"
#include "SkeletalMeshAttributes.h"

#define LOCTEXT_NAMESPACE "MorphTargetVertexSculptTool"


UMeshSurfacePointTool* UMorphTargetVertexSculptToolBuilder::CreateNewTool(const FToolBuilderState& SceneState) const
{
	UMorphTargetVertexSculptTool* MorphTargetEditorTool = NewObject<UMorphTargetVertexSculptTool>(SceneState.ToolManager);
	MorphTargetEditorTool->SetWorld(SceneState.World);
	return MorphTargetEditorTool;
}

const FToolTargetTypeRequirements& UMorphTargetVertexSculptToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements ToolRequirements({
		UMaterialProvider::StaticClass(),
		UDynamicMeshProvider::StaticClass(),
		UDynamicMeshCommitter::StaticClass(),
		USceneComponentBackedTarget::StaticClass(),
		USkeletalMeshMorphTargetBackedTarget::StaticClass(),
	});

	return ToolRequirements;
}


void UMorphTargetVertexSculptTool::Setup()
{
	SetupMorphEditingToolCommon();
	
	// Setup Vertex Sculpt Tool
	Super::Setup();

	MorphTargetBackedTarget = Cast<ISkeletalMeshMorphTargetBackedTarget>(GetTarget());

	SymmetryProperties->bSymmetryCanBeEnabled = false;

	OnToolMeshChangedDelegate = DynamicMeshComponent->OnMeshRegionChanged.AddUObject(this, &UMorphTargetVertexSculptTool::OnToolMeshChanged);

	UPrimitiveComponent* Component = Cast<IPrimitiveComponentBackedTarget>(GetTarget())->GetOwnerComponent();
	USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(Component);
	
	ToolMeshDescription = *SkeletalMeshComponent->GetSkeletalMeshAsset()->GetMeshDescription(LodIndex0);

	// Pre compact the mesh description to avoid compacting one every frame
	if (ToolMeshDescription.NeedsCompact())
	{
		FElementIDRemappings Remappings;
		ToolMeshDescription.Compact(Remappings);
	}
	else
	{
		// Make sure indexers are built before entering parallel work
		ToolMeshDescription.BuildVertexIndexers();
	}
	
	InitializeCache();
}

void UMorphTargetVertexSculptTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (DynamicMeshComponent != nullptr)
	{
		DynamicMeshComponent->OnMeshChanged.Remove(OnDynamicMeshComponentChangedHandle);
	}
	
	UpdateCacheIfNeeded();
	
	MorphTargetBackedTarget->SetEditingMorphTargetName(EditorToolProperties->GetEditingMorphTargetName());
	MorphTargetBackedTarget->SetDataToCommit(&CachedDelta);
	
	Super::Shutdown(ShutdownType);

	ShutdownMorphEditingToolCommon();	
}

void UMorphTargetVertexSculptTool::OnTick(float DeltaTime)
{
	if (UPersonaEditorModeManagerContext* PersonaModeManagerContext = GetToolManager()->GetContextObjectStore()->FindContext<UPersonaEditorModeManagerContext>())
	{
		if (!PersonaModeManagerContext->GetPersonaEditorModeManager()->IsModeActive(FPersonaEditModes::SkeletonSelection))
		{
			PersonaModeManagerContext->GetPersonaEditorModeManager()->ActivateMode(FPersonaEditModes::SkeletonSelection);	
		}
	}

	Super::OnTick(DeltaTime);

	if (InStroke())
	{
		bCached = false;
	}
	else 
	{
		PoseToolMesh();		
	}
}

void UMorphTargetVertexSculptTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	Super::OnPropertyModified(PropertySet, Property);

	if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMorphTargetEditingToolProperties, NewMorphTargetName))
	{
		EditorToolProperties->NewMorphTargetName = MorphTargetBackedTarget->GetValidNameForNewMorphTarget(EditorToolProperties->NewMorphTargetName);
	}
	else if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMorphTargetEditingToolProperties, Operation))
	{
		if (EditorToolProperties->Operation == EMorphTargetEditorOperation::Edit)
		{
			if (EditorToolProperties->GetMorphTargetNames().Num() == 0)
			{
				EditorToolProperties->Operation = EMorphTargetEditorOperation::New;
			}
		}
	}
}

void UMorphTargetVertexSculptTool::OnToolMeshChanged(UDynamicMeshComponent* Component, const FMeshRegionChangeBase* Change, bool bRevert)
{
	if (bRevert)
	{
		bCached = false;
		UpdateCacheIfNeeded();
	}
}


void UMorphTargetVertexSculptTool::SetupCommonProperties(const TFunction<void(UMorphTargetEditingToolProperties*)>& InSetupFunction)
{
	EditorToolProperties = NewObject<UMorphTargetEditingToolProperties>(this);
	EditorToolProperties->SetFlags(RF_Transactional);

	InSetupFunction(EditorToolProperties);
	
	AddToolPropertySource(EditorToolProperties);
}

void UMorphTargetVertexSculptTool::HandleSkeletalMeshModified(const TArray<FName>& Payload, const ESkeletalMeshNotifyType InNotifyType)
{
}

void UMorphTargetVertexSculptTool::InitializeCache()
{
	UPrimitiveComponent* Component = Cast<IPrimitiveComponentBackedTarget>(GetTarget())->GetOwnerComponent();
	USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(Component);
	
	FMeshDescription* MeshDescription = SkeletalMeshComponent->GetSkeletalMeshAsset()->GetMeshDescription(LodIndex0);
	int32 NumVerts = MeshDescription->Vertices().Num();
	
	CachedDelta.Init(FVector3f::Zero(), NumVerts);

	if (EditorToolProperties->Operation == EMorphTargetEditorOperation::Edit)
	{
		FSkeletalMeshAttributes Attributes(*MeshDescription);
		FName CurrentMorphTarget = EditorToolProperties->GetEditingMorphTargetName();
		check(Attributes.GetMorphTargetNames().Contains(CurrentMorphTarget));

		TVertexAttributesRef<FVector3f> MorphTargetPosDeltaAttribute = Attributes.GetVertexMorphPositionDelta(CurrentMorphTarget);

		for (FVertexID VertexID : MeshDescription->Vertices().GetElementIDs())
		{
			CachedDelta[VertexID] = MorphTargetPosDeltaAttribute[VertexID];
		}	
	}

	bCached = true;
	
}

void UMorphTargetVertexSculptTool::UpdateCacheIfNeeded()
{
	if (bCached)
	{
		return;
	}

	// Don't update the cache if the morph cannot be extracted from the mesh
	if (FMath::IsNearlyZero(EditorToolProperties->MorphTargetWeight))
	{
		bCached = true;
		return;
	}
	
	TArray<FVector3f> Results;
	
	UPrimitiveComponent* Component = Cast<IPrimitiveComponentBackedTarget>(GetTarget())->GetOwnerComponent();
	USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(Component);
	const FReferenceSkeleton& RefSkeleton = SkeletalMeshComponent->GetSkeletalMeshAsset()->GetRefSkeleton();
	
	TArray<FTransform> RefComponentSpaceTransforms;
	for (int32 BoneIndex = 0; BoneIndex < RefSkeleton.GetNum(); ++BoneIndex)
	{
		// Need local to component transform
		RefComponentSpaceTransforms.Add(FAnimationRuntime::GetComponentSpaceTransformRefPose(RefSkeleton, BoneIndex));
	}

	FName CurrentMorphTarget = EditorToolProperties->GetEditingMorphTargetName();

	TMap<FName, float> MorphTargetWeights = PreviousMorphWeights;
	MorphTargetWeights.Remove(CurrentMorphTarget);

	// In the case that source mesh contains non-manifold verts, extra duplicated verts will be added to end of the dynamic mesh verts array
	// see FMeshDescriptionToDynamicMesh::Convert
	check(GetSculptMesh()->VertexCount() >= ToolMeshDescription.GetVertexPositions().GetNumElements());
	for (FVertexID VertexID : ToolMeshDescription.Vertices().GetElementIDs())
	{
		ToolMeshDescription.GetVertexPositions()[VertexID] = FVector3f(GetSculptMesh()->GetVertex(VertexID));
	}
	
	const FMeshDescription* RefMeshDescription = SkeletalMeshComponent->GetSkeletalMeshAsset()->GetMeshDescription(LodIndex0);

	const TArray<FTransform>& ComponentSpaceTransforms = PreviousPoseComponentSpace;
	
	if (FSkeletalMeshOperations::GetUnposedMeshInPlace(ToolMeshDescription, *RefMeshDescription, RefComponentSpaceTransforms, ComponentSpaceTransforms, NAME_None, MorphTargetWeights))
	{
		for (FVertexID VertexID : ToolMeshDescription.Vertices().GetElementIDs())
		{
			FVector3f Delta = ToolMeshDescription.GetVertexPosition(VertexID) - RefMeshDescription->GetVertexPosition(VertexID);
			Delta /= EditorToolProperties->MorphTargetWeight;
			
			Results.Add(Delta);
		}
	}

	CachedDelta = MoveTemp(Results);

	bCached = true;
}

void UMorphTargetVertexSculptTool::PoseToolMesh()
{
	if (!AllowToolMeshUpdates())
	{
		return;
	}
	
	auto IsMorphWeightChanged = [&PreviousMorphWeights = this->PreviousMorphWeights](const FName& InName, float InMorphWeight) -> bool
	{
		if (float* PreviousWeight = PreviousMorphWeights.Find(InName))
		{
			if (!FMath::IsNearlyEqual(*PreviousWeight, InMorphWeight))
			{
				return true;
			}
		}
		else
		{
			return true;
		}
		return false;
	};
	
	
	UPrimitiveComponent* Component = Cast<IPrimitiveComponentBackedTarget>(GetTarget())->GetOwnerComponent();
	USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(Component);
	
	FName CurrentMorphTarget = EditorToolProperties->GetEditingMorphTargetName();
		
	TMap<FName, float> MorphTargetWeights;

	for (const TPair<const UMorphTarget*, int32>& MorphTarget: SkeletalMeshComponent->ActiveMorphTargets)
	{
		const FName MorphName = MorphTarget.Key->GetFName();
		const float MorphWeight = SkeletalMeshComponent->MorphTargetWeights[MorphTarget.Value];

		MorphTargetWeights.Add(MorphName, MorphWeight);
	}
	
	MorphTargetWeights.FindOrAdd(CurrentMorphTarget) = EditorToolProperties->MorphTargetWeight;

	const TArray<FTransform>& ComponentSpaceTransforms = SkeletalMeshComponent->GetComponentSpaceTransforms();
	
	bool bPoseChanged = false;
	
	// First tick, force an update
	if (!bPoseOpInitialized)
	{
		bPoseOpInitialized = true;
		
		PreviousMorphWeights = MorphTargetWeights;
		PreviousPoseComponentSpace = ComponentSpaceTransforms;
		bPoseChanged = true;
	}
	else
	{
		// Check for pose changes and update accordingly
		
		if (!bPoseChanged)
		{
			if (MorphTargetWeights.Num() != PreviousMorphWeights.Num())
			{
				bPoseChanged = true;
			}
		}
		
		if (!bPoseChanged)
		{
			for (const TPair<FName, float>& MorphWeight: MorphTargetWeights)
			{
				if (IsMorphWeightChanged(MorphWeight.Key, MorphWeight.Value))
				{
					bPoseChanged = true;
					break;
				}
			}
		}
		
		if (!bPoseChanged)
		{
			for (int32 BoneIndex=0; BoneIndex< ComponentSpaceTransforms.Num(); ++BoneIndex)
			{
				const FTransform& CurrentBoneTransform = ComponentSpaceTransforms[BoneIndex];
				const FTransform& PrevBoneTransform = PreviousPoseComponentSpace[BoneIndex];
				if (!CurrentBoneTransform.Equals(PrevBoneTransform))
				{
					bPoseChanged = true;
					break;
				}
			}
		}
	}

	if (!bPoseChanged)
	{
		if (bPoseChangedLastTick)
		{
			FMeshReplacementChange Change(MeshBeforePosing, MakeShared<FDynamicMesh3>(*GetSculptMesh()));
			
			OnDynamicMeshComponentChanged(DynamicMeshComponent, &Change, false);
		}

		bPoseChangedLastTick = bPoseChanged;
		return;
	}

	if (!bPoseChangedLastTick)
	{
		MeshBeforePosing = MakeShared<FDynamicMesh3>(*GetSculptMesh());
	}
	bPoseChangedLastTick = bPoseChanged;
	
	
	UpdateCacheIfNeeded();
	
	PreviousPoseComponentSpace = ComponentSpaceTransforms;
	PreviousMorphWeights = MorphTargetWeights;

	// have to wait for any outstanding stamp/undo update to finish...
	WaitForPendingStampUpdate();
	WaitForPendingUndoRedo();

	TArray<FTransform> RefComponentSpaceTransforms;
	for (int32 BoneIndex = 0; BoneIndex < ComponentSpaceTransforms.Num(); ++BoneIndex)
	{
		// Need local to component transform
		RefComponentSpaceTransforms.Add(FAnimationRuntime::GetComponentSpaceTransformRefPose(SkeletalMeshComponent->GetSkeletalMeshAsset()->GetRefSkeleton(), BoneIndex));
	}
			
	{
		FSkeletalMeshAttributes Attributes(ToolMeshDescription);

		if (!Attributes.GetMorphTargetNames().Contains(CurrentMorphTarget))
		{
			Attributes.RegisterMorphTargetAttribute(CurrentMorphTarget, false);
		}

		TVertexAttributesRef<FVector3f> MorphTargetPosDeltaAttribute = Attributes.GetVertexMorphPositionDelta(CurrentMorphTarget);

		for (FVertexID VertexID : ToolMeshDescription.Vertices().GetElementIDs())
		{
			MorphTargetPosDeltaAttribute[VertexID] = CachedDelta[VertexID];
		}

		FMeshDescription* RefMeshDescription = SkeletalMeshComponent->GetSkeletalMeshAsset()->GetMeshDescription(LodIndex0);
		// Reset verts to ref pose for posing
		for (FVertexID VertexID : ToolMeshDescription.Vertices().GetElementIDs())
		{
			ToolMeshDescription.GetVertexPositions()[VertexID] = RefMeshDescription->GetVertexPositions()[VertexID];
		}

		FSkeletalMeshOperations::GetPosedMeshInPlace(ToolMeshDescription, ComponentSpaceTransforms, NAME_None, MorphTargetWeights);
	}

	FDynamicMesh3& Mesh = *GetSculptMesh();
	
	TArrayView<const FVector3f> VertexPositionsAttribute = ToolMeshDescription.GetVertexPositions().GetRawArray();
	for (int32 Index = 0; Index < VertexPositionsAttribute.Num(); ++Index)
	{
		Mesh.SetVertex(Index, FVector3d(VertexPositionsAttribute[Index]));
	}	
	
	DynamicMeshComponent->FastNotifyPositionsUpdated();
}	


#undef LOCTEXT_NAMESPACE


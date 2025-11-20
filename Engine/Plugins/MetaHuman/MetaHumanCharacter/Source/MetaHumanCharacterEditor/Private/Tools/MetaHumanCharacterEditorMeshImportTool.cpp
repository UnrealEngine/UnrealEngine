// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorMeshImportTool.h"
#include "MetaHumanCharacterEditorToolTargetUtil.h"
#include "MetaHumanCharacterPaletteEditorModule.h"
#include "InteractiveToolManager.h"
#include "InteractiveToolObjects.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "ToolTargetManager.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorMeshImportTool"

UInteractiveTool* UMetaHumanCharacterEditorMeshImportToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	UMetaHumanCharacterEditorMeshImportTool* MeshImportTool = NewObject<UMetaHumanCharacterEditorMeshImportTool>(InSceneState.ToolManager);
	MeshImportTool->SetTarget(Target);
	MeshImportTool->SetWorld(InSceneState.World);

	return MeshImportTool;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorMeshImportToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass(),
		}
	);

	return TypeRequirements;
}

void UMetaHumanCharacterEditorMeshImportToolProperties::StartMeshConform()
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	check(MetaHumanCharacter);
	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
	
	// Clear errors before starting
	OwnerTool->GetToolManager()->DisplayMessage(FText(), EToolMessageLevel::UserError);
	
	TArray<FVector3f> OutVertices;
	TArray<FVector3f> JointRotations;

	TObjectPtr<UObject> BodyMesh = Mesh.LoadSynchronous();
	TObjectPtr<UObject> HeadMesh = nullptr;
	bool bMatchVerticesByUVs = true;
	
	EImportErrorCode ErrorCode = Subsystem->GetMeshForBodyConforming(MetaHumanCharacter, BodyMesh, HeadMesh, bMatchVerticesByUVs, OutVertices);
	if (ErrorCode == EImportErrorCode::Success)
	{
		USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(BodyMesh.Get());
		if (SkeletalMesh != nullptr)
		{
			TArray<FVector3f> JointTranslations;
			ErrorCode = Subsystem->GetJointsForBodyConforming(SkeletalMesh, JointTranslations, JointRotations);
		}
	}
	if (ErrorCode != EImportErrorCode::Success)
	{
		FText ErrorMessage;
		if (!GetErrorMessageText(ErrorCode, ErrorMessage))
		{
			ErrorMessage = LOCTEXT("FailedToConformBody", "Failed to Conform");
		}
		DisplayError(ErrorMessage);
	}
	else
	{
		bool bRepose = false;
		bool bEstimateJointsFromMesh = false;
		bool bConformStarted = Subsystem->ConformBodyAsync( MetaHumanCharacter, OutVertices, JointRotations, bRepose, bEstimateJointsFromMesh);

		if (bConformStarted)
		{
			UpdateClothVisibility(MetaHumanCharacter, true);
		}
	}
}

bool UMetaHumanCharacterEditorMeshImportToolProperties::CanStartMeshConform() const
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());

	bool bMeshIsValid = true;
	if (Mesh.IsNull()) 
	{
		bMeshIsValid = false;
	}
	else if (!Mesh.IsValid())
	{
		bMeshIsValid = Mesh.LoadSynchronous() != nullptr;
	}
	bool bIsProcessing = UMetaHumanCharacterEditorSubsystem::Get()->GetRiggingState(MetaHumanCharacter) == EMetaHumanCharacterRigState::RigPending;
	return bMeshIsValid && !bIsProcessing;
}

void UMetaHumanCharacterEditorMeshImportToolProperties::OnAsyncConformComplete(bool bInSuccess)
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	
	// Restore cloth visibility once finished
	UpdateClothVisibility(MetaHumanCharacter, false);
	
	if (!bInSuccess)
	{
		FText ErrorMessage = LOCTEXT("FailedToConformBodyComplete", "Error Conforming");
		DisplayError(ErrorMessage);
	}
}

bool UMetaHumanCharacterEditorMeshImportToolProperties::GetErrorMessageText(EImportErrorCode InErrorCode, FText& OutErrorMessage) const
{
	switch (InErrorCode)
	{
	case EImportErrorCode::InvalidInputData:
		OutErrorMessage = LOCTEXT("FailedToConformInvalidInputData", "Failed to Conform: input mesh is not consistent with MetaHuman topology");
		break;
	case EImportErrorCode::InvalidInputBones:
		OutErrorMessage = LOCTEXT("FailedToConformInvalidInputBones", "Failed to Conform: input mesh bones are not consistent with MetaHuman topology");
		break;
	case EImportErrorCode::InvalidHeadMesh:
		OutErrorMessage = LOCTEXT("FailedToConformInvalidHeadMesh", "Failed to Conform: input mesh is not consistent with MetaHuman topology");
		break;
	default:
		return false;
	}
	
	return true;
}

void UMetaHumanCharacterEditorMeshImportToolProperties::DisplayError(const FText& InErrorMessage) const
{
	UInteractiveTool* OwnerTool = GetTypedOuter<UInteractiveTool>();
	check(OwnerTool);

	OwnerTool->GetToolManager()->DisplayMessage(InErrorMessage, EToolMessageLevel::UserError);
	FMessageLog(UE::MetaHuman::MessageLogName).Error(InErrorMessage);
	FMessageLog(UE::MetaHuman::MessageLogName).Open(EMessageSeverity::Error, false);
}

void UMetaHumanCharacterEditorMeshImportTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("MeshImportToolName", "Mesh Import"));

	MeshImportProperties = NewObject<UMetaHumanCharacterEditorMeshImportToolProperties>(this);
	AddToolPropertySource(MeshImportProperties);
	MeshImportProperties->RestoreProperties(this);
	
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	OnAsyncConformCompleteDelegateHandle = UMetaHumanCharacterEditorSubsystem::Get()->OnAsyncMeshConformCompleted(MetaHumanCharacter).AddWeakLambda(this, [this] (bool bSuccess)
	{
		MeshImportProperties->OnAsyncConformComplete(bSuccess);
	});

	if (TStrongObjectPtr<UWorld> TargetWorldPtr = TargetWorld.Pin())
	{
		FActorSpawnParameters SpawnInfo;
		PreviewMeshActor = TargetWorldPtr->SpawnActor<AInternalToolFrameworkActor>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnInfo);
		DynamicMeshComponent = NewObject<UDynamicMeshComponent>(PreviewMeshActor);

		DynamicMeshComponent->SetShadowsEnabled(false);
		DynamicMeshComponent->SetupAttachment(PreviewMeshActor->GetRootComponent());
		DynamicMeshComponent->RegisterComponent();
	}
	
	OnSourceMeshChange();
}

void UMetaHumanCharacterEditorMeshImportTool::UpdateMeshLocationFromOffset() const
{
	if (DynamicMeshComponent)
	{
		DynamicMeshComponent->SetWorldLocation(MeshImportProperties->MeshOffset);
	}
}

void UMetaHumanCharacterEditorMeshImportTool::Shutdown(EToolShutdownType InShutdownType)
{
	if (PreviewMeshActor != nullptr)
	{
		PreviewMeshActor->Destroy();
		PreviewMeshActor = nullptr;
	}

	if (OnAsyncConformCompleteDelegateHandle.IsValid())
	{
		UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
		UMetaHumanCharacterEditorSubsystem::Get()->OnAsyncMeshConformCompleted(MetaHumanCharacter).Remove(OnAsyncConformCompleteDelegateHandle);
	}

	MeshImportProperties->SaveProperties(this);
	
	GetToolManager()->DisplayMessage(FText(), EToolMessageLevel::UserError);
	
	Super::Shutdown(InShutdownType);
}

void UMetaHumanCharacterEditorMeshImportTool::OnPropertyModified(UObject* InPropertySet, FProperty* InProperty)
{
	if (InPropertySet != MeshImportProperties || !InProperty)
	{
		return;
	}

	if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, Mesh))
	{
		OnSourceMeshChange();
	}

	UpdateMeshLocationFromOffset();
}

void UMetaHumanCharacterEditorMeshImportTool::OnSourceMeshChange()
{
	if (!DynamicMeshComponent)
	{
		return;
	}
	
	UObject* Mesh = MeshImportProperties->Mesh.LoadSynchronous();
	
	FMeshDescription* MeshDescription = nullptr;
	constexpr int32 LODIndex = 0;
	
	if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Mesh))
	{
		MeshDescription = StaticMesh->GetMeshDescription(LODIndex);
	}
	else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Mesh))
	{
		MeshDescription = SkeletalMesh->GetMeshDescription(LODIndex);
	}

	FDynamicMesh3 DynamicSourceMesh;	
	if (MeshDescription)
	{
		FMeshDescriptionToDynamicMesh Converter;
		Converter.Convert(MeshDescription, DynamicSourceMesh);
	}
	
	if (DynamicSourceMesh.VertexCount() == 0)
	{
		DynamicMeshComponent->GetDynamicMesh()->Reset();
		return;
	}

	DynamicMeshComponent->SetMesh(MoveTemp(DynamicSourceMesh));
	DynamicMeshComponent->SetWorldLocation(MeshImportProperties->MeshOffset);
	
	if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Mesh))
	{
		const TArray<FStaticMaterial>& StaticMats = StaticMesh->GetStaticMaterials();
		for (int32 i = 0; i < StaticMats.Num(); ++i)
		{
			if (UMaterialInterface* Mat = StaticMats[i].MaterialInterface)
			{
				DynamicMeshComponent->SetMaterial(i, Mat);
			}
		}
	}
	else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Mesh))
	{
		const TArray<FSkeletalMaterial>& SkelMats = SkeletalMesh->GetMaterials();
		for (int32 i = 0; i < SkelMats.Num(); ++i)
		{
			if (UMaterialInterface* Mat = SkelMats[i].MaterialInterface)
			{
				DynamicMeshComponent->SetMaterial(i, Mat);
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorMeshImportTool.h"

#include "Components/DynamicMeshComponent.h"
#include "ContextObjectStore.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "InteractiveToolObjects.h"
#include "InteractiveToolManager.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterEditorToolTargetUtil.h"
#include "MetaHumanCharacterEditorViewportClient.h"
#include "MetaHumanSDKEditor.h"
#include "MetaHumanRigEvaluatedState.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "MetaHumanConformTargetParams.h"
#include "Misc/ITransaction.h"
#include "ScopedTransaction.h"
#include "Misc/ScopedSlowTask.h"
#include "StaticMeshAttributes.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "ToolTargetManager.h"
#include "Utility/ScriptableToolContextObjects.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "Utility/ScriptableToolContextObjects.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/ITransaction.h"
#include "MetaHumanCharacterEditorToolCommandChange.h"
#include "Engine/AssetManager.h"
#include "Async/Async.h"
#include "Framework/Notifications/NotificationManager.h"
#include "AssetToolsModule.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "DNA.h"
#include "DNAUtils.h"
#include "MetaHumanCharacterSkelMeshUtils.h"
#include "MetaHumanCommonDataUtils.h"
#include "Logging/StructuredLog.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "MetaHumanCharacterEditorLog.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorMeshImportTool"

class FMeshImportToolInputProcessor : public IInputProcessor
{
public:
	FMeshImportToolInputProcessor(UMetaHumanCharacterEditorMeshImportTool* InTool)
		: WeakTool(InTool)
	{}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		if (UMetaHumanCharacterEditorMeshImportTool* Tool = WeakTool.Get())
		{
			if (InKeyEvent.GetKey() == EKeys::Escape)
			{
				UMetaHumanCharacterEditorSubsystem* MetaHumanSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
				if (MetaHumanSubsystem && MetaHumanSubsystem->IsAsyncConformPending(Tool->MetaHumanCharacter))
				{
					MetaHumanSubsystem->CancelMeshAsyncProcess(Tool->MetaHumanCharacter);
					return true;
				}
			}
			else if (InKeyEvent.GetKey() == EKeys::Delete)
			{
				if (Tool->KeyPointsMechanic3D)
				{
					Tool->KeyPointsMechanic3D->DeleteSelectedKeyPoint();
					return true;
				}
			}
		}
		return false;
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}

private:
	TWeakObjectPtr<UMetaHumanCharacterEditorMeshImportTool> WeakTool;
};

namespace UE::MetaHuman
{
	static FMeshDescription* GetMeshDescription(UObject* InMesh)
	{
		FMeshDescription* MeshDescription = nullptr;
		
		constexpr int32 LODIndex = 0;	
		if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(InMesh))
		{
			MeshDescription = StaticMesh->GetMeshDescription(LODIndex);
		}
		else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(InMesh))
		{
			MeshDescription = SkeletalMesh->GetMeshDescription(LODIndex);
		}

		if (MeshDescription && MeshDescription->NeedsCompact())
		{
			FElementIDRemappings IDRemappings;
			MeshDescription->Compact(IDRemappings);
		}

		return MeshDescription;
	}
	
	static TArray<FVector3f> GetMeshVertexPositions(FMeshDescription* InMeshDescription)
	{
		TArray<FVector3f> VertexPositions;
		
		TVertexAttributesConstRef<FVector3f> Positions = InMeshDescription->GetVertexPositions();
		VertexPositions.Reserve(InMeshDescription->Vertices().Num());
		for (const FVertexID VertexID : InMeshDescription->Vertices().GetElementIDs())
		{
			VertexPositions.Add(Positions[VertexID]);
		}
		return VertexPositions;
	}
	
	static TArray<int32> GetMeshVertexIndices(FMeshDescription* InMeshDescription)
	{
		TArray<int32> VertexIndices;

		for (const FTriangleID TriangleID : InMeshDescription->Triangles().GetElementIDs())
		{
			TArrayView<const FVertexID> TriVertexIDs = InMeshDescription->GetTriangleVertices(TriangleID);
			const FVertexID V0 = TriVertexIDs[0];
			const FVertexID V1 = TriVertexIDs[1];
			const FVertexID V2 = TriVertexIDs[2];
			
			VertexIndices.Add(V0.GetValue());
			VertexIndices.Add(V1.GetValue());
			VertexIndices.Add(V2.GetValue());
		}
		
		return VertexIndices;
	}
	
	static TMap<FString, FTrackingPoints> GetSolverTrackingPoints(const TMap<FString, FMetaHumanCharacterCurveTrackingPoints>& InCharacterCurveTrackingPoints)
	{
		TMap<FString, FTrackingPoints> CurveTrackingPoints;
		for (const TPair<FString, FMetaHumanCharacterCurveTrackingPoints>& Pair : InCharacterCurveTrackingPoints)
		{
			FTrackingPoints Points;
			Points.TrackingPoints = Pair.Value.Points;
			CurveTrackingPoints.Add(Pair.Key, Points);
		}
		return CurveTrackingPoints;
	}

	FDynamicMesh3 BuildDynamicMesh(UObject* InMesh)
	{
		FDynamicMesh3 OutMesh;

		FMeshDescription* MeshDescription = nullptr;
		constexpr int32 LODIndex = 0;

		if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(InMesh))
		{
			MeshDescription = StaticMesh->GetMeshDescription(LODIndex);
		}
		else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(InMesh))
		{
			MeshDescription = SkeletalMesh->GetMeshDescription(LODIndex);
		}

		if (MeshDescription)
		{
			FMeshDescriptionToDynamicMesh Converter;
			Converter.Convert(MeshDescription, OutMesh);
		}

		return OutMesh;
	}
}

class FMeshImportConformCommandChange : public FMetaHumanCharacterEditorToolCommandChange
{
public:
	FMeshImportConformCommandChange(
		TNotNull<UInteractiveToolManager*> InToolManager,
		TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InOldBodyState,
		TSharedRef<const FMetaHumanCharacterIdentity::FState> InOldFaceState,
		TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InNewBodyState,
		TSharedRef<const FMetaHumanCharacterIdentity::FState> InNewFaceState)
		: FMetaHumanCharacterEditorToolCommandChange(InToolManager)
		, OldBodyState(InOldBodyState)
		, OldFaceState(InOldFaceState)
		, NewBodyState(InNewBodyState)
		, NewFaceState(InNewFaceState)
	{}

	virtual void Apply(UObject* InObject) override
	{
		ApplyState(InObject, NewBodyState, NewFaceState);
	}

	virtual void Revert(UObject* InObject) override
	{
		ApplyState(InObject, OldBodyState, OldFaceState);
	}

	virtual FString ToString() const override { return TEXT("Mesh Conform"); }

private:
	void ApplyState(UObject* InObject,
		TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InBodyState,
		TSharedRef<const FMetaHumanCharacterIdentity::FState> InFaceState)
	{
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(InObject);
		UMetaHumanCharacterEditorSubsystem::Get()->CommitFaceState(Character, InFaceState);
		UMetaHumanCharacterEditorSubsystem::Get()->CommitBodyState(Character, InBodyState, UMetaHumanCharacterEditorSubsystem::EBodyMeshUpdateMode::Minimal);
	}

	TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> OldBodyState;
	TSharedRef<const FMetaHumanCharacterIdentity::FState> OldFaceState;
	TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> NewBodyState;
	TSharedRef<const FMetaHumanCharacterIdentity::FState> NewFaceState;
};

// -------------------------------------------------------------------------
// UMetaHumanCharacterEditorMeshImportToolBuilder implementation -----------
// -------------------------------------------------------------------------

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

// -----------------------------------------------------------------------------
// UMetaHumanCharacterEditorMeshImportToolProperties implementation ------------
// -----------------------------------------------------------------------------

void UMetaHumanCharacterEditorMeshImportToolProperties::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = OwnerTool ? UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget()) : nullptr;
	if (!MetaHumanCharacter)
	{
		return;
	}

	const FName PropertyName = PropertyChangedEvent.Property ? PropertyChangedEvent.Property->GetFName() : NAME_None;

	const bool bRebuildDynamicMeshes = PropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive;
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, BodyDelta))
	{
		OwnerTool->SetBodyDelta(BodyDelta, bRebuildDynamicMeshes);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, HeadDelta))
	{
		OwnerTool->SetHeadDelta(HeadDelta, bRebuildDynamicMeshes);
	}
}

void UMetaHumanCharacterEditorMeshImportToolProperties::StartBodyStepMeshConform()
{
	constexpr bool bIsAutoSolve = false;
	constexpr bool bAlignMesh = true;
	constexpr bool bDisableBodySolve = false;
	constexpr bool bDisableFaceSolve = true;
	StartMeshConform(bIsAutoSolve, bAlignMesh, bDisableBodySolve, bDisableFaceSolve);
}

void UMetaHumanCharacterEditorMeshImportToolProperties::StartAlignHeadMeshConform()
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	check(MetaHumanCharacter);
	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();

	// Clear errors before starting
	OwnerTool->GetToolManager()->DisplayMessage(FText(), EToolMessageLevel::UserError);

	FMetaHumanCharacterTargetTrackingResults TrackingResults = GetFaceTrackingFromCharacter();

	FConformTargetParams ConformTargetParams;
	ConformTargetParams.ConformTargetMesh = GetConformTargetMesh();
	ConformTargetParams.KeyPointTargets = GetKeyPointCorrespondencesFromCharacter();
	ConformTargetParams.CurveTrackingPoints = UE::MetaHuman::GetSolverTrackingPoints(TrackingResults.CurveTrackingPoints);
	ConformTargetParams.CameraViewInfo = TrackingResults.CameraViewInfo;
	ConformTargetParams.ImageSize = TrackingResults.ImageSize;

	// Capture body and face states before for undo
	OwnerTool->PreConformBodyState = Subsystem->CopyBodyState(MetaHumanCharacter);
	OwnerTool->PreConformFaceState = Subsystem->CopyFaceState(MetaHumanCharacter);

	const FMetaHumanCharacterTargetMeshKey TargetMeshKey = GetTargetMeshKey();
	const bool bAlignStarted = Subsystem->AlignToTargetMeshesAsync(MetaHumanCharacter, TargetMeshKey, ConformTargetParams);
	if (bAlignStarted)
	{
		UpdateClothVisibility(MetaHumanCharacter, true);
	}
	else
	{
		OwnerTool->DisplayError(LOCTEXT("FailedToStartAlignHead", "Failed to Start Align Head"));
	}
}

void UMetaHumanCharacterEditorMeshImportToolProperties::StartFaceStepMeshConform()
{
	constexpr bool bIsAutoSolve = false;
	constexpr bool bAlignMesh = false;
	constexpr bool bDisableBodySolve = true;
	constexpr bool bDisableFaceSolve = false;
	StartMeshConform(bIsAutoSolve, bAlignMesh, bDisableBodySolve, bDisableFaceSolve);
}

void UMetaHumanCharacterEditorMeshImportToolProperties::StartAutoMeshConform()
{
	constexpr bool bIsAutoSolve = true;
	constexpr bool bAlignMesh = true;
	constexpr bool bDisableBodySolve = false;
	constexpr bool bDisableFaceSolve = false;
	StartMeshConform(bIsAutoSolve, bAlignMesh, bDisableBodySolve, bDisableFaceSolve);
}

bool UMetaHumanCharacterEditorMeshImportToolProperties::CanProcess() const
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());

	if (OwnerTool->bIsLoadingTargetMesh)
	{
		return false;
	}

	bool bMeshIsValid = true;
	
	auto IsMeshValid = [](TSoftObjectPtr<UObject> Mesh)-> bool
	{
		if (Mesh.IsNull()) 
		{
			return false;
		}
		else if (!Mesh.IsValid())
		{
			return Mesh.LoadSynchronous() != nullptr;
		}
		return true;
	};
	
	if (bUseCharacterParts)
	{
		if (!IsMeshValid(BodyMesh) && !IsMeshValid(HeadMesh))
		{
			bMeshIsValid = false;
		}
	}
	else
	{
		bMeshIsValid = IsMeshValid(CombinedMesh);
	}
	
	bool bIsProcessing = UMetaHumanCharacterEditorSubsystem::Get()->GetRiggingState(MetaHumanCharacter) == EMetaHumanCharacterRigState::RigPending;
	return bMeshIsValid && !bIsProcessing;
}

bool UMetaHumanCharacterEditorMeshImportToolProperties::CanReset() const
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());

	bool bIsProcessing = UMetaHumanCharacterEditorSubsystem::Get()->GetRiggingState(MetaHumanCharacter) == EMetaHumanCharacterRigState::RigPending;
	return !bIsProcessing;
}

void UMetaHumanCharacterEditorMeshImportTool::ExportStateToDNA()
{
	if (!IsValid(MetaHumanCharacter))
	{
		DisplayError(LOCTEXT("NoCharacterForExport", "No MetaHuman character found"));
		return;
	}

	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
	if (!Subsystem)
	{
		DisplayError(LOCTEXT("NoSubsystemForExport", "MetaHuman subsystem not available"));
		return;
	}

	FMetaHumanCharacterTargetMeshKey TargetMeshKey = MeshImportProperties->GetTargetMeshKey();

	FSharedBuffer PosedStateBuffer = MetaHumanCharacter->GetBodyTargetPoseStateData(TargetMeshKey);
	if (PosedStateBuffer.GetSize() == 0)
	{
		DisplayError(LOCTEXT("NoPosedStateForExport", "No posed state found. Please conform to target mesh first before exporting."));
		return;
	}

	FScopedSlowTask SlowTask(5.0f, LOCTEXT("ExportingPosedDNA", "Exporting Posed DNA..."));
	SlowTask.MakeDialog();

	SlowTask.EnterProgressFrame(1.0f, LOCTEXT("LoadingPosedState", "Loading posed state..."));

	TSharedRef<FMetaHumanCharacterBodyIdentity::FState> PosedBodyState = Subsystem->CopyBodyState(MetaHumanCharacter);
	if (!PosedBodyState->Deserialize(PosedStateBuffer))
	{
		DisplayError(LOCTEXT("DeserializeError", "Failed to load posed state data."));

		FNotificationInfo Info(LOCTEXT("DeserializeError", "Failed to load posed state data."));
		Info.ExpireDuration = 5.0f;
		TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
		if (Notification.IsValid())
		{
			Notification->SetCompletionState(SNotificationItem::CS_Fail);
		}
		return;
	}

	PosedBodyState->SetEvaluatePose(true);

	SlowTask.EnterProgressFrame(1.0f, LOCTEXT("LoadingBaseDNA", "Loading base DNA template..."));

	TSharedPtr<IDNAReader> BaseDNA;
	if (MetaHumanCharacter->HasBodyDNA())
	{
		TArray<uint8> BodyDNABuffer = MetaHumanCharacter->GetBodyDNABuffer();
		BaseDNA = LoadDNAFromBuffer(&BodyDNABuffer, FDNAConfig());
	}

	if (!BaseDNA.IsValid())
	{
		UDNA* ArchetypeDNA = FMetaHumanCharacterSkelMeshUtils::GetArchetypeDNAAsset(EMetaHumanImportDNAType::Combined, GetTransientPackage());
		if (ArchetypeDNA)
		{
			BaseDNA = ArchetypeDNA->GetDNAReader();
		}
	}

	if (!BaseDNA.IsValid())
	{
		DisplayError(LOCTEXT("BaseDNAError", "Failed to load DNA template."));

		FNotificationInfo Info(LOCTEXT("BaseDNAError", "Failed to load DNA template."));
		Info.ExpireDuration = 5.0f;
		TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
		if (Notification.IsValid())
		{
			Notification->SetCompletionState(SNotificationItem::CS_Fail);
		}
		return;
	}

	SlowTask.EnterProgressFrame(1.0f, LOCTEXT("ConvertingStateToDNA", "Converting state to DNA format..."));

	TSharedRef<IDNAReader> PosedDNA = PosedBodyState->StateToDna(BaseDNA->Unwrap(), /*bIsCombined=*/true, /*bUsePosedJoints*/ true);

	SlowTask.EnterProgressFrame(1.0f, LOCTEXT("ShowingSaveDialog", "Waiting for save location..."));

	// Create and save DNA Asset
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();

	FString OutPackageName;
	FString OutAssetName;
	AssetTools.CreateUniqueAssetName(FPackageName::GetLongPackagePath(MetaHumanCharacter->GetPackage()->GetPathName()) / MetaHumanCharacter->GetName(), TEXT("_PosedBody_DNA"), OutPackageName, OutAssetName);

	FSaveAssetDialogConfig SaveAssetDialogConfig;
	SaveAssetDialogConfig.DefaultPath = FPackageName::GetLongPackagePath(OutPackageName);
	SaveAssetDialogConfig.DefaultAssetName = OutAssetName;
	SaveAssetDialogConfig.AssetClassNames.Add(UDNA::StaticClass()->GetClassPathName());
	SaveAssetDialogConfig.ExistingAssetPolicy = ESaveAssetDialogExistingAssetPolicy::AllowButWarn;
	SaveAssetDialogConfig.DialogTitleOverride = LOCTEXT("ExportPosedDNATitle", "Export Posed Body DNA");

	const FString AssetPathAndName = IContentBrowserSingleton::Get().CreateModalSaveAssetDialog(SaveAssetDialogConfig);
	if (AssetPathAndName.IsEmpty())
	{
		// Cancelled
		return;
	}

	const FString PackageName = FPackageName::ObjectPathToPackageName(AssetPathAndName);
	const FString SaveAssetName = FPackageName::ObjectPathToObjectName(AssetPathAndName);

	SlowTask.EnterProgressFrame(1.0f, LOCTEXT("CreatingDNAAsset", "Creating DNA asset..."));
	UPackage* DNAPackage = CreatePackage(*PackageName);

	if (!DNAPackage)
	{
		DisplayError(LOCTEXT("PackageCreationError", "Failed to create package for DNA asset."));
		return;
	}

	UDNA* NewDNAAsset = NewObject<UDNA>(DNAPackage, *SaveAssetName, RF_Public | RF_Standalone | RF_Transactional);
	if (!NewDNAAsset)
	{
		DisplayError(LOCTEXT("DNAAssetCreationError", "Failed to create DNA asset object."));
		return;
	}

	NewDNAAsset->SetDNAReader(PosedDNA);
	NewDNAAsset->ConvertDNAReaderToInitialSource();

	FAssetRegistryModule::AssetCreated(NewDNAAsset);
	NewDNAAsset->MarkPackageDirty();
	DNAPackage->MarkPackageDirty();

	const FText SuccessMessage = FText::Format(
		LOCTEXT("DNAExportSuccess", "Successfully exported posed DNA: {0}"), FText::FromString(SaveAssetName));

	FNotificationInfo Info(SuccessMessage);
	Info.ExpireDuration = 10.0f;
	Info.bUseLargeFont = false;
	Info.bUseSuccessFailIcons = true;
	TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
	if (Notification.IsValid())
	{
		Notification->SetCompletionState(SNotificationItem::CS_Success);
	}
}

void UMetaHumanCharacterEditorMeshImportToolProperties::RefineVertices()
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	check(MetaHumanCharacter);
	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
	
	FMetaHumanCharacterTargetTrackingResults TrackingResults = GetFaceTrackingFromCharacter();
	
	FRefinementTargetParams RefinementParams;
	RefinementParams.ConformTargetMesh = GetConformTargetMesh();
	RefinementParams.CurveTrackingPoints = UE::MetaHuman::GetSolverTrackingPoints(TrackingResults.CurveTrackingPoints);
	RefinementParams.CameraViewInfo = TrackingResults.CameraViewInfo;
	RefinementParams.ImageSize = TrackingResults.ImageSize;
	RefinementParams.RefinementSettings = RefinementSettings;

	// Capture body and face states before refinement for undo
	OwnerTool->PreConformBodyState = Subsystem->CopyBodyState(MetaHumanCharacter);
	OwnerTool->PreConformFaceState = Subsystem->CopyFaceState(MetaHumanCharacter);

	FMetaHumanCharacterTargetMeshKey TargetMeshKey = GetTargetMeshKey();
	const bool bRefinementStarted = Subsystem->RefineVerticesToTargeAsync(MetaHumanCharacter, TargetMeshKey, RefinementParams);
	if (bRefinementStarted)
	{
		UpdateClothVisibility(MetaHumanCharacter, true);
	}
	else
	{
		OwnerTool->DisplayError( LOCTEXT("FailedToStartVertexRefinement", "Failed to Start Vertex Refinement"));
	}
}

void UMetaHumanCharacterEditorMeshImportToolProperties::OnAsyncConformComplete(bool bInSuccess, bool bWasCancelled)
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	
	// Restore cloth visibility once finished
	UpdateClothVisibility(MetaHumanCharacter, false);
	
	// Update skel mesh fully on tool exit 
	OwnerTool->bNeedsFullUpdate = true;

	if (bInSuccess && OwnerTool->PreConformBodyState.IsValid() && OwnerTool->PreConformFaceState.IsValid())
	{
		UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();

		TUniquePtr<FMeshImportConformCommandChange> CommandChange = MakeUnique<FMeshImportConformCommandChange>(
			OwnerTool->GetToolManager(),
			OwnerTool->PreConformBodyState.ToSharedRef(),
			OwnerTool->PreConformFaceState.ToSharedRef(),
			Subsystem->CopyBodyState(MetaHumanCharacter),
			Subsystem->CopyFaceState(MetaHumanCharacter));

		OwnerTool->GetToolManager()->GetContextTransactionsAPI()->AppendChange(
			MetaHumanCharacter, MoveTemp(CommandChange),
			LOCTEXT("MeshConformChange", "Mesh Conform"));
	}

	OwnerTool->PreConformBodyState.Reset();
	OwnerTool->PreConformFaceState.Reset();

	if (!bInSuccess && !bWasCancelled)
	{
		OwnerTool->DisplayError(LOCTEXT("FailedToConformBodyComplete", "Error Conforming"));
	}
}

TMap<int32, FVector3f> UMetaHumanCharacterEditorMeshImportToolProperties::GetKeyPointCorrespondencesFromCharacter() const
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());

	TMap<int32, FVector3f> KeyPointCorrespondences;
	FMetaHumanCharacterTargetMeshKey TargetMeshKey = GetTargetMeshKey();

	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();

	// Add user defined custom keypoints
	if (FMetaHumanCharacterTargetKeyPoints* KeyPoints = MetaHumanCharacter->TargetMeshKeyPointsCollection.PerMeshTargetKeyPoints.Find(TargetMeshKey))
	{
		for (const TPair<FName, int32>& NameVertexID : KeyPoints->CharacterBodyVertexIndexes)
		{
			if (const FVector3f* TargetBodyPosition = KeyPoints->TargetBodyPositions.Find(NameVertexID.Key))
			{
				KeyPointCorrespondences.Add(NameVertexID.Value, *TargetBodyPosition);
			}
			else if (const FVector3f* TargetHeadPosition = KeyPoints->TargetHeadPositions.Find(NameVertexID.Key))
			{
				KeyPointCorrespondences.Add(NameVertexID.Value, *TargetHeadPosition);
			}
		}

		for (const TPair<FName, int32>& NameVertexID : KeyPoints->CharacterHeadVertexIndexes)
		{
			if (const FVector3f* TargetBodyPosition = KeyPoints->TargetBodyPositions.Find(NameVertexID.Key))
			{
				KeyPointCorrespondences.Add(NameVertexID.Value, *TargetBodyPosition);
			}
			else if (const FVector3f* TargetHeadPosition = KeyPoints->TargetHeadPositions.Find(NameVertexID.Key))
			{
				KeyPointCorrespondences.Add(NameVertexID.Value, *TargetHeadPosition);
			}
		}
	}
	
	// Pair presets
	// TODO: Maybe refactor this function to use same helper we already have UE::MetaHuman::GetCharacterTargetKeyPoints
	if (Subsystem)
	{
		TMap<FName, int32> PresetBodyKeyPoints = Subsystem->GetPresetBodyKeyPoints(MetaHumanCharacter);

		if (FMetaHumanCharacterTargetKeyPoints* KeyPoints = MetaHumanCharacter->TargetMeshKeyPointsCollection.PerMeshTargetKeyPoints.Find(TargetMeshKey))
		{
			for (const TPair<FName, int32>& NameVertexID : PresetBodyKeyPoints)
			{
				if (const FVector3f* TargetBodyPosition = KeyPoints->TargetBodyPositions.Find(NameVertexID.Key))
				{
					if (!KeyPointCorrespondences.Contains(NameVertexID.Value))
					{
						KeyPointCorrespondences.Add(NameVertexID.Value, *TargetBodyPosition);
					}
				}
				else if (const FVector3f* TargetHeadPosition = KeyPoints->TargetHeadPositions.Find(NameVertexID.Key))
				{
					if (!KeyPointCorrespondences.Contains(NameVertexID.Value))
					{
						KeyPointCorrespondences.Add(NameVertexID.Value, *TargetHeadPosition);
					}
				}
			}
		}
	}

	return KeyPointCorrespondences;
}

FMetaHumanCharacterTargetTrackingResults UMetaHumanCharacterEditorMeshImportToolProperties::GetFaceTrackingFromCharacter() const
{
	FMetaHumanCharacterTargetTrackingResults OutTargetTrackingResults;
	if (UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>())
	{
		if (UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget()))
		{
			FMetaHumanCharacterTargetMeshKey TrackingMeshKey = GetTargetMeshKey();
			if (const FMetaHumanCharacterTargetTrackingResults* TrackingResults = MetaHumanCharacter->TargetMeshTrackingResultsCollection.PerMeshTrackingResults.Find(TrackingMeshKey))
			{
				OutTargetTrackingResults = *TrackingResults;
			}
		}
	}

	return OutTargetTrackingResults;
}


FMetaHumanCharacterTargetMeshKey UMetaHumanCharacterEditorMeshImportToolProperties::GetTargetMeshKey() const
{
	FMetaHumanCharacterTargetMeshKey TargetMeshKey;
	if (bUseCharacterParts)
	{
		TargetMeshKey.BodyMesh = BodyMesh;
		TargetMeshKey.HeadMesh = HeadMesh;
	}
	else
	{
		TargetMeshKey.CombinedMesh = CombinedMesh;
	}
	return TargetMeshKey;
}

void UMetaHumanCharacterEditorMeshImportToolProperties::TrackFace()
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	if (OwnerTool->ContourMechanic->TrackFaceInCurrentView(MeshOffset))
	{
		OwnerTool->OnUpdateFacialTrackingCurvesDelegate.Broadcast();
	}
	else
	{
		OwnerTool->DisplayError(LOCTEXT("FailedToTrackFaceLandmarks", "Failed to Track Face Contour Landmarks"));
	}
}

bool UMetaHumanCharacterEditorMeshImportToolProperties::CanTrackFace() const
{
	if (!CanProcess())
	{
		return false;
	}
	return true;
}

void UMetaHumanCharacterEditorMeshImportToolProperties::ResetBody()
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	check(MetaHumanCharacter);
	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();

	TSharedRef<FMetaHumanCharacterBodyIdentity::FState> OldBodyState = Subsystem->CopyBodyState(MetaHumanCharacter);
	TSharedRef<FMetaHumanCharacterBodyIdentity::FState> BodyState = Subsystem->CopyBodyState(MetaHumanCharacter);
	TSharedRef<FMetaHumanCharacterIdentity::FState> FaceState = Subsystem->CopyFaceState(MetaHumanCharacter);
	BodyState->Reset();

	FSharedBuffer BodyStateData;
	BodyState->Serialize(BodyStateData);
	MetaHumanCharacter->SetBodyTargetPoseStateData(GetTargetMeshKey(), BodyStateData);

	TArray<float> FaceModelCoefficients;
	FaceState->GetFaceModelCoefficients(FaceModelCoefficients);
	MetaHumanCharacter->SetFaceModelCoefficientsAtTargetPose(GetTargetMeshKey(), FaceModelCoefficients);

	Subsystem->CommitBodyState(MetaHumanCharacter, BodyState, UMetaHumanCharacterEditorSubsystem::EBodyMeshUpdateMode::Full);
	TUniquePtr<FMeshImportConformCommandChange> CommandChange = MakeUnique<FMeshImportConformCommandChange>(
			OwnerTool->GetToolManager(),
			OldBodyState,
			FaceState,
			BodyState,
			FaceState);

	OwnerTool->GetToolManager()->GetContextTransactionsAPI()->AppendChange(
		MetaHumanCharacter, MoveTemp(CommandChange),
		LOCTEXT("MeshImportResetBodyChange", "Reset Body"));
}

void UMetaHumanCharacterEditorMeshImportToolProperties::ResetHead()
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	check(MetaHumanCharacter);
	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
	
	TSharedRef<FMetaHumanCharacterBodyIdentity::FState> OldBodyState = Subsystem->CopyBodyState(MetaHumanCharacter);
	TSharedRef<FMetaHumanCharacterBodyIdentity::FState> BodyState = Subsystem->CopyBodyState(MetaHumanCharacter);
	BodyState->ResetFaceModel();
	Subsystem->CommitBodyState(MetaHumanCharacter, BodyState, UMetaHumanCharacterEditorSubsystem::EBodyMeshUpdateMode::Minimal);

	TSharedRef<FMetaHumanCharacterIdentity::FState> OldFaceState = Subsystem->CopyFaceState(MetaHumanCharacter);
	TSharedRef<FMetaHumanCharacterIdentity::FState> FaceState = Subsystem->CopyFaceState(MetaHumanCharacter);
	FaceState->Reset();
	Subsystem->CommitFaceState(MetaHumanCharacter, FaceState);

	TUniquePtr<FMeshImportConformCommandChange> CommandChange = MakeUnique<FMeshImportConformCommandChange>(
			OwnerTool->GetToolManager(),
			OldBodyState,
			OldFaceState,
			BodyState,
			FaceState);

	OwnerTool->GetToolManager()->GetContextTransactionsAPI()->AppendChange(
		MetaHumanCharacter, MoveTemp(CommandChange),
		LOCTEXT("MeshImportResetHeadChange", "Reset Head"));
	
	constexpr bool bRebuildKeyPoints = true;
	OwnerTool->OnCharacterStateChanged(bRebuildKeyPoints);
}


void UMetaHumanCharacterEditorMeshImportToolProperties::UpdateKeyPointVisibility()
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	if (OwnerTool && OwnerTool->KeyPointsMechanic3D)
	{
		OwnerTool->KeyPointsMechanic3D->bShowCustomKeyPoints = bShowCustomKeyPoints;
		OwnerTool->KeyPointsMechanic3D->bShowPresetBodyKeyPoints = bShowPresetKeyPoints;
		OwnerTool->KeyPointsMechanic3D->UpdateKeyPointManipulatorsVisibility();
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

void UMetaHumanCharacterEditorMeshImportTool::DisplayError(const FText& InErrorMessage) const
{
	GetToolManager()->DisplayMessage(InErrorMessage, EToolMessageLevel::UserError);
	FMessageLog(UE::MetaHuman::MessageLogName).Error(InErrorMessage);
	FMessageLog(UE::MetaHuman::MessageLogName).Open(EMessageSeverity::Error, false);
}

void UMetaHumanCharacterEditorMeshImportToolProperties::StartMeshConform(bool bIsAutoSolve, bool bAlignMesh, bool bDisableBodySolve, bool bDisableFaceSolve)
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	check(MetaHumanCharacter);
	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
	
	// Clear errors before starting
	OwnerTool->GetToolManager()->DisplayMessage(FText(), EToolMessageLevel::UserError);
	
	FConformTargetMesh ConformTargetMesh = GetConformTargetMesh();

	// Auto-track face if no manual tracking has been done yet
	if (bIsAutoSolve && ConformTargetMesh.TargetPartsType != ETargetPartsType::BodyOnly && !OwnerTool->ContourMechanic->HasTrackingResults())
	{
		if (!OwnerTool->ContourMechanic->TrackFaceWithAutoFraming(MeshOffset))
		{
			OwnerTool->DisplayError(LOCTEXT("FailedToAutoTrackFaceLandmarks", "Failed to Auto-Track Face Contour Landmarks"));
		}
	}
	
	constexpr bool bEstimateJointsFromMesh = false;
	
	TMap<int32, FVector3f> KeyPointCorrespondences = GetKeyPointCorrespondencesFromCharacter();
	FMetaHumanCharacterTargetTrackingResults TrackingResults = GetFaceTrackingFromCharacter();
	
	FConformTargetParams ConformTargetParams{
		.ConformTargetMesh = ConformTargetMesh,
		.KeyPointTargets = KeyPointCorrespondences,
		.CurveTrackingPoints = UE::MetaHuman::GetSolverTrackingPoints(TrackingResults.CurveTrackingPoints),
		.CameraViewInfo = TrackingResults.CameraViewInfo,
		.ImageSize = TrackingResults.ImageSize,
		.bEstimateBodyJointsFromMesh = bEstimateJointsFromMesh,
		.bAutoSolve = bIsAutoSolve,
		.BodyConformSolveSettings = BodySolveSettings
	};

	if (bDisableBodySolve)
	{
		ConformTargetParams.BodyConformSolveSettings.Iterations = 0;
	}
	
	if (bDisableFaceSolve)
	{
		ConformTargetParams.BodyConformSolveSettings.FaceIterations = 0;
	}
	
	// Set default pipeline names if empty
	if (bIsAutoSolve)
	{
		ETargetPartsType TargetPartsType = ConformTargetMesh.TargetPartsType;
		if (ConformTargetParams.BodyConformSolveSettings.PipelineName.IsEmpty())
		{
			if (TargetPartsType == ETargetPartsType::Combined)
			{
				ConformTargetParams.BodyConformSolveSettings.PipelineName = "combined";
			}
			else if (TargetPartsType == ETargetPartsType::BodyOnly)
			{
				ConformTargetParams.BodyConformSolveSettings.PipelineName = "body_only";
			}
			else if (TargetPartsType == ETargetPartsType::HeadOnly)
			{
				ConformTargetParams.BodyConformSolveSettings.PipelineName = "head_only";
			}
			else if (TargetPartsType == ETargetPartsType::HeadAndBody)
			{
				ConformTargetParams.BodyConformSolveSettings.PipelineName = "combined";
			}
		}
	}
	
	// Capture body and face states before any conform operations for undo
	OwnerTool->PreConformBodyState = Subsystem->CopyBodyState(MetaHumanCharacter);
	OwnerTool->PreConformFaceState = Subsystem->CopyFaceState(MetaHumanCharacter);

	FMetaHumanCharacterTargetMeshKey TargetMeshKey = GetTargetMeshKey();
	const bool bConformStarted = Subsystem->ConformTargetMeshesAsync(MetaHumanCharacter, TargetMeshKey, ConformTargetParams);
	if (bConformStarted)
	{
		UpdateClothVisibility(MetaHumanCharacter, true);
	}
	else
	{
		OwnerTool->DisplayError( LOCTEXT("FailedToStartBodyConform", "Failed to Start Body Conform"));
	}

	OwnerTool->OnUpdateFacialTrackingCurvesDelegate.Broadcast();
}

FConformTargetMesh UMetaHumanCharacterEditorMeshImportToolProperties::GetConformTargetMesh() const
{
	TArray<FVector3f> TargetBodyVertices;
	TArray<int32> TargetBodyVertexIndices;
	
	TObjectPtr<UObject> BodyStaticOrSkelMesh = bUseCharacterParts ? BodyMesh.LoadSynchronous() : CombinedMesh.LoadSynchronous();	
	if (FMeshDescription* MeshDescription = UE::MetaHuman::GetMeshDescription(BodyStaticOrSkelMesh))
	{
		TargetBodyVertices = UE::MetaHuman::GetMeshVertexPositions(MeshDescription);
		TargetBodyVertexIndices = UE::MetaHuman::GetMeshVertexIndices(MeshDescription);
	}
	
	ETargetPartsType TargetPartsType = ETargetPartsType::Combined;
	TArray<FVector3f> TargetHeadVertices;
	TArray<int32> TargetHeadVertexIndices;
	if (bUseCharacterParts)
	{
		TObjectPtr<UObject> HeadMeshObjectPtr = HeadMesh.LoadSynchronous();
		if (FMeshDescription* MeshDescription = UE::MetaHuman::GetMeshDescription(HeadMeshObjectPtr))
		{
			TargetHeadVertices = UE::MetaHuman::GetMeshVertexPositions(MeshDescription);
			TargetHeadVertexIndices = UE::MetaHuman::GetMeshVertexIndices(MeshDescription);
		}
		
		if (BodyMesh.IsValid() && !HeadMesh.IsValid())
		{
			TargetPartsType = ETargetPartsType::BodyOnly;
		}
		else if (!BodyMesh.IsValid() && HeadMesh.IsValid())
		{
			TargetPartsType = ETargetPartsType::HeadOnly;
		}
		else
		{
			TargetPartsType = ETargetPartsType::HeadAndBody;
		}
	}
	
	FConformTargetMesh TargetMesh{
		.TargetPartsType = TargetPartsType,
		.BodyVertices = TargetBodyVertices,
		.BodyVertexIndices = TargetBodyVertexIndices,
		.HeadVertices = TargetHeadVertices,
		.HeadVertexIndices = TargetHeadVertexIndices
	};
	
	return TargetMesh;
}

// -------------------------------------------------------------------
// UMetaHumanCharacterEditorMeshImportTool implementation ------------
// -------------------------------------------------------------------

void UMetaHumanCharacterEditorMeshImportTool::Setup()
{
	Super::Setup();
	SetToolDisplayName(LOCTEXT("MeshImportToolName", "Mesh Import"));

	MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	UMetaHumanCharacterEditorSubsystem* MetaHumanSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
	
	MeshImportProperties = NewObject<UMetaHumanCharacterEditorMeshImportToolProperties>(this);
	AddToolPropertySource(MeshImportProperties);
	FString CharacterPathCacheString = FSoftObjectPath(MetaHumanCharacter).ToString();
	MeshImportProperties->RestoreProperties(this, CharacterPathCacheString);

	constexpr bool bEvaluatePose = true;
	MetaHumanSubsystem->SetEvaluateBodyPose(MetaHumanCharacter, bEvaluatePose);
	MeshImportProperties->HeadDelta = MetaHumanSubsystem->GetFaceState(MetaHumanCharacter)->GetSettings().GlobalVertexDeltaScale();
	MeshImportProperties->BodyDelta = MetaHumanSubsystem->GetBodyState(MetaHumanCharacter)->GetGlobalDeltaScale();
	
	KeyPointsMechanic3D = NewObject<UMeshTarget3DKeyPointMechanic>(this);
	KeyPointsMechanic3D->Setup(this);
	KeyPointsMechanic3D->SetManipulatorsScale(MeshImportProperties->KeyPointsScale);

	ContourMechanic = NewObject<UMeshTargetContourMechanic>(this);
	ContourMechanic->Setup(this);

	OnAsyncConformIterationDelegateHandle = MetaHumanSubsystem->OnAsyncMeshConformIteration(MetaHumanCharacter).AddWeakLambda(this, [this] (const FMetaHumanRigEvaluatedState& InBodyVerticesAndNormals, const FMetaHumanRigEvaluatedState& InFaceVerticesAndNormals)
	{
		constexpr bool bRebuildKeyPoints = false;
		OnCharacterVerticesChanged(InBodyVerticesAndNormals.Vertices, InFaceVerticesAndNormals.Vertices, bRebuildKeyPoints);
	});

	OnAsyncConformCompleteDelegateHandle = MetaHumanSubsystem->OnAsyncMeshConformCompleted(MetaHumanCharacter).AddWeakLambda(this, [this] (bool bSuccess, bool bWasCancelled)
	{
		MeshImportProperties->OnAsyncConformComplete(bSuccess, bWasCancelled);
		constexpr bool bRebuildKeyPoints = false;
		OnCharacterStateChanged(bRebuildKeyPoints);
	});

	OnBodyStateChangedDelegateHandle = MetaHumanSubsystem->OnBodyStateChanged(MetaHumanCharacter).AddWeakLambda(this, [this]
	{
		constexpr bool bRebuildKeyPoints = true;
		OnCharacterStateChanged(bRebuildKeyPoints);
	});

	OnTargetMeshKeyPointsChangedDelegateHandle = MetaHumanSubsystem->OnTargetMeshKeyPointsChanged(MetaHumanCharacter).AddWeakLambda(this, [this]
	{
		if (!bIsRebuildingKeyPoints && KeyPointsMechanic3D && KeyPointsMechanic3D->IsInitialized())
		{
			TGuardValue<bool> RebuildGuard(bIsRebuildingKeyPoints, true);
			Initialize3DKeyPoints();
		}
	});

	OnPreviewMaterialChangedFromGrayDelagateHandle = MetaHumanSubsystem->OnPreviewMaterialChanged(MetaHumanCharacter).AddWeakLambda(this, [this] 
	{
		MeshImportProperties->bUseGrayMaterialOnMetaHuman = false;
	});
	
	MeshTargetScene = NewObject<UMetaHumanCharacterEditorMeshImportTargetScene>(this);
	if (TStrongObjectPtr<UWorld> TargetWorldPtr = TargetWorld.Pin())
	{
		MeshTargetScene->Initialize(MetaHumanCharacter, TargetWorldPtr.Get());
		
		TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> BodyState = UMetaHumanCharacterEditorSubsystem::Get()->GetBodyState(MetaHumanCharacter);
		TSharedRef<const FMetaHumanCharacterIdentity::FState> FaceState = UMetaHumanCharacterEditorSubsystem::Get()->GetFaceState(MetaHumanCharacter);
		MeshTargetScene->BuildCharacterDynamicMeshes(BodyState->GetVerticesAndVertexNormals().Vertices, FaceState->Evaluate().Vertices, MeshImportProperties->bShowBodyModelMesh);
	}

	
	// Restore the last used target mesh so the import tool opens in the same state as when it was last used
	const FMetaHumanCharacterTargetMeshKey& LastKey = MetaHumanCharacter->LastTargetMeshKey;
	if (!LastKey.BodyMesh.IsNull() || !LastKey.HeadMesh.IsNull())
	{
		MeshImportProperties->bUseCharacterParts = true;
		MeshImportProperties->Mode = EMetaHumanMeshImportMode::MeshParts;
		MeshImportProperties->BodyMesh = LastKey.BodyMesh;
		MeshImportProperties->HeadMesh = LastKey.HeadMesh;
	}
	else if (!LastKey.CombinedMesh.IsNull())
	{
		MeshImportProperties->bUseCharacterParts = false;
		MeshImportProperties->Mode = EMetaHumanMeshImportMode::Single;
		MeshImportProperties->CombinedMesh = LastKey.CombinedMesh;
	}

	if (!IsBodyStateMatchingTargetPosedState(LastKey))
	{
		UE_LOGF(LogMetaHumanCharacterEditor, Warning, "MetaHuman body state does not match the target posed state for the restored target mesh key.");
	}

	OnTargetMeshChange();

	MeshImportProperties->UpdateKeyPointVisibility();

	// Update MH Materials
	UpdateTargetMeshMaterial();

	if(MeshImportProperties->bUseGrayMaterialOnMetaHuman)
	{
		UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();

		LastUsedPreviewMaterial = MetaHumanCharacter->PreviewMaterialType;
		Subsystem->UpdateCharacterPreviewMaterial(MetaHumanCharacter, EMetaHumanCharacterSkinPreviewMaterial::Gray);

		Subsystem->UpdateTranslucencyOnActor(MetaHumanCharacter, 1.0f - MeshImportProperties->MetaHumanOpacity);
		Subsystem->UpdateMatcapMaterialColorOnActor(MetaHumanCharacter, MeshImportProperties->MetaHumanMeshColor);
		Subsystem->SetGuideTexturesOnActor(MetaHumanCharacter, MeshImportProperties->bUseGuidesTextureOnMetaHuman);
	}

	if(MeshImportProperties->bUseGrayMaterialOnMesh && MeshImportProperties->bUseGrayMaterialOnMetaHuman)
	{
		switch (MeshImportProperties->Overlay)
		{
			case EMetaHumanCharacterOverlay::OverlayMesh:
				MeshTargetScene->SetMeshOverlay(true);
				UMetaHumanCharacterEditorSubsystem::Get()->UpdateOverlayOnActor(MetaHumanCharacter, false);
				break;
			case EMetaHumanCharacterOverlay::OverlayMetaHuman:
				MeshTargetScene->SetMeshOverlay(false);
				UMetaHumanCharacterEditorSubsystem::Get()->UpdateOverlayOnActor(MetaHumanCharacter, true);
				break;
			case EMetaHumanCharacterOverlay::NoOverlay:
				MeshTargetScene->SetMeshOverlay(false);
				UMetaHumanCharacterEditorSubsystem::Get()->UpdateOverlayOnActor(MetaHumanCharacter, false);
				break;
			default:
				break;
		}
	}

	// Register right-click drag behavior for keypoint interaction.
    // Left-click (from base class) handles character mesh; both require Ctrl to create/remove keypoints.
    ULocalClickDragInputBehavior* RightClickBehavior = NewObject<ULocalClickDragInputBehavior>(this);
    RightClickBehavior->SetUseRightMouseButton();

	RightClickBehavior->CanBeginClickDragFunc = [this](const FInputDeviceRay& PressPos) -> FInputRayHit
	{
		FHitResult OutHit;

		// Check manipulators first
		if (KeyPointsMechanic3D->HitTest(PressPos.WorldRay, OutHit))
		{
			return FInputRayHit(OutHit.Distance);
		}

		// Mesh hit is only used for Ctrl+RMB keypoint operations; without Ctrl let the
		// viewport handle RMB for zooming even when the cursor is over the mesh
		if (!FSlateApplication::Get().GetModifierKeys().IsControlDown())
		{
			return FInputRayHit();
		}

		constexpr bool bTestTarget = true;
		constexpr bool bTestChar = false;
		constexpr bool bSelectVertexId = true;

		FMetaHumanTargetHitResult HitResult;
		if (MeshTargetScene->HitTestMesh(PressPos.WorldRay, bTestTarget, bTestChar, bSelectVertexId, HitResult))
		{
			LastHitResult = HitResult;
			return FInputRayHit(HitResult.HitResult.Distance);
		}

		return FInputRayHit();
	};

    RightClickBehavior->OnClickPressFunc = [this](const FInputDeviceRay& PressPos)
    {
		bRightClickActive = true;
        LastWorldRay = PressPos.WorldRay;
        KeyPointsMechanic3D->OnBeginDrag(GetCtrlToggle(), /*bRightClick=*/true, GetShiftToggle());
    };

    RightClickBehavior->OnClickDragFunc = [this](const FInputDeviceRay& DragPos)
    {
        LastWorldRay = DragPos.WorldRay;
    };

    RightClickBehavior->OnClickReleaseFunc = [this](const FInputDeviceRay& ReleasePos)
    {
        LastWorldRay = ReleasePos.WorldRay;
        KeyPointsMechanic3D->OnEndDrag(LastHitResult);
		bRightClickActive = false;
		UpdateSelectedPointFromMechanic();
    };

    RightClickBehavior->Initialize();
    AddInputBehavior(RightClickBehavior);

	InputProcessor = MakeShared<FMeshImportToolInputProcessor>(this);
	FSlateApplication::Get().RegisterInputPreProcessor(InputProcessor);
}


void UMetaHumanCharacterEditorMeshImportTool::Shutdown(EToolShutdownType InShutdownType)
{

	UMetaHumanCharacterEditorSubsystem* MetaHumanSubsystem = UMetaHumanCharacterEditorSubsystem::Get();

	if (OnAsyncConformIterationDelegateHandle.IsValid())
	{
		MetaHumanSubsystem->OnAsyncMeshConformIteration(MetaHumanCharacter).Remove(OnAsyncConformIterationDelegateHandle);
	}

	if (OnAsyncConformCompleteDelegateHandle.IsValid())
	{
		MetaHumanSubsystem->OnAsyncMeshConformCompleted(MetaHumanCharacter).Remove(OnAsyncConformCompleteDelegateHandle);
	}

	if (OnBodyStateChangedDelegateHandle.IsValid())
	{
		MetaHumanSubsystem->OnBodyStateChanged(MetaHumanCharacter).Remove(OnBodyStateChangedDelegateHandle);
	}

	if (OnTargetMeshKeyPointsChangedDelegateHandle.IsValid())
	{
		MetaHumanSubsystem->OnTargetMeshKeyPointsChanged(MetaHumanCharacter).Remove(OnTargetMeshKeyPointsChangedDelegateHandle);
	}

	if (OnPreviewMaterialChangedFromGrayDelagateHandle.IsValid())
	{
		MetaHumanSubsystem->OnPreviewMaterialChanged(MetaHumanCharacter).Remove(OnPreviewMaterialChangedFromGrayDelagateHandle);
	}

	// Cancel any in-flight target mesh load
	if (TargetMeshStreamableHandle.IsValid())
	{
		TargetMeshStreamableHandle->CancelHandle();
		TargetMeshStreamableHandle.Reset();
	}
	bIsLoadingTargetMesh = false;
	if (TSharedPtr<SNotificationItem> Notification = TargetMeshLoadNotification.Pin())
	{
		Notification->SetCompletionState(SNotificationItem::CS_None);
		Notification->ExpireAndFadeout();
	}

	// Cancel async process if running
	MetaHumanSubsystem->CancelMeshAsyncProcess(MetaHumanCharacter);

	if (InputProcessor.IsValid())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(InputProcessor);
		InputProcessor.Reset();
	}
	
	constexpr bool bEvaluatePose = false;
	MetaHumanSubsystem->SetEvaluateBodyPose(MetaHumanCharacter, bEvaluatePose);

	if (bNeedsFullUpdate)
	{
		MetaHumanSubsystem->CommitBodyState(MetaHumanCharacter, MetaHumanSubsystem->GetBodyState(MetaHumanCharacter), UMetaHumanCharacterEditorSubsystem::EBodyMeshUpdateMode::Full);
	}
	else
	{
		MetaHumanSubsystem->CommitBodyState(MetaHumanCharacter, MetaHumanSubsystem->GetBodyState(MetaHumanCharacter), UMetaHumanCharacterEditorSubsystem::EBodyMeshUpdateMode::Minimal);
	}

	KeyPointsMechanic3D->Shutdown();
	ContourMechanic->Shutdown();
	MeshTargetScene->Shutdown();
	
	FString CharacterPathCacheString = FSoftObjectPath(MetaHumanCharacter).ToString();
	MeshImportProperties->SaveProperties(this, CharacterPathCacheString);
	
	GetToolManager()->DisplayMessage(FText(), EToolMessageLevel::UserError);
	
	SetViewportClient(nullptr);
	
	// Update MH materials
	if(LastUsedPreviewMaterial.IsSet() && MetaHumanCharacter->PreviewMaterialType != LastUsedPreviewMaterial)
	{
		UMetaHumanCharacterEditorSubsystem::Get()->UpdateCharacterPreviewMaterial(MetaHumanCharacter, LastUsedPreviewMaterial.GetValue());
	}

	Super::Shutdown(InShutdownType);
}

void UMetaHumanCharacterEditorMeshImportTool::UpdateMeshLocationFromOffset() const
{
	MeshTargetScene->SetMeshLocation(MeshImportProperties->MeshOffset);		
	KeyPointsMechanic3D->UpdateComponentTransform();
	ContourMechanic->UpdateComponentTransform();
}

void UMetaHumanCharacterEditorMeshImportTool::Initialize3DKeyPoints()
{
	FMetaHumanCharacterTargetMeshKey TargetMeshKey = MeshImportProperties->GetTargetMeshKey();

	KeyPointsMechanic3D->Initialize(MetaHumanCharacter,
		TargetMeshKey,
		UMetaHumanCharacterEditorSubsystem::Get()->GetBodyState(MetaHumanCharacter),
		UMetaHumanCharacterEditorSubsystem::Get()->GetFaceState(MetaHumanCharacter),
		MeshTargetScene);
}

void UMetaHumanCharacterEditorMeshImportTool::OnCharacterStateChanged(bool bRebuildKeyPoints, bool bRebuildDynamicMeshes)
{
	TSharedRef<FMetaHumanCharacterBodyIdentity::FState> BodyState = UMetaHumanCharacterEditorSubsystem::Get()->CopyBodyState(MetaHumanCharacter);
	TSharedRef<const FMetaHumanCharacterIdentity::FState> FaceState = UMetaHumanCharacterEditorSubsystem::Get()->GetFaceState(MetaHumanCharacter);
	
	constexpr bool bEvaluatePose = true;
	BodyState->SetEvaluatePose(bEvaluatePose);
	
	TArray<FVector3f> BodyVertices = BodyState->GetVerticesAndVertexNormals().Vertices;
	TArray<FVector3f> FaceVertices = FaceState->Evaluate().Vertices;
	
	OnCharacterVerticesChanged(BodyVertices, FaceVertices, bRebuildKeyPoints, bRebuildDynamicMeshes);
}

void UMetaHumanCharacterEditorMeshImportTool::OnCharacterVerticesChanged(const TArray<FVector3f>& InBodyVertices, const TArray<FVector3f>& InFaceVertices, bool bRebuildKeyPoints, bool bRebuildDynamicMeshes)
{
	if (bRebuildDynamicMeshes)
	{
		MeshTargetScene->BuildCharacterDynamicMeshes(InBodyVertices, InFaceVertices, MeshImportProperties->bShowBodyModelMesh);
	}

	if (bRebuildKeyPoints)
	{
		Initialize3DKeyPoints();
	}
	else
	{
		KeyPointsMechanic3D->UpdateCharacterManipulatorPositions(InBodyVertices, InFaceVertices, UMetaHumanCharacterEditorSubsystem::Get()->GetFaceState(MetaHumanCharacter));	
	}
}

bool UMetaHumanCharacterEditorMeshImportTool::HitTest(const FRay& InRay, FHitResult& OutHit)
{
	LastHitResult.HitResult = FHitResult();
	LastHitResult.HitMeshType = EHitMeshType::None;
	LastHitResult.HitVertexID = INDEX_NONE;
	
	if (KeyPointsMechanic3D->HitTest(InRay, OutHit))
	{
		return true;
	}

	bool bTestTarget = true;
	bool bTestChar = !bRightClickActive;
	constexpr bool bSelectVertexId = true;
	FMetaHumanTargetHitResult HitResult;
	if (MeshTargetScene->HitTestMesh(InRay, bTestTarget, bTestChar, bSelectVertexId,HitResult))
	{
		LastHitResult = HitResult;
		OutHit = LastHitResult.HitResult;	
		return true;
	}
	
	return false;
}

FInputRayHit UMetaHumanCharacterEditorMeshImportTool::CanBeginClickDragSequence(const FInputDeviceRay& PressPos)
{
	FHitResult OutHit;

	if (KeyPointsMechanic3D->HitTest(PressPos.WorldRay, OutHit))
	{
		return FInputRayHit(OutHit.Distance);
	}

	// Mesh hit is only used for Ctrl+LMB keypoint operations; without Ctrl let the
	// viewport handle LMB for orbiting even when the cursor is over the mesh
	if (!FSlateApplication::Get().GetModifierKeys().IsControlDown())
	{
		// If a keypoint is selected, claim input so we can deselect on empty click
		if (KeyPointsMechanic3D && KeyPointsMechanic3D->GetSelectedManipulator() != INDEX_NONE)
		{
			return FInputRayHit(TNumericLimits<float>::Max());  // Claim with low priority
		}

		return FInputRayHit();
	}

	constexpr bool bTestTarget = false;
	constexpr bool bTestChar = true;
	constexpr bool bSelectVertexId = true;

	FMetaHumanTargetHitResult HitResult;
	if (MeshTargetScene->HitTestMesh(PressPos.WorldRay, bTestTarget, bTestChar, bSelectVertexId, HitResult))
	{
		LastHitResult = HitResult;
		return FInputRayHit(HitResult.HitResult.Distance);
	}

	return FInputRayHit();
}

void UMetaHumanCharacterEditorMeshImportTool::OnBeginDrag(const FRay& InRay)
{
	// This function handles the left click only by default behavior
	KeyPointsMechanic3D->OnBeginDrag(GetCtrlToggle(), /*bIsRightClick*/false, GetShiftToggle());
}

void UMetaHumanCharacterEditorMeshImportTool::OnUpdateDrag(const FRay& InRay)
{
}

void UMetaHumanCharacterEditorMeshImportTool::OnEndDrag(const FRay& InRay)
{
	if (!FSlateApplication::Get().GetModifierKeys().IsAltDown())
	{
		KeyPointsMechanic3D->OnEndDrag(LastHitResult);
		UpdateSelectedPointFromMechanic();
	}
}

void UMetaHumanCharacterEditorMeshImportTool::OnPropertyModified(UObject* InPropertySet, FProperty* InProperty)
{
	if (InPropertySet != MeshImportProperties || !InProperty)
	{
		return;
	}
	
	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();

	if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, CombinedMesh) ||
		InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, BodyMesh) ||
		InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, HeadMesh) ||
		InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, bUseCharacterParts))
	{
		bTargetMeshChangePending = true;
	}
	else if(InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, bUseGrayMaterialOnMesh))
	{
		UpdateTargetMeshMaterial();
	}
	else if(InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, bUseGrayMaterialOnMetaHuman))
	{
		if(MeshImportProperties->bUseGrayMaterialOnMetaHuman)
		{
			LastUsedPreviewMaterial = MetaHumanCharacter->PreviewMaterialType;
			Subsystem->UpdateCharacterPreviewMaterial(MetaHumanCharacter, EMetaHumanCharacterSkinPreviewMaterial::Gray);

			Subsystem->UpdateTranslucencyOnActor(MetaHumanCharacter, 1.0f - MeshImportProperties->MetaHumanOpacity);
			Subsystem->UpdateMatcapMaterialColorOnActor(MetaHumanCharacter, MeshImportProperties->MetaHumanMeshColor);
			Subsystem->SetGuideTexturesOnActor(MetaHumanCharacter, MeshImportProperties->bUseGuidesTextureOnMetaHuman);
		}
		else
		{
			if(LastUsedPreviewMaterial.IsSet() && MetaHumanCharacter->PreviewMaterialType != LastUsedPreviewMaterial)
			{
				Subsystem->UpdateCharacterPreviewMaterial(MetaHumanCharacter, LastUsedPreviewMaterial.GetValue());
			}
		}
	}
	else if(InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, MeshOpacity))
	{
		UpdateTargetMeshMaterial();
	}
	else if(InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, MetaHumanOpacity))
	{
		UMetaHumanCharacterEditorSubsystem::Get()->UpdateTranslucencyOnActor(MetaHumanCharacter, 1.0f - MeshImportProperties->MetaHumanOpacity);
	}
	else if(InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, MeshColor))
	{
		UpdateTargetMeshMaterial();
	}
	else if(InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, MetaHumanMeshColor))
	{
		Subsystem->UpdateMatcapMaterialColorOnActor(MetaHumanCharacter, MeshImportProperties->MetaHumanMeshColor);
	}
	else if(InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, Overlay))
	{
		switch (MeshImportProperties->Overlay)
		{
			case EMetaHumanCharacterOverlay::OverlayMesh:
				MeshTargetScene->SetMeshOverlay(true);
				Subsystem->UpdateOverlayOnActor(MetaHumanCharacter, false);
				break;
			case EMetaHumanCharacterOverlay::OverlayMetaHuman:
				MeshTargetScene->SetMeshOverlay(false);
				Subsystem->UpdateOverlayOnActor(MetaHumanCharacter, true);
				break;
			case EMetaHumanCharacterOverlay::NoOverlay:
				MeshTargetScene->SetMeshOverlay(false);
				Subsystem->UpdateOverlayOnActor(MetaHumanCharacter, false);
				break;
			default:
				break;
		}
	}
	else if(InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, bUseGuidesTextureOnMetaHuman))
	{
		Subsystem->SetGuideTexturesOnActor(MetaHumanCharacter, MeshImportProperties->bUseGuidesTextureOnMetaHuman);
	}
	else if(InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, bShowBodyModelMesh) ||
		InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, bShowBodyModelAPose))
	{
		TSharedRef<FMetaHumanCharacterBodyIdentity::FState> BodyState = Subsystem->CopyBodyState(MetaHumanCharacter);
		const bool bEvaluatePose = !MeshImportProperties->bShowBodyModelAPose;
		BodyState->SetEvaluatePose(bEvaluatePose);
		TSharedRef<const FMetaHumanCharacterIdentity::FState> FaceState = Subsystem->GetFaceState(MetaHumanCharacter);
		MeshTargetScene->BuildCharacterDynamicMeshes(BodyState->GetVerticesAndVertexNormals().Vertices, FaceState->Evaluate().Vertices, MeshImportProperties->bShowBodyModelMesh);
	}
	else if(InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, bShowMetaHumanAPose))
	{
		Subsystem->SetEvaluateBodyPose(MetaHumanCharacter, !MeshImportProperties->bShowMetaHumanAPose);
	}
	else if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, KeyPointsScale))
	{
		KeyPointsMechanic3D->SetManipulatorsScale(MeshImportProperties->KeyPointsScale);
	}
	else if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, bShowFacialTracking) ||
			 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, bEditFacialCurves) ||
			 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, TrackingCurvesColor)||
			 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, TrackingPointsColor) ||
			 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, TrackingPointsSize))
	{
		OnUpdateFacialTrackingCurvesDelegate.Broadcast();
	}
	else if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, CustomKeyPointsColor))
	{
		KeyPointsMechanic3D->SetTargetManipulatorsColor(MeshImportProperties->CustomKeyPointsColor);
	}
	else if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, MHKeyPointsColor))
	{
		KeyPointsMechanic3D->SetCharacterManipulatorsColor(MeshImportProperties->MHKeyPointsColor);
	}
	else if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, bShowCustomKeyPoints) ||
			 InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, bShowPresetKeyPoints))
	{
		MeshImportProperties->UpdateKeyPointVisibility();
	}

	UpdateMeshLocationFromOffset();
}

TSharedPtr<FMetaHumanCurveDataController> UMetaHumanCharacterEditorMeshImportTool::GetCurveDataController() const
{
	return ContourMechanic ? ContourMechanic->GetCurveDataController() : nullptr;
}

UTexture* UMetaHumanCharacterEditorMeshImportTool::GetTrackingImageTexture() const
{
	return ContourMechanic ? ContourMechanic->GetTrackingImageTexture() : nullptr;
}

FIntPoint UMetaHumanCharacterEditorMeshImportTool::GetTrackingImageSize() const
{
	FIntPoint OutImageSize = FIntPoint::ZeroValue;
	if (ContourMechanic)
	{
		OutImageSize = ContourMechanic->GetTrackingImageSize();
	}
	return OutImageSize;
}

void UMetaHumanCharacterEditorMeshImportTool::RemoveAllKeyPoints()
{
	if(KeyPointsMechanic3D)
	{ 
		KeyPointsMechanic3D->RemoveAllKeyPoints();
	}
}

void UMetaHumanCharacterEditorMeshImportTool::DeleteFaceCurves()
{
	if (ContourMechanic)
	{
		ContourMechanic->DeleteFaceCurves();
	}
}

bool UMetaHumanCharacterEditorMeshImportTool::HasFaceCurves() const
{
	return ContourMechanic && ContourMechanic->HasTrackingResults();
}

bool UMetaHumanCharacterEditorMeshImportTool::IsBodyStateMatchingTargetPosedState(const FMetaHumanCharacterTargetMeshKey& InTargetMeshKey) const
{
	if (InTargetMeshKey.BodyMesh.IsNull() && InTargetMeshKey.HeadMesh.IsNull() && InTargetMeshKey.CombinedMesh.IsNull())
	{
		return true;
	}

	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();

	// Load and deserialize the target posed body state for the given key
	FSharedBuffer PosedBodyStateBuffer = MetaHumanCharacter->GetBodyTargetPoseStateData(InTargetMeshKey);
	if (PosedBodyStateBuffer.IsNull())
	{
		return true;
	}

	TSharedRef<FMetaHumanCharacterBodyIdentity::FState> TargetBodyState = Subsystem->CopyBodyState(MetaHumanCharacter);
	if (!TargetBodyState->Deserialize(PosedBodyStateBuffer))
	{
		return false;
	}

	// Compare GUI controls between the target posed state and the current body state
	TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> CurrentBodyState = Subsystem->GetBodyState(MetaHumanCharacter);

	const TArray<float> TargetGuiControls = TargetBodyState->GetBodyModelCoefficients();
	const TArray<float> CurrentGuiControls = CurrentBodyState->GetBodyModelCoefficients();

	if (TargetGuiControls != CurrentGuiControls)
	{
		return false;
	}

	// Compare the face model coefficients stored at the time the target pose was serialized
	// against the current face state's model coefficients
	const TArray<float> StoredFaceCoefficients = MetaHumanCharacter->GetFaceModelCoefficientsAtTargetPose(InTargetMeshKey);
	if (StoredFaceCoefficients.IsEmpty())
	{
		return false;
	}

	TSharedRef<const FMetaHumanCharacterIdentity::FState> CurrentFaceState = Subsystem->GetFaceState(MetaHumanCharacter);
	TArray<float> CurrentFaceModelCoefficients;
	CurrentFaceState->GetFaceModelCoefficients(CurrentFaceModelCoefficients);

	return StoredFaceCoefficients == CurrentFaceModelCoefficients;
}

void UMetaHumanCharacterEditorMeshImportTool::UpdateSelectedPointFromMechanic()
{
	FVector SelectedPos;
	if (KeyPointsMechanic3D->GetSelectedManipulatorWorldPosition(SelectedPos))
	{
		if (TSharedPtr<FMetaHumanCharacterViewportClient> Client = ViewportClient.Pin())
		{
			Client->SetSelectedPoint(SelectedPos);
		}
	}
}

void UMetaHumanCharacterEditorMeshImportTool::SetBodyDelta(float InBodyDelta, bool bRebuildDynamicMeshes)
{
	UMetaHumanCharacterEditorSubsystem::Get()->SetBodyGlobalDeltaScale(MetaHumanCharacter, InBodyDelta);

	constexpr bool bRebuildKeyPoints = false;
	OnCharacterStateChanged(bRebuildKeyPoints, bRebuildDynamicMeshes);
}

void UMetaHumanCharacterEditorMeshImportTool::SetHeadDelta(float InHeadDelta, bool bRebuildDynamicMeshes)
{
	TSharedRef<FMetaHumanCharacterIdentity::FState> FaceState = UMetaHumanCharacterEditorSubsystem::Get()->CopyFaceState(MetaHumanCharacter);
	FMetaHumanCharacterIdentity::FSettings FaceStateSettings = FaceState->GetSettings();
	FaceStateSettings.SetGlobalVertexDeltaScale(InHeadDelta);
	FaceState->SetSettings(FaceStateSettings);
	UMetaHumanCharacterEditorSubsystem::Get()->ApplyFaceState(MetaHumanCharacter, FaceState);

	constexpr bool bRebuildKeyPoints = false;
	OnCharacterStateChanged(bRebuildKeyPoints, bRebuildDynamicMeshes);
}

void UMetaHumanCharacterEditorMeshImportTool::DeselectAllKeyPoints()
{
	if (KeyPointsMechanic3D)
	{
		KeyPointsMechanic3D->DeselectAll();
	}
}

void UMetaHumanCharacterEditorMeshImportTool::SetViewportClient(const TSharedPtr<FMetaHumanCharacterViewportClient>& InViewportClient)
{
	if (ViewportClient.IsValid())
	{
		TSharedPtr<FMetaHumanCharacterViewportClient> OldClient = ViewportClient.Pin();
		OldClient->SelectPointHitProvider = nullptr;
		OldClient->OnSelectPointOrbitStarted.RemoveAll(this);
		OldClient->ClearShortcuts();
	}

	ViewportClient = InViewportClient;

	if (ViewportClient.IsValid())
	{
		TSharedPtr<FMetaHumanCharacterViewportClient> Client = ViewportClient.Pin();

		Client->OnSelectPointOrbitStarted.AddUObject(this, &UMetaHumanCharacterEditorMeshImportTool::DeselectAllKeyPoints);

		TWeakObjectPtr<UMetaHumanCharacterEditorMeshImportTool> WeakThis = this;
		Client->SelectPointHitProvider = [WeakThis](const FRay& InRay, FVector& OutPoint) -> bool
		{
			UMetaHumanCharacterEditorMeshImportTool* Tool = WeakThis.Get();
			if (!Tool)
			{
				return false;
			}

			// Try MetaHuman mesh first
			if (const UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get())
			{
				FVector HitNormal;
				if (Subsystem->SelectBodyVertex(Tool->MetaHumanCharacter, InRay, OutPoint, HitNormal) != INDEX_NONE)
				{
					return true;
				}
			}

			// Fall back to custom target mesh
			FMetaHumanTargetHitResult HitResult;
			if (Tool->MeshTargetScene && Tool->MeshTargetScene->HitTestMesh(InRay, /*bTestTarget*/true, /*bTestChar*/false, /*bSelectVertexId*/false, HitResult))
			{
				OutPoint = HitResult.HitResult.Location;
				return true;
			}

			return false;
		};
		// Update shortcuts in viewport client

		ViewportClient.Pin()->SetShortcuts
		(
			{
				{ LOCTEXT("AddKeyPointMH_ShortcutKey", "Add Key Point (MetaHuman)"), LOCTEXT("AddKeyPointMH_ShortcutValue", "CTRL + LMB Click") },
				{ LOCTEXT("AddKeyPointMesh_ShortcutKey", "Add Key Point (TargetMesh)"), LOCTEXT("AddKeyPointMesh_ShortcutValue", "CTRL + RMB Click") },
				{ LOCTEXT("RemoveKeyPointMH_ShortcutKey", "Remove Key Point (MetaHuman)"), LOCTEXT("RemoveKeyPointMH_ShortcutValue", "CTRL + SHIFT + LMB Click") },
				{ LOCTEXT("RemoveKeyPointMesh_ShortcutKey", "Remove Key Point (TargetMesh)"), LOCTEXT("RemoveKeyPointMesh_ShortcutValue", "CTRL + SHIFT + RMB Click") }
			}
		);
	}
}

void UMetaHumanCharacterEditorMeshImportTool::OnTick(float InDeltaTime)
{
	if (bTargetMeshChangePending)
	{
		if (!IsBodyStateMatchingTargetPosedState(MeshImportProperties->GetTargetMeshKey()))
		{
			UE_LOGF(LogMetaHumanCharacterEditor, Warning, "MetaHuman body state does not match the target posed state for the restored target mesh key.");
		}
		
		bTargetMeshChangePending = false;
		OnTargetMeshChange();
	}

	if (KeyPointsMechanic3D->IsDraggingManipulator())
	{
		EHitMeshType ManipulatorHitType = KeyPointsMechanic3D->GetDraggingManipulatorHitMeshType();
		bool bHitTestTarget = ManipulatorHitType == EHitMeshType::TargetBody || ManipulatorHitType == EHitMeshType::TargetHead;
		bool bHitTestChar = !bHitTestTarget;
		constexpr bool bSelectVertexId = true;
		FMetaHumanTargetHitResult HitResult;
		if (MeshTargetScene->HitTestMesh(LastWorldRay, bHitTestTarget, bHitTestChar, bSelectVertexId, HitResult))
		{
			LastHitResult = HitResult;
			KeyPointsMechanic3D->UpdateDraggingManipulatorPosition(LastHitResult);
			if (TSharedPtr<FMetaHumanCharacterViewportClient> Client = ViewportClient.Pin())
			{
				Client->SetSelectedPoint(LastHitResult.HitResult.Location);
			}
		}
	}
}

void UMetaHumanCharacterEditorMeshImportTool::Render(IToolsContextRenderAPI* InRenderAPI)
{
	Super::Render(InRenderAPI);
	ContourMechanic->Render(InRenderAPI);
	
	if (!MeshImportProperties->bShowKeyPoints)
	{
		return;
	}
	
	KeyPointsMechanic3D->Render(InRenderAPI);

	if (FPrimitiveDrawInterface* PDI = InRenderAPI->GetPrimitiveDrawInterface())
	{
		// See if there is a better way to check if FHitResult is valid
		if (GetCtrlToggle() && LastHitResult.HitResult.IsValidBlockingHit())
		{
			const FVector StartPoint = LastHitResult.HitResult.Location;
			const FVector EndPoint = LastHitResult.HitResult.Location + LastHitResult.HitResult.Normal * 5.0;
			const FLinearColor Color = (LastHitResult.HitMeshType == EHitMeshType::TargetBody || LastHitResult.HitMeshType == EHitMeshType::TargetHead) ? FLinearColor::Blue : FLinearColor::Red;
			constexpr uint8 DepthPriorityGroup = 0;
			constexpr float DepthBias = 0.0f;
			constexpr float Thickness = 0.0f;
			constexpr bool bScreenSpace = false;
			PDI->DrawLine(StartPoint,
				EndPoint,
				Color,
				DepthPriorityGroup,
				Thickness,
				DepthBias,
				bScreenSpace);
		}
	}
}

void UMetaHumanCharacterEditorMeshImportTool::DrawHUD(FCanvas* InCanvas, IToolsContextRenderAPI* InRenderAPI)
{
	Super::DrawHUD(InCanvas, InRenderAPI);
	if (!MeshImportProperties->bShowKeyPoints)
	{
		return;
	}
	
	KeyPointsMechanic3D->DrawHUD(InCanvas, InRenderAPI);
}

void UMetaHumanCharacterEditorMeshImportTool::OnTargetMeshChange()
{
	// Cancel any in-flight load
	if (TargetMeshStreamableHandle.IsValid())
	{
		TargetMeshStreamableHandle->CancelHandle();
		TargetMeshStreamableHandle.Reset();
	}

	// Dismiss any existing loading notification
	if (TSharedPtr<SNotificationItem> Notification = TargetMeshLoadNotification.Pin())
	{
		Notification->SetCompletionState(SNotificationItem::CS_None);
		Notification->ExpireAndFadeout();
	}

	// Collect soft paths to load
	TArray<FSoftObjectPath> PathsToLoad;
	if (MeshImportProperties->bUseCharacterParts)
	{
		if (!MeshImportProperties->BodyMesh.IsNull())
		{
			PathsToLoad.Add(MeshImportProperties->BodyMesh.ToSoftObjectPath());
		}
		if (!MeshImportProperties->HeadMesh.IsNull())
		{
			PathsToLoad.Add(MeshImportProperties->HeadMesh.ToSoftObjectPath());
		}
	}
	else
	{
		if (!MeshImportProperties->CombinedMesh.IsNull())
		{
			PathsToLoad.Add(MeshImportProperties->CombinedMesh.ToSoftObjectPath());
		}
	}

	// Persist the current mesh selection so the tool can restore it next time it opens
	MetaHumanCharacter->LastTargetMeshKey = MeshImportProperties->GetTargetMeshKey();
	MetaHumanCharacter->MarkPackageDirty();

	// Clear existing target mesh before loading the new one
	MeshTargetScene->ApplyBuiltDynamicMeshes(
		MeshImportProperties->bUseCharacterParts, nullptr, nullptr,
		nullptr, nullptr, nullptr,
		FVector::ZeroVector);
	KeyPointsMechanic3D->Clear();
	ContourMechanic->Clear();
	OnUpdateFacialTrackingCurvesDelegate.Broadcast();
	
	if (!PathsToLoad.IsEmpty())
	{
		bIsLoadingTargetMesh = true;

		FNotificationInfo Info(LOCTEXT("LoadingTargetMesh", "Loading Target Mesh..."));
		Info.bFireAndForget = false;
		TargetMeshLoadNotification = FSlateNotificationManager::Get().AddNotification(Info);
		if (TSharedPtr<SNotificationItem> Notification = TargetMeshLoadNotification.Pin())
		{
			Notification->SetCompletionState(SNotificationItem::CS_Pending);
		}

		// Request async load
		FStreamableManager& StreamableManager = UAssetManager::GetStreamableManager();
		TargetMeshStreamableHandle = StreamableManager.RequestAsyncLoad(
			PathsToLoad,
			FStreamableDelegate::CreateUObject(this, &UMetaHumanCharacterEditorMeshImportTool::OnTargetMeshLoaded));
	}
}


void UMetaHumanCharacterEditorMeshImportTool::OnTargetMeshLoaded()
{
	TargetMeshStreamableHandle.Reset();

	// Resolve loaded UObjects and extract mesh descriptions (game thread)
	bool bUseCharacterParts = MeshImportProperties->bUseCharacterParts;
	UObject* BodyMeshObj = nullptr;
	UObject* HeadMeshObj = nullptr;
	UObject* CombinedMeshObj = nullptr;
	FMeshDescription* BodyMeshDesc = nullptr;
	FMeshDescription* HeadMeshDesc = nullptr;
	
	if (bUseCharacterParts)
	{
		BodyMeshObj = MeshImportProperties->BodyMesh.Get();
		HeadMeshObj = MeshImportProperties->HeadMesh.Get();
		BodyMeshDesc = UE::MetaHuman::GetMeshDescription(BodyMeshObj);
		HeadMeshDesc = UE::MetaHuman::GetMeshDescription(HeadMeshObj);
	}
	else
	{
		CombinedMeshObj = MeshImportProperties->CombinedMesh.Get();
		BodyMeshDesc = UE::MetaHuman::GetMeshDescription(CombinedMeshObj);
	}

	TWeakObjectPtr<UMetaHumanCharacterEditorMeshImportTool> WeakThis(this);

	// Convert mesh descriptions to dynamic meshes on worker thread (the expensive part)
	Async(EAsyncExecution::ThreadPool,
		[WeakThis, bUseCharacterParts, BodyMeshDesc, HeadMeshDesc,
		 BodyMeshObj, HeadMeshObj, CombinedMeshObj]()
	{
		TSharedPtr<FDynamicMesh3> BodyDynMesh;
		TSharedPtr<FDynamicMesh3> HeadDynMesh;

		if (BodyMeshDesc)
		{
			BodyDynMesh = MakeShared<FDynamicMesh3>();
			FMeshDescriptionToDynamicMesh Converter;
			Converter.Convert(BodyMeshDesc, *BodyDynMesh);
		}
		if (HeadMeshDesc)
		{
			HeadDynMesh = MakeShared<FDynamicMesh3>();
			FMeshDescriptionToDynamicMesh Converter;
			Converter.Convert(HeadMeshDesc, *HeadDynMesh);
		}

		// Dispatch back to game thread for component setup
		Async(EAsyncExecution::TaskGraphMainTick,
			[WeakThis, bUseCharacterParts, BodyDynMesh, HeadDynMesh,
			 BodyMeshObj, HeadMeshObj, CombinedMeshObj]()
		{
			UMetaHumanCharacterEditorMeshImportTool* This = WeakThis.Get();
			if (!This)
			{
				return;
			}
					
			FVector MeshOffset = This->MeshImportProperties->MeshOffset;

			bool bTargetMeshesBuilt = This->MeshTargetScene->ApplyBuiltDynamicMeshes(
				bUseCharacterParts, BodyDynMesh, HeadDynMesh,
				BodyMeshObj, HeadMeshObj, CombinedMeshObj,
				MeshOffset);

			if (bTargetMeshesBuilt)
			{
				// Apply material settings when mesh is changed
				This->UpdateTargetMeshMaterial();
				
				FMetaHumanCharacterTargetMeshKey TargetMeshKey = This->MeshImportProperties->GetTargetMeshKey();
				This->ContourMechanic->Initialize(This->MetaHumanCharacter, This->MeshTargetScene, TargetMeshKey);
				This->Initialize3DKeyPoints();

				UMetaHumanCharacterEditorSubsystem::Get()->SetToTargetPosedState(This->MetaHumanCharacter, TargetMeshKey);
				constexpr bool bRebuildDynamicMeshes = true;
				This->SetBodyDelta(This->MeshImportProperties->BodyDelta, bRebuildDynamicMeshes);
				This->SetHeadDelta(This->MeshImportProperties->HeadDelta, bRebuildDynamicMeshes);
				
				This->OnUpdateFacialTrackingCurvesDelegate.Broadcast();
			}

			This->bIsLoadingTargetMesh = false;

			if (TSharedPtr<SNotificationItem> Notification = This->TargetMeshLoadNotification.Pin())
			{
				Notification->SetCompletionState(SNotificationItem::CS_None);
				Notification->ExpireAndFadeout();
			}
		});
	});
}

void UMetaHumanCharacterEditorMeshImportTool::UpdateTargetMeshMaterial()
{
	if (MeshImportProperties->bUseGrayMaterialOnMesh)
	{
		MeshTargetScene->SetTargetTranslucentMaterial();
		MeshTargetScene->SetMaterialTranslucency(1.0f - MeshImportProperties->MeshOpacity);
		MeshTargetScene->SetMaterialColor(MeshImportProperties->MeshColor);
	}
	else
	{
		if (MeshImportProperties->bUseCharacterParts)
		{
			UObject* BodyMesh = MeshImportProperties->BodyMesh.LoadSynchronous();
			UObject* HeadMesh = MeshImportProperties->HeadMesh.LoadSynchronous();
			MeshTargetScene->SetTargetMaterialsFromMeshes(BodyMesh, HeadMesh);
		}
		else
		{
			UObject* Mesh = MeshImportProperties->CombinedMesh.LoadSynchronous();
			MeshTargetScene->SetTargetMaterialFromMesh(Mesh);
		}
	}
}

#undef LOCTEXT_NAMESPACE

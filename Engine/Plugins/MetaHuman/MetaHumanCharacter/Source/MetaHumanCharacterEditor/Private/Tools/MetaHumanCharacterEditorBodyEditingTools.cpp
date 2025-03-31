// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorBodyEditingTools.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorActorInterface.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "Async/Async.h"
#include "Editor/EditorEngine.h"
#include "InteractiveToolManager.h"
#include "SceneManagement.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "TargetInterfaces/DynamicMeshProvider.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"
#include "ToolTargetManager.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

extern UNREALED_API UEditorEngine* GEditor;

/**
* Body Tool Command change for undo/redo transactions.
*/
class FMetaHumanCharacterEditorBodyToolCommandChange : public FToolCommandChange
{
public:
	FMetaHumanCharacterEditorBodyToolCommandChange(
		TSharedRef<FMetaHumanCharacterBodyIdentity::FState> InOldState,
		TSharedRef<FMetaHumanCharacterBodyIdentity::FState> InNewState,
		TNotNull<UInteractiveToolManager*> InToolManager) 
		: OldState(InOldState)
		, NewState(InNewState)
		, ToolManager(InToolManager)
	{
	}

	virtual void Apply(UObject* Object) override
	{
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(Object);
		GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CommitBodyState(Character, NewState);
	}

	virtual void Revert(UObject* Object) override
	{
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(Object);
		GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CommitBodyState(Character, OldState);
	}

	virtual bool HasExpired(UObject* InObject) const override
	{
		// If the ToolManager is not valid anymore it means the asset editor was closed so mark the transaction as expired
		return !ToolManager.IsValid();
	}

private:
	TSharedRef<FMetaHumanCharacterBodyIdentity::FState> OldState;
	TSharedRef<FMetaHumanCharacterBodyIdentity::FState> NewState;

	TWeakObjectPtr<UInteractiveToolManager> ToolManager;
};


bool UMetaHumanCharacterEditorBodyToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	const int32 NumTargets = InSceneState.TargetManager->CountSelectedAndTargetableWithPredicate(InSceneState, GetTargetRequirements(), [](UActorComponent& Component)
	{
		return Component.GetOwner()->Implements<UMetaHumanCharacterEditorActorInterface>();
	});

	// Restrict the tool to a single target
	return NumTargets == 1;
}

UInteractiveTool* UMetaHumanCharacterEditorBodyToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	switch (ToolType)
	{
		case EMetaHumanCharacterBodyEditingTool::Fit:
		{
			UMetaHumanCharacterEditorBodyFitTool* BodyFitTool = NewObject<UMetaHumanCharacterEditorBodyFitTool>(InSceneState.ToolManager);
			BodyFitTool->SetTarget(Target);
			BodyFitTool->SetTargetWorld(InSceneState.World);
			return BodyFitTool;
		}
		case EMetaHumanCharacterBodyEditingTool::Legacy:
		{
			UMetaHumanCharacterEditorLegacyBodyTool* LegacyBodyTool = NewObject<UMetaHumanCharacterEditorLegacyBodyTool>(InSceneState.ToolManager);
			LegacyBodyTool->SetTarget(Target);
			return LegacyBodyTool;
		}
		case EMetaHumanCharacterBodyEditingTool::Blend:
		{
			UMetaHumanCharacterEditorBodyBlendTool* BlendTool = NewObject<UMetaHumanCharacterEditorBodyBlendTool>(InSceneState.ToolManager);
			BlendTool->SetTarget(Target);
			BlendTool->SetWorld(InSceneState.World);
			return BlendTool;
		}
	}

	return nullptr;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorBodyToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass()
		}
	);

	return TypeRequirements;
}

FMetaHumanCharacterBodyConstraintsRunner::FMetaHumanCharacterBodyConstraintsRunner(
	UMetaHumanCharacterEditorBodyFitTool* InBodyFitTool, 
	TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InOriginalState)
	: BodyFitTool(InBodyFitTool)
	// Take a copy of the passed-in state, so that the copy can be safely modified on this runner's thread
	, WorkingState(MakeShared<FMetaHumanCharacterBodyIdentity::FState>(*InOriginalState))
{
}

void FMetaHumanCharacterBodyConstraintsRunner::StartThread()
{
	bIsRunning = true;
	Thread.Reset(FRunnableThread::Create(this, TEXT("MetaHumanCharacterBodyConstraintsRunner")));
}

void FMetaHumanCharacterBodyConstraintsRunner::EvaluateBodyConstraints(const TArray<FMetaHumanCharacterBodyConstraint>& InBodyConstraints)
{
	if(bIsRunning)
	{
		EvaluationQueue.Enqueue(InBodyConstraints);
	}
	
	//trigger event here?
}

uint32 FMetaHumanCharacterBodyConstraintsRunner::Run()
{
	check(BodyFitTool.IsValid());

	while (bIsRunning)
	{
		bool bFoundConstraints = false;
		TArray<FMetaHumanCharacterBodyConstraint> BodyConstraints;

		// Only solve latest set of constraints
		while (EvaluationQueue.Dequeue(BodyConstraints))
		{
			bFoundConstraints = true;
		}

		if (bFoundConstraints)
		{
			WorkingState->EvaluateBodyConstraints(BodyConstraints);

			TSharedRef<FMetaHumanCharacterBodyIdentity::FState> UpdatedState = MakeShared<FMetaHumanCharacterBodyIdentity::FState>(*WorkingState);

			AsyncTask(ENamedThreads::GameThread, [BodyFitTool = BodyFitTool, UpdatedState]()
			{
				if (BodyFitTool.IsValid())
				{
					BodyFitTool->OnBodyConstraintEvaluationComplete(UpdatedState);
				}
			});
		}
		else
		{
			FPlatformProcess::Sleep(0.01); // Replace this with proper use of FEvent
		}
	}

	return 0;
}

void FMetaHumanCharacterBodyConstraintsRunner::Stop()
{
	bIsRunning = false;
	Thread->WaitForCompletion();
}

static TArray<FMetaHumanCharacterBodyConstraintProperties> BodyConstraintsToConstraintProperties(const TArray<FMetaHumanCharacterBodyConstraint>& InBodyConstraints)
{
	TArray<FMetaHumanCharacterBodyConstraintProperties> BodyConstraintProperties;
	for (const FMetaHumanCharacterBodyConstraint& BodyConstraint : InBodyConstraints)
	{
		FMetaHumanCharacterBodyConstraintProperties BodyConstraintProperies;
		BodyConstraintProperies.Name = BodyConstraint.Name;
		BodyConstraintProperies.bIsActive = BodyConstraint.bIsActive;
		BodyConstraintProperies.TargetMeasurement = BodyConstraint.TargetMeasurement;
		BodyConstraintProperies.ActualMeasurement = BodyConstraint.TargetMeasurement;
		BodyConstraintProperies.MinMeasurement = BodyConstraint.MinMeasurement;
		BodyConstraintProperies.MaxMeasurement = BodyConstraint.MaxMeasurement;

		BodyConstraintProperties.Add(BodyConstraintProperies);
	}
	return BodyConstraintProperties;
}

static TArray<FMetaHumanCharacterBodyConstraint> BodyConstraintPropertiesToConstraints(const TArray<FMetaHumanCharacterBodyConstraintProperties>& InBodyConstraintProperties)
{
	TArray<FMetaHumanCharacterBodyConstraint> BodyConstraints;
	for (const FMetaHumanCharacterBodyConstraintProperties& BodyConstraintProperties : InBodyConstraintProperties)
	{
		FMetaHumanCharacterBodyConstraint BodyConstraint;
		BodyConstraint.Name = BodyConstraintProperties.Name;
		BodyConstraint.bIsActive = BodyConstraintProperties.bIsActive;
		BodyConstraint.TargetMeasurement = BodyConstraintProperties.TargetMeasurement;
		BodyConstraints.Add(BodyConstraint);
	}
	return BodyConstraints;
}

void UMetaHumanCharacterEditorBodyFitTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("BodyFitToolName", "Body Fit"));

	BodyProperties = NewObject<UMetaHumanCharacterEditorBodyFitToolProperties>(this);
	AddToolPropertySource(BodyProperties);

	MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(MetaHumanCharacter);

	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	check(MetaHumanCharacterSubsystem);

	// Take a copy of the editing state
	OriginalState = MetaHumanCharacterSubsystem->CopyBodyState(MetaHumanCharacter);

	// Set blendable body and meshes if needed
	MetaHumanCharacterSubsystem->SetBlendableBodyType(MetaHumanCharacter);

	// Get initial body constraint properties form MetaHumanCharacterEditorActor
	BodyProperties->BodyConstraints = BodyConstraintsToConstraintProperties(OriginalState->GetBodyConstraints());	
	BodyProperties->WatchProperty(BodyProperties->BodyConstraints, [this](const TArray<FMetaHumanCharacterBodyConstraintProperties>& BodyConstraints) { OnBodyConstraintsChanged(BodyConstraints); });
	BodyProperties->SilentUpdateWatched();

	// Get initial contours
	UpdateActiveContours();

	BodyConstraintsRunner = MakeUnique<FMetaHumanCharacterBodyConstraintsRunner>(this, OriginalState.ToSharedRef());
	BodyConstraintsRunner->StartThread();
}

void UMetaHumanCharacterEditorBodyFitTool::Shutdown(EToolShutdownType InShutdownType)
{
	BodyConstraintsRunner->Stop();

	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

	if (InShutdownType == EToolShutdownType::Accept)
	{
		MetaHumanCharacterSubsystem->CommitBodyState(MetaHumanCharacter, MetaHumanCharacterSubsystem->GetBodyState(MetaHumanCharacter));

		// Add command change to undo stack
		TUniquePtr<FMetaHumanCharacterEditorBodyToolCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorBodyToolCommandChange>(
			OriginalState.ToSharedRef(), 
			MetaHumanCharacterSubsystem->CopyBodyState(MetaHumanCharacter),
			GetToolManager());

		GetToolManager()->GetContextTransactionsAPI()->AppendChange(MetaHumanCharacter, MoveTemp(CommandChange), LOCTEXT("BodyToolCommandChangeUndo", "Body Tool Evaluate Mesh From Constraints"));
	}
	else if (InShutdownType == EToolShutdownType::Cancel)
	{
		// Apply previous state
		MetaHumanCharacterSubsystem->ApplyBodyState(MetaHumanCharacter, OriginalState.ToSharedRef(), UMetaHumanCharacterEditorSubsystem::EBodyMeshUpdateMode::Full);
	}
}

void UMetaHumanCharacterEditorBodyFitTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();
	check(PDI);

	for (const TArray<FVector>& Contour : ActiveContours)
	{
		for (int32 PointIndex = 0; PointIndex + 1 < Contour.Num(); PointIndex++)
		{
			PDI->DrawLine(Contour[PointIndex], Contour[PointIndex + 1], FLinearColor(0.0, 1.0, 1.0), SDPG_MAX, 0.0f);
		}
	}
}

void UMetaHumanCharacterEditorBodyFitTool::OnBodyConstraintsChanged(const TArray<FMetaHumanCharacterBodyConstraintProperties>& InBodyConstraints)
{
	TArray<FMetaHumanCharacterBodyConstraint> BodyConstraints = BodyConstraintPropertiesToConstraints(InBodyConstraints);
	BodyConstraintsRunner->EvaluateBodyConstraints(BodyConstraints);
}

void UMetaHumanCharacterEditorBodyFitTool::OnBodyConstraintEvaluationComplete(TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InNewBodyState)
{
	check(IsInGameThread());

	// Just do a minimal update while the user is dragging sliders and we need interactive speeds.
	//
	// The full update will be done when they click Apply or Cancel.
	GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->ApplyBodyState(MetaHumanCharacter, InNewBodyState, UMetaHumanCharacterEditorSubsystem::EBodyMeshUpdateMode::Minimal);
	UpdateActiveContours();
}

void UMetaHumanCharacterEditorBodyFitTool::UpdateActiveContours()
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> BodyState = MetaHumanCharacterSubsystem->GetBodyState(MetaHumanCharacter);

	ActiveContours.Empty();
	int32 NumConstraints = BodyState->GetNumberOfConstraints();	
	for (int32 ConstraintIndex = 0; ConstraintIndex < NumConstraints; ConstraintIndex++)
	{
		// Update measurement
		BodyProperties->BodyConstraints[ConstraintIndex].ActualMeasurement = BodyState->GetMeasurement(ConstraintIndex);

		// Update active contour vertices
		if (BodyProperties->BodyConstraints[ConstraintIndex].bIsActive)
		{
			ActiveContours.Add(BodyState->GetContourVertices(ConstraintIndex));
		}
	}
}

EMetaHumanBodyType UMetaHumanCharacterEditorLegacyBodyToolProperties::GetMetaHumanBodyType(const UMetaHumanCharacterEditorLegacyBodyToolProperties* InLegacyBodyToolProperties)
{
	check(InLegacyBodyToolProperties);

	uint8 HeightIndex = (InLegacyBodyToolProperties->Height == EMetaHumanCharacterLegacyBodyToolHeight::Average) ? 0 : (InLegacyBodyToolProperties->Height == EMetaHumanCharacterLegacyBodyToolHeight::Short) ? 1 : 2;
	uint8 GenderIndex = uint8(InLegacyBodyToolProperties->BodyType) / 3;
	uint8 BMIIndex = uint8(InLegacyBodyToolProperties->BodyType) % 3;
	uint8 BodyTypeIndex = (GenderIndex * 9) + (HeightIndex * 3) + BMIIndex;

	EMetaHumanBodyType BodyType = EMetaHumanBodyType(BodyTypeIndex);
	return BodyType;
}

int32 UMetaHumanCharacterEditorLegacyBodyToolProperties::GetHeightFromMetaHumanBodyType(EMetaHumanBodyType InMetaHumanBodyType)
{
	int32 EnumHeightIndex = ((uint8(InMetaHumanBodyType) / 3) % 3); // 0 == med, 1 == srt, 2 == tal
	if (EnumHeightIndex == 2)
	{
		return 2; // tall height
	}
	else if (EnumHeightIndex == 1)
	{
		return 0; // short height
	}
	else
	{
		return 1; // average height
	}
}

void UMetaHumanCharacterEditorLegacyBodyToolProperties::SetPropertiesFromMetaHumanBodyType(EMetaHumanBodyType InMetaHumanBodyType, UMetaHumanCharacterEditorLegacyBodyToolProperties* OutLegacyBodyToolProperties)
{
	check(OutLegacyBodyToolProperties);

	OutLegacyBodyToolProperties->Height = EMetaHumanCharacterLegacyBodyToolHeight(GetHeightFromMetaHumanBodyType(InMetaHumanBodyType));

	uint8 LegacyBodyTypeIndex = uint8(InMetaHumanBodyType);	
	uint8 LegacyGenderTypeIndex = LegacyBodyTypeIndex / 9;
	uint8 LegacyBMITypeIndex = LegacyBodyTypeIndex % 3;

	OutLegacyBodyToolProperties->BodyType = EMetaHumanCharacterLegacyBodyToolType((LegacyGenderTypeIndex * 3) + LegacyBMITypeIndex);
}

void UMetaHumanCharacterEditorLegacyBodyTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("LegacyBodyToolName", "Legacy Body"));

	LegacyBodyProperties = NewObject<UMetaHumanCharacterEditorLegacyBodyToolProperties>(this);
	AddToolPropertySource(LegacyBodyProperties);

	MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(MetaHumanCharacter);

	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	OriginalState = Subsystem->CopyBodyState(MetaHumanCharacter);

	// Set legacy body type properties based on state
	EMetaHumanBodyType LegacyType = OriginalState->GetLegacyBodyType();
	UMetaHumanCharacterEditorLegacyBodyToolProperties::SetPropertiesFromMetaHumanBodyType(LegacyType, LegacyBodyProperties);

	LegacyBodyProperties->WatchProperty(LegacyBodyProperties->Height, [this](EMetaHumanCharacterLegacyBodyToolHeight Height) { OnBodyTypeChanged(); });
	LegacyBodyProperties->WatchProperty(LegacyBodyProperties->BodyType, [this](EMetaHumanCharacterLegacyBodyToolType BodyType) { OnBodyTypeChanged(); });
}

void UMetaHumanCharacterEditorLegacyBodyTool::Shutdown(EToolShutdownType InShutdownType)
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	if (InShutdownType == EToolShutdownType::Accept)
	{
		MetaHumanCharacterSubsystem->CommitBodyState(Character, MetaHumanCharacterSubsystem->GetBodyState(MetaHumanCharacter));

		// Add command change to undo stack
		TSharedRef<FMetaHumanCharacterBodyIdentity::FState> BodyStateCopy = MetaHumanCharacterSubsystem->CopyBodyState(MetaHumanCharacter);
		TUniquePtr<FMetaHumanCharacterEditorBodyToolCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorBodyToolCommandChange>(OriginalState.ToSharedRef(), BodyStateCopy, GetToolManager());
		GetToolManager()->GetContextTransactionsAPI()->AppendChange(Character, MoveTemp(CommandChange), LOCTEXT("BodyLegacyToolCommandChangeUndo", "Body Tool Set Legacy Body Type"));
	}
	else if (InShutdownType == EToolShutdownType::Cancel)
	{
		// Apply previous state
		MetaHumanCharacterSubsystem->ApplyBodyState(Character, OriginalState.ToSharedRef(), UMetaHumanCharacterEditorSubsystem::EBodyMeshUpdateMode::Full);
	}
}

void UMetaHumanCharacterEditorLegacyBodyTool::OnBodyTypeChanged()
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

	EMetaHumanBodyType LegacyBodyType = UMetaHumanCharacterEditorLegacyBodyToolProperties::GetMetaHumanBodyType(LegacyBodyProperties);
	MetaHumanCharacterSubsystem->SetLegacyBodyType(MetaHumanCharacter, LegacyBodyType);
}

// -----------------------------------------------------
// BodyStateChangeTransactor implementation ------------
// -----------------------------------------------------

FSimpleMulticastDelegate& UBodyStateChangeTransactor::GetStateChangedDelegate(UMetaHumanCharacter* InMetaHumanCharacter)
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	return Subsystem->OnBodyStateChanged(InMetaHumanCharacter);
}

void UBodyStateChangeTransactor::StoreSetupState(UMetaHumanCharacter* InMetaHumanCharacter)
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	OriginalState = Subsystem->CopyBodyState(InMetaHumanCharacter);
}

void UBodyStateChangeTransactor::CommitShutdownState(UInteractiveToolManager* InToolManager, UMetaHumanCharacter* InMetaHumanCharacter, EToolShutdownType InShutdownType, const FText& InCommandChangeDescription)
{
	// If BeginDragState is valid it means the user has made some changes so we create a transaction
	// that can be reversed
	if (BeginDragState.IsValid())
	{
		UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

		if (InShutdownType == EToolShutdownType::Accept)
		{
			Subsystem->CommitBodyState(InMetaHumanCharacter, Subsystem->GetBodyState(InMetaHumanCharacter));
		}
		else if (InShutdownType == EToolShutdownType::Cancel)
		{
			Subsystem->CommitBodyState(InMetaHumanCharacter, OriginalState.ToSharedRef());
		}

		const FText CommandChangeDescription = FText::Format(LOCTEXT("BodyEditingCommandChangeTransaction", "{0} {1}"),
															 UEnum::GetDisplayValueAsText(InShutdownType),
															 InCommandChangeDescription);

		// Creates a command change that allows the user to revert back the state
		TUniquePtr<FMetaHumanCharacterEditorBodyToolCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorBodyToolCommandChange>(BeginDragState.ToSharedRef(), Subsystem->CopyBodyState(InMetaHumanCharacter), InToolManager);
		InToolManager->GetContextTransactionsAPI()->AppendChange(InMetaHumanCharacter, MoveTemp(CommandChange), CommandChangeDescription);
	}

}
	
void UBodyStateChangeTransactor::StoreBeginDragState(UMetaHumanCharacter* InMetaHumanCharacter)
{
	// Stores the face state when the drag start to allow it to be undone while the tool is active
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	BeginDragState = Subsystem->CopyBodyState(InMetaHumanCharacter);
}

void UBodyStateChangeTransactor::CommitEndDragState(UInteractiveToolManager* InToolManager, UMetaHumanCharacter* InMetaHumanCharacter, const FText& InCommandChangeDescription)
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	TUniquePtr<FMetaHumanCharacterEditorBodyToolCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorBodyToolCommandChange>(
		BeginDragState.ToSharedRef(), 
		Subsystem->CopyBodyState(InMetaHumanCharacter), 
		InToolManager);

	InToolManager->GetContextTransactionsAPI()->AppendChange(InMetaHumanCharacter, MoveTemp(CommandChange), InCommandChangeDescription);
}

TSharedRef<FMetaHumanCharacterBodyIdentity::FState> UBodyStateChangeTransactor::GetBeginDragState() const
{
	return BeginDragState.ToSharedRef();
}

// -----------------------------------------------------
// BodyBlendTool implementation ------------------------
// -----------------------------------------------------

void UMetaHumanCharacterEditorBodyBlendTool::InitStateChangeTransactor()
{
	UBodyStateChangeTransactor* BodyStateChangeTransactor = NewObject<UBodyStateChangeTransactor>(this);
	if (BodyStateChangeTransactor && BodyStateChangeTransactor->GetClass()->ImplementsInterface(UMeshStateChangeTransactorInterface::StaticClass()))
	{
		MeshStateChangeTransactor.SetInterface(Cast<IMeshStateChangeTransactorInterface>(BodyStateChangeTransactor));
		MeshStateChangeTransactor.SetObject(BodyStateChangeTransactor);
	}
}

void UMetaHumanCharacterEditorBodyBlendTool::Setup()
{
	Super::Setup();
	BlendProperties = NewObject<UMetaHumanCharacterEditorBodyBlendToolProperties>(this);
	AddToolPropertySource(BlendProperties);

	BlendProperties->RestoreProperties(this, GetCommandChangeDescription().ToString());
}

const FText UMetaHumanCharacterEditorBodyBlendTool::GetDescription() const
{
	return LOCTEXT("BodyBlendToolName", "Blend");
}

const FText UMetaHumanCharacterEditorBodyBlendTool::GetCommandChangeDescription() const
{
	return LOCTEXT("BodyBlendToolCommandChange", "Body Blend Tool");
}

const FText UMetaHumanCharacterEditorBodyBlendTool::GetCommandChangeIntermediateDescription() const
{
	return LOCTEXT("BodyBlendToolIntermediateCommandChange", "Move Body Blend Manipulator");
}

float UMetaHumanCharacterEditorBodyBlendTool::GetManipulatorScale() const
{
	return 0.006f;
}

float UMetaHumanCharacterEditorBodyBlendTool::GetAncestryCircleRadius() const
{
	return 9.f;
}

TArray<FVector3f> UMetaHumanCharacterEditorBodyBlendTool::GetManipulatorPositions()
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	return MetaHumanCharacterEditorSubsystem->GetBodyGizmos(MetaHumanCharacter);
}

TArray<FVector3f> UMetaHumanCharacterEditorBodyBlendTool::BlendPresets(int32 InManipulatorIndex, const TArray<float>& Weights)
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	UMetaHumanCharacterEditorBodyBlendToolProperties* BlendToolProperties = Cast<UMetaHumanCharacterEditorBodyBlendToolProperties>(BlendProperties);
	const int GizmoIndex = BlendToolProperties->bBlendAllRegions ? INDEX_NONE : InManipulatorIndex;
	TSharedRef<FMetaHumanCharacterBodyIdentity::FState> BeginDragState = Cast<UBodyStateChangeTransactor>(MeshStateChangeTransactor.GetObject())->GetBeginDragState();
	return MetaHumanCharacterEditorSubsystem->BlendBodyRegion(MetaHumanCharacter, GizmoIndex, BlendToolProperties->BlendOptions, BeginDragState, PresetStates, Weights);
}

void UMetaHumanCharacterEditorBodyBlendTool::AddMetaHumanCharacterPreset(UMetaHumanCharacter* InCharacterPreset, int32 InItemIndex)
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> PresetState = Subsystem->CopyBodyState(MetaHumanCharacter);
	PresetState->Deserialize(InCharacterPreset->GetBodyStateData());
	if (PresetStates.Num() <= InItemIndex)
	{
		PresetStates.AddDefaulted(InItemIndex - PresetStates.Num() + 1);
	}
	PresetStates[InItemIndex] = PresetState;
}

void UMetaHumanCharacterEditorBodyBlendTool::RemoveMetaHumanCharacterPreset(int32 InItemIndex)
{
	if (InItemIndex < PresetStates.Num())
	{
		PresetStates[InItemIndex].Reset();
	}
}

void UMetaHumanCharacterEditorBodyBlendTool::BlendToMetaHumanCharacterPreset(UMetaHumanCharacter* InCharacterPreset)
{
	// set drag state to enable undo of selecting prset
	MeshStateChangeTransactor->StoreBeginDragState(MetaHumanCharacter);

	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	UMetaHumanCharacterEditorBodyBlendToolProperties* BlendToolProperties = Cast<UMetaHumanCharacterEditorBodyBlendToolProperties>(BlendProperties);
	TSharedPtr<const FMetaHumanCharacterBodyIdentity::FState> InitState = MetaHumanCharacterEditorSubsystem->GetBodyState(MetaHumanCharacter);
	TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> State = MetaHumanCharacterEditorSubsystem->CopyBodyState(MetaHumanCharacter);
	State->Deserialize(InCharacterPreset->GetBodyStateData());
	TArray<TSharedPtr<const FMetaHumanCharacterBodyIdentity::FState>> States = { State };
	TArray<float> Weights = { 1.0f };
	TArray<FVector3f> ManipulatorPositions = MetaHumanCharacterEditorSubsystem->BlendBodyRegion(MetaHumanCharacter, -1, BlendToolProperties->BlendOptions, InitState, States, Weights);
	UpdateManipulatorPositions(ManipulatorPositions);

	MeshStateChangeTransactor->CommitEndDragState(GetToolManager(), MetaHumanCharacter, GetCommandChangeIntermediateDescription());
}

#undef LOCTEXT_NAMESPACE
// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorBodyConformTool.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCharacterEditorCommands.h"
#include "MetaHumanCharacterEditorToolTargetUtil.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "InteractiveToolManager.h"
#include "ToolTargetManager.h"
#include "DNAUtils.h"
#include "Editor/EditorEngine.h"
#include "Misc/ScopedSlowTask.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorBodyConformTool"

extern UNREALED_API UEditorEngine* GEditor;


class FBodyConformToolCommandChange : public FToolCommandChange
{
public:

	FBodyConformToolCommandChange(
		TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InOldState,
		TNotNull<UMetaHumanCharacter*> InCharacter,
		TNotNull<UInteractiveToolManager*> InToolManager)
		: OldState{ InOldState }
	, NewState{ GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CopyBodyState(InCharacter) }
	, ToolManager{ InToolManager }
	{
	}

	//~Begin FToolCommandChange interface
	virtual void Apply(UObject* InObject) override
	{
		// TODO we may want to implement an undo which includes storing changes to the DNA
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(InObject);
		GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CommitBodyState(Character, NewState);
	}

	virtual void Revert(UObject* InObject) override
	{
		// TODO we may want to implement an undo which includes storing changes to the DNA
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(InObject);
		GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CommitBodyState(Character, OldState);
	}

	virtual bool HasExpired(UObject* InObject) const override
	{
		// If the ToolManager is not valid anymore it means the asset editor was closed so mark the transaction as expired
		return !ToolManager.IsValid();
	}
	//~End FToolCommandChange interface


protected:

	TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> OldState;
	TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> NewState;

	TWeakObjectPtr<UInteractiveToolManager> ToolManager;

};

bool UMetaHumanCharacterEditorBodyConformToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	const int32 NumTargets = InSceneState.TargetManager->CountSelectedAndTargetableWithPredicate(InSceneState, GetTargetRequirements(), [](UActorComponent& Component)
	{
		return Component.GetOwner()->Implements<UMetaHumanCharacterEditorActorInterface>();
	});

	// Restrict the tool to a single target
	return NumTargets == 1;
}

UInteractiveTool* UMetaHumanCharacterEditorBodyConformToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	UMetaHumanCharacterEditorBodyConformTool* ConformTool = NewObject<UMetaHumanCharacterEditorBodyConformTool>(InSceneState.ToolManager);
	ConformTool->SetTarget(Target);

	return ConformTool;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorBodyConformToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass(),
		}
	);

	return TypeRequirements;
}

bool UMetaHumanCharacterImportBodyDNAProperties::CanImport() const
{
	return FPaths::FileExists(DNAFile.FilePath);
}

void UMetaHumanCharacterImportBodyDNAProperties::Import()
{
	const FText ErrorMessagePrefix = FText::Format(LOCTEXT("ImportDNAErrorPrefix", "Failed to import DNA file '{FilePath}'"), 
		FFormatNamedArguments{ {TEXT("FilePath"), FText::FromString(DNAFile.FilePath)} });

	const float ImportWorkProgress = 2.0f;
	FScopedSlowTask ImportDnaTask(ImportWorkProgress, LOCTEXT("ImportBodyDNATaskMessage", "Importing body from DNA"));
	ImportDnaTask.MakeDialog();

	UMetaHumanCharacterEditorBodyConformTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorBodyConformTool>();
	check(OwnerTool);

	if (!FPaths::FileExists(DNAFile.FilePath))
	{
		OwnerTool->GetToolManager()->DisplayMessage(FText::Format(LOCTEXT("DNAFileDoesntExistError", "{0}. File doesn't exist"), ErrorMessagePrefix),
													EToolMessageLevel::UserError);
		return;
	}

	if (TSharedPtr<IDNAReader> DNAReader = ReadDNAFromFile(DNAFile.FilePath))
	{
		ImportDnaTask.EnterProgressFrame(0.5f);

		UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
		check(Character);

		EImportErrorCode ErrorCode = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->ImportFromBodyDna(Character, DNAReader.ToSharedRef(), ImportOptions);

		if (ErrorCode == EImportErrorCode::Success)
		{
			// Add command change to undo stack
			TUniquePtr<FBodyConformToolCommandChange> CommandChange = MakeUnique<FBodyConformToolCommandChange>(
				OwnerTool->GetOriginalState(),
				Character,
				OwnerTool->GetToolManager());

			OwnerTool->GetToolManager()->GetContextTransactionsAPI()->AppendChange(Character, MoveTemp(CommandChange), LOCTEXT("BodyConformToolDNACommandChangeUndo", "Body Conform Tool DNA Import"));

			// make sure we clear any errors
			OwnerTool->GetToolManager()->DisplayMessage(FText(), EToolMessageLevel::UserError);
		}
		else
		{
			FText ErrorMessageText;
			switch (ErrorCode)
			{
			case EImportErrorCode::FittingError:
				ErrorMessageText = FText::Format(LOCTEXT("FailedToFitToBodyDNA", "{0}. Failed to fit to body DNA"), ErrorMessagePrefix);
				break;
			case EImportErrorCode::InvalidInputData:
				ErrorMessageText = FText::Format(LOCTEXT("FailedToImportBodyDNAInvalidInputData", "{0}. DNA is not consistent with MetaHuman topology"), ErrorMessagePrefix);
				break;
			default:
				// just give a general error message
				ErrorMessageText = FText::Format(LOCTEXT("FailedToImportBodyDNAGeneral", "{0}"), ErrorMessagePrefix);
				break;
			}

			OwnerTool->GetToolManager()->DisplayMessage(ErrorMessageText, EToolMessageLevel::UserError);
		}

	}
	else
	{
		OwnerTool->GetToolManager()->DisplayMessage(FText::Format(LOCTEXT("FailedToReadBodyDNAFileError", "{0}. Failed to read DNA file"), ErrorMessagePrefix),
													EToolMessageLevel::UserError);
	}
}

bool UMetaHumanCharacterImportBodyTemplateProperties::CanImport() const
{
	return !Mesh.IsNull();
}

void UMetaHumanCharacterImportBodyTemplateProperties::Import()
{
	const float ImportWorkProgress = 2.0f;
	FScopedSlowTask ImportTemplateTask(ImportWorkProgress, LOCTEXT("ImportTemplateTaskMessage", "Importing body from Template Mesh asset"));
	ImportTemplateTask.MakeDialog();

	TNotNull < UMetaHumanCharacterEditorBodyConformTool*> OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorBodyConformTool>();
	TNotNull<UMetaHumanCharacter*> Character = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	ImportTemplateTask.EnterProgressFrame(0.5f);
	TNotNull<UObject*> ImportedMetaHumanTemplate = Mesh.LoadSynchronous();

	ImportTemplateTask.EnterProgressFrame(1.5f);
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	EImportErrorCode ErrorCode = Subsystem->ImportFromBodyTemplate(Character, ImportedMetaHumanTemplate, BodyFitOptions);
	
	if (ErrorCode == EImportErrorCode::Success)
	{
		// Add command change to undo stack
		TUniquePtr<FBodyConformToolCommandChange> CommandChange = MakeUnique<FBodyConformToolCommandChange>(
			OwnerTool->GetOriginalState(),
			Character,
			OwnerTool->GetToolManager());

		OwnerTool->GetToolManager()->GetContextTransactionsAPI()->AppendChange(Character, MoveTemp(CommandChange), LOCTEXT("BodyConformToolTemplateCommandChangeUndo", "Body Conform Tool Template Import"));
	
		// make sure we clear any errors
		OwnerTool->GetToolManager()->DisplayMessage(FText(), EToolMessageLevel::UserError);
	}
	else
	{
		FText ErrorMessageText;
		switch (ErrorCode)
		{
		case EImportErrorCode::FittingError:
			ErrorMessageText = LOCTEXT("FailedToFitToToBodyTemplate", "Failed to import Template Mesh: failed to fit to mesh");
			break;
		case EImportErrorCode::InvalidInputData:
			ErrorMessageText = LOCTEXT("FailedToImportBodyTemplateInvalidInputData", "Failed to import Template Mesh: mesh is not consistent with MetaHuman topology");
			break;
		default:
			// just give a general error message
			ErrorMessageText = LOCTEXT("FailedToImportBodyMeshGeneral", "Failed to import Template Mesh");
			break;
		}

		OwnerTool->GetToolManager()->DisplayMessage(ErrorMessageText, EToolMessageLevel::UserError);
	}

}

void UMetaHumanCharacterEditorBodyConformTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("BodyConformToolName", "Conform"));

	// Save the original state to restored in case the tool is cancelled
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(MetaHumanCharacter);
	const UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	OriginalState = Subsystem->CopyBodyState(MetaHumanCharacter);

	ImportDNAProperties = NewObject<UMetaHumanCharacterImportBodyDNAProperties>(this);
	ImportDNAProperties->RestoreProperties(this);
	
	ImportTemplateProperties = NewObject<UMetaHumanCharacterImportBodyTemplateProperties>(this);
	ImportTemplateProperties->RestoreProperties(this);

	const FMetaHumanCharacterEditorToolCommands& Commands = FMetaHumanCharacterEditorToolCommands::Get();
	SubTools->RegisterSubTools(
	{
		{ Commands.BeginBodyConformImportBodyDNATool, ImportDNAProperties },
		{ Commands.BeginBodyConformImportBodyTemplateTool, ImportTemplateProperties },
	});
}

void UMetaHumanCharacterEditorBodyConformTool::Shutdown(EToolShutdownType InShutdownType)
{
	Super::Shutdown(InShutdownType);

	ImportDNAProperties->SaveProperties(this);
}

TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> UMetaHumanCharacterEditorBodyConformTool::GetOriginalState() const
{
	return OriginalState.ToSharedRef();
}

#undef LOCTEXT_NAMESPACE
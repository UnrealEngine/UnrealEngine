// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorConformTool.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCharacterEditorCommands.h"
#include "MetaHumanCharacterEditorToolTargetUtil.h"
#include "MetaHumanIdentity.h"
#include "MetaHumanIdentityParts.h"
#include "MetaHumanIdentityPose.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "InteractiveToolManager.h"
#include "ToolTargetManager.h"
#include "DNAUtils.h"
#include "Editor/EditorEngine.h"
#include "Misc/ScopedSlowTask.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorConformTool"

extern UNREALED_API UEditorEngine* GEditor;



bool UMetaHumanCharacterEditorConformToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	const int32 NumTargets = InSceneState.TargetManager->CountSelectedAndTargetableWithPredicate(InSceneState, GetTargetRequirements(), [](UActorComponent& Component)
	{
		return Component.GetOwner()->Implements<UMetaHumanCharacterEditorActorInterface>();
	});

	// Restrict the tool to a single target
	return NumTargets == 1;
}

UInteractiveTool* UMetaHumanCharacterEditorConformToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	UMetaHumanCharacterEditorConformTool* ConformTool = NewObject<UMetaHumanCharacterEditorConformTool>(InSceneState.ToolManager);
	ConformTool->SetTarget(Target);

	return ConformTool;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorConformToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass(),
		}
	);

	return TypeRequirements;
}

bool UMetaHumanCharacterImportDNAProperties::CanImport() const
{
	return FPaths::FileExists(DNAFile.FilePath);
}

void UMetaHumanCharacterImportDNAProperties::Import()
{
	const FText ErrorMessagePrefix = FText::Format(LOCTEXT("ImportDNAErrorPrefix", "Failed to import DNA file '{FilePath}'"), 
		FFormatNamedArguments{ {TEXT("FilePath"), FText::FromString(DNAFile.FilePath)} });

	const float ImportWorkProgress = 2.0f;
	FScopedSlowTask ImportDnaTask(ImportWorkProgress, LOCTEXT("ImportIdentityTaskMessage", "Importing face from Identity asset"));
	ImportDnaTask.MakeDialog();

	UMetaHumanCharacterEditorConformTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorConformTool>();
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

		bool bFitted = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->ImportFromFaceDna(Character, DNAReader.ToSharedRef(), ImportOptions);

		if (bFitted)
		{
			OwnerTool->GetToolManager()->DisplayMessage(LOCTEXT("DNAImported", "DNA imported successfully"),
				EToolMessageLevel::UserNotification);
		}
		else
		{
			OwnerTool->GetToolManager()->DisplayMessage(FText::Format(LOCTEXT("FailedToFitToDNA", "{0}. Failed to fit to DNA file"), ErrorMessagePrefix),
				EToolMessageLevel::UserError);
		}
	}
	else
	{
		OwnerTool->GetToolManager()->DisplayMessage(FText::Format(LOCTEXT("FailedToReadDNAFileError", "{0}. Failed to read DNA file"), ErrorMessagePrefix),
													EToolMessageLevel::UserError);
	}
}

bool UMetaHumanCharacterImportIdentityProperties::CanImport() const
{
	return !MetaHumanIdentity.IsNull();
}

void UMetaHumanCharacterImportIdentityProperties::Import()
{
	const float ImportWorkProgress = 2.0f;
	FScopedSlowTask ImportIdentityTask(ImportWorkProgress, LOCTEXT("ImportIdentityTaskMessage", "Importing face from Identity asset"));
	ImportIdentityTask.MakeDialog();

	TNotNull < UMetaHumanCharacterEditorConformTool*> OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorConformTool>();
	TNotNull<UMetaHumanCharacter*> Character = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	ImportIdentityTask.EnterProgressFrame(0.5f);
	TNotNull<UMetaHumanIdentity*> ImportedMetaHumanIdentity = MetaHumanIdentity.LoadSynchronous();

	ImportIdentityTask.EnterProgressFrame(1.5f);
	bool bFitted = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->ImportFromIdentity(Character, ImportedMetaHumanIdentity, ImportOptions);

	if (bFitted)
	{
		OwnerTool->GetToolManager()->DisplayMessage(LOCTEXT("IdentityImported", "Identity imported successfully"),
			EToolMessageLevel::UserNotification);
	}
	else
	{
		OwnerTool->GetToolManager()->DisplayMessage(LOCTEXT("FailedToFitToToIdentity", "Failed to import Identity: failed to fit to Identity"),
			EToolMessageLevel::UserError);
	}

}

bool UMetaHumanCharacterImportTemplateProperties::CanImport() const
{
	// TODO: we may want further validations here
	return !Mesh.IsNull();
}

void UMetaHumanCharacterImportTemplateProperties::Import()
{
	const float ImportWorkProgress = 2.0f;
	FScopedSlowTask ImportTemplateTask(ImportWorkProgress, LOCTEXT("ImportTemplateTaskMessage", "Importing face from Template Mesh asset"));
	ImportTemplateTask.MakeDialog();

	TNotNull < UMetaHumanCharacterEditorConformTool*> OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorConformTool>();
	TNotNull<UMetaHumanCharacter*> Character = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	ImportTemplateTask.EnterProgressFrame(0.5f);
	TNotNull<UObject*> ImportedMetaHumanTemplate = Mesh.LoadSynchronous();

	ImportTemplateTask.EnterProgressFrame(1.5f);
	bool bFitted = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->ImportFromTemplate(Character, ImportedMetaHumanTemplate, ImportOptions);

	if (bFitted)
	{
		OwnerTool->GetToolManager()->DisplayMessage(LOCTEXT("TemplateImported", "Template Mesh imported successfully"),
			EToolMessageLevel::UserNotification);
	}
	else
	{
		OwnerTool->GetToolManager()->DisplayMessage(LOCTEXT("FailedToFitToToTemplate", "Failed to import Template Mesh: failed to fit to mesh"),
			EToolMessageLevel::UserError);
	}

}

void UMetaHumanCharacterEditorConformTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("ConformToolName", "Conform"));

	SeamProperties = NewObject<UMetaHumanCharacterSeamManagementProperties>(this);
	SeamProperties->RestoreProperties(this);

	ImportDNAProperties = NewObject<UMetaHumanCharacterImportDNAProperties>(this);
	ImportDNAProperties->RestoreProperties(this);

	ImportIdentityProperties = NewObject<UMetaHumanCharacterImportIdentityProperties>(this);
	ImportIdentityProperties->RestoreProperties(this);

	ImportTemplateProperties = NewObject<UMetaHumanCharacterImportTemplateProperties>(this);
	ImportTemplateProperties->RestoreProperties(this);

	AddToolPropertySource(SeamProperties);

	const FMetaHumanCharacterEditorToolCommands& Commands = FMetaHumanCharacterEditorToolCommands::Get();
	SubTools->RegisterSubTools(
	{
		{ Commands.BeginConformImportDNATool, ImportDNAProperties },
		{ Commands.BeginConformImportIdentityTool, ImportIdentityProperties },
		{ Commands.BeginConformImportTemplateTool, ImportTemplateProperties },
	});
}

void UMetaHumanCharacterEditorConformTool::Shutdown(EToolShutdownType InShutdownType)
{
	Super::Shutdown(InShutdownType);

	SeamProperties->SaveProperties(this);
	ImportDNAProperties->SaveProperties(this);
	ImportIdentityProperties->SaveProperties(this);
	ImportTemplateProperties->SaveProperties(this);
}

#undef LOCTEXT_NAMESPACE
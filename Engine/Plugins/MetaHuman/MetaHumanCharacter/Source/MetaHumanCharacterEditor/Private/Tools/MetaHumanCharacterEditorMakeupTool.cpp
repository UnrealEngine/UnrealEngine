// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorMakeupTool.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "ToolTargetManager.h"
#include "InteractiveToolManager.h"
#include "InteractiveToolChange.h"
#include "Editor/EditorEngine.h"

extern UNREALED_API UEditorEngine* GEditor;

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

class FMakeupToolCommandChange : public FToolCommandChange
{
public:

	FMakeupToolCommandChange(const FMetaHumanCharacterMakeupSettings& InOldMakeupSettings,
							 const FMetaHumanCharacterMakeupSettings& InNewMakeupSetgings,
							 TNotNull<UInteractiveToolManager*> InToolManager)
		: OldMakeupSettings{ InOldMakeupSettings }
		, NewMakeupSettings{ InNewMakeupSetgings }
		, ToolManager{ InToolManager }
	{
	}

	//~Begin FToolCommandChange interface
	virtual FString ToString() const override
	{
		return TEXT("MetaHuman Character Edit Makeup");
	}

	virtual bool HasExpired(UObject* InObject) const override
	{
		return !ToolManager.IsValid();
	}

	void Apply(UObject* InObject) override
	{
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(InObject);

		GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CommitMakeupSettings(Character, NewMakeupSettings);

		UpdateMakeupToolProperties(NewMakeupSettings);
	}

	void Revert(UObject* InObject) override
	{
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(InObject);

		GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CommitMakeupSettings(Character, OldMakeupSettings);

		UpdateMakeupToolProperties(OldMakeupSettings);
	}
	//~End FToolCommandChange interface

protected:

	void UpdateMakeupToolProperties(const FMetaHumanCharacterMakeupSettings& InMakeupSettings)
	{
		if (ToolManager.IsValid())
		{
			if (UMetaHumanCharacterEditorMakeupTool* MakeupTool = Cast<UMetaHumanCharacterEditorMakeupTool>(ToolManager->GetActiveTool(EToolSide::Left)))
			{
				UMetaHumanCharacterEditorMakeupToolProperties* MakeupToolProperties = nullptr;
				if (MakeupTool->GetToolProperties().FindItemByClass<UMetaHumanCharacterEditorMakeupToolProperties>(&MakeupToolProperties))
				{
					MakeupToolProperties->CopyFrom(InMakeupSettings);
					MakeupToolProperties->SilentUpdateWatched();

					MakeupTool->PreviousMakeupSettings = InMakeupSettings;
				}
			}
		}
	}

protected:

	FMetaHumanCharacterMakeupSettings OldMakeupSettings;
	FMetaHumanCharacterMakeupSettings NewMakeupSettings;

	TWeakObjectPtr<UInteractiveToolManager> ToolManager;

};

bool UMetaHumanCharacterEditorMakeupToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	const int32 NumTargets = InSceneState.TargetManager->CountSelectedAndTargetableWithPredicate(InSceneState, GetTargetRequirements(), [](UActorComponent& Component)
	{
		return Component.GetOwner()->Implements<UMetaHumanCharacterEditorActorInterface>();
	});

	// Restrict the tool to a single target
	return NumTargets == 1;
}

UInteractiveTool* UMetaHumanCharacterEditorMakeupToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	UMetaHumanCharacterEditorMakeupTool* MakeupTool = NewObject<UMetaHumanCharacterEditorMakeupTool>(InSceneState.ToolManager);
	MakeupTool->SetTarget(Target);

	return MakeupTool;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorMakeupToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass(),
		}
	);

	return TypeRequirements;
}

void UMetaHumanCharacterEditorMakeupToolProperties::CopyFrom(const FMetaHumanCharacterMakeupSettings& InMakeupSettings)
{
	Foundation = InMakeupSettings.Foundation;
	Eyes = InMakeupSettings.Eyes;
	Blush = InMakeupSettings.Blush;
	Lips = InMakeupSettings.Lips;
}

void UMetaHumanCharacterEditorMakeupToolProperties::CopyTo(FMetaHumanCharacterMakeupSettings& OutMakeupSettings)
{
	OutMakeupSettings.Foundation = Foundation;
	OutMakeupSettings.Eyes = Eyes;
	OutMakeupSettings.Blush = Blush;
	OutMakeupSettings.Lips = Lips;
}

bool UMetaHumanCharacterEditorMakeupToolProperties::CanEditChange(const FProperty* InProperty) const
{
	bool bIsEditable = Super::CanEditChange(InProperty);

	if (bIsEditable && InProperty != nullptr)
	{
		UMetaHumanCharacterEditorMakeupTool* MakeupTool = GetTypedOuter<UMetaHumanCharacterEditorMakeupTool>();
		check(MakeupTool);

		UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(MakeupTool->GetTarget());
		check(Character);

		// Only allow Makeup edits when the Editable Material is set
		bIsEditable = Character->SkinSettings.PreviewMaterialType == EMetaHumanCharacterSkinPreviewMaterial::Editable;
	}

	return bIsEditable;
}

void UMetaHumanCharacterEditorMakeupTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("MakeupToolName", "Makeup"));

	MakeupProperties = NewObject<UMetaHumanCharacterEditorMakeupToolProperties>(this);
	AddToolPropertySource(MakeupProperties);

	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	PreviousMakeupSettings = Character->MakeupSettings;
	OriginalMakeupSettings = PreviousMakeupSettings;
	MakeupProperties->CopyFrom(PreviousMakeupSettings);
}

void UMetaHumanCharacterEditorMakeupTool::Shutdown(EToolShutdownType InShutdownType)
{
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

	if (bActorWasModified)
	{
		if (InShutdownType == EToolShutdownType::Accept)
		{
			MakeupProperties->CopyTo(OriginalMakeupSettings);
			Subsystem->CommitMakeupSettings(Character, OriginalMakeupSettings);
		}
		else if (InShutdownType == EToolShutdownType::Cancel)
		{
			Subsystem->CommitMakeupSettings(Character, OriginalMakeupSettings);
		}

		// Add the undo command
		const FText CommandChangeDescription = FText::Format(LOCTEXT("MakeupToolCommandChangeTransaction", "{0} Makeup Makeup Tool"), UEnum::GetDisplayValueAsText(InShutdownType));

		TUniquePtr<FMakeupToolCommandChange> CommandChange = MakeUnique<FMakeupToolCommandChange>(PreviousMakeupSettings, OriginalMakeupSettings, GetToolManager());
		GetToolManager()->GetContextTransactionsAPI()->AppendChange(Character, MoveTemp(CommandChange), CommandChangeDescription);
	}
}

void UMetaHumanCharacterEditorMakeupTool::OnPropertyModified(UObject* InPropertySet, FProperty* InProperty)
{
	if (InPropertySet == MakeupProperties)
	{
		if (UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target))
		{
			UpdateMakeupSettings();

			FMetaHumanCharacterMakeupSettings NewMakeupSettings;
			MakeupProperties->CopyTo(NewMakeupSettings);

			TUniquePtr<FMakeupToolCommandChange> CommandChange = MakeUnique<FMakeupToolCommandChange>(PreviousMakeupSettings, NewMakeupSettings, GetToolManager());
			GetToolManager()->GetContextTransactionsAPI()->AppendChange(Character, MoveTemp(CommandChange), LOCTEXT("MakeupToolCommandChange", "Edit Makeup"));

			PreviousMakeupSettings = NewMakeupSettings;
			bActorWasModified = true;
		}
	}
}

void UMetaHumanCharacterEditorMakeupTool::UpdateMakeupSettings()
{
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	check(Subsystem);

	FMetaHumanCharacterMakeupSettings NewMakeupSettings;
	MakeupProperties->CopyTo(NewMakeupSettings);

	Subsystem->ApplyMakeupSettings(Character, NewMakeupSettings);
}

#undef LOCTEXT_NAMESPACE
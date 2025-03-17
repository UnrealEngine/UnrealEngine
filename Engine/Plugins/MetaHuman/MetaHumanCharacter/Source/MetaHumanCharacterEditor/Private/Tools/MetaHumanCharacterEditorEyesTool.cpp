// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHUmanCharacterEditorEyesTool.h"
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

class FEyesToolCommandChange : public FToolCommandChange
{
public:

	FEyesToolCommandChange(TNotNull<UInteractiveToolManager*> InToolManager)
		: ToolManager{ InToolManager }
	{
	}

	//~Begin FToolCommandChange interface
	virtual FString ToString() const override
	{
		return TEXT("MetaHuman Character Edit Eyes");
	}

	virtual bool HasExpired(UObject* InObject) const override
	{
		return !ToolManager.IsValid();
	}

	void Apply(UObject* InObject) override
	{
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(InObject);

		GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CommitEyesSettings(Character, NewEyesSettings);

		UpdateEyesToolProperties(NewEyesSettings);
	}

	void Revert(UObject* InObject) override
	{
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(InObject);

		GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CommitEyesSettings(Character, OldEyesSettings);

		UpdateEyesToolProperties(OldEyesSettings);
	}
	//~End FToolCommandChange interface

protected:

	void UpdateEyesToolProperties(const FMetaHumanCharacterEyesSettings& InEyesSettings)
	{
		if (ToolManager.IsValid())
		{
			if (UMetaHumanCharacterEditorEyesTool* EyesTool = Cast<UMetaHumanCharacterEditorEyesTool>(ToolManager->GetActiveTool(EToolSide::Left)))
			{
				UMetaHumanCharacterEditorEyesToolProperties* EyesToolProperties = nullptr;
				if (EyesTool->GetToolProperties().FindItemByClass<UMetaHumanCharacterEditorEyesToolProperties>(&EyesToolProperties))
				{
					EyesToolProperties->CopyFrom(InEyesSettings);
					EyesToolProperties->SilentUpdateWatched();

					EyesTool->PreviousEyesSettings = InEyesSettings;
				}
			}
		}
	}

protected:

	FMetaHumanCharacterEyesSettings OldEyesSettings;
	FMetaHumanCharacterEyesSettings NewEyesSettings;

	TWeakObjectPtr<UInteractiveToolManager> ToolManager;

};

bool UMetaHumanCharacterEditorEyesToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	const int32 NumTargets = InSceneState.TargetManager->CountSelectedAndTargetableWithPredicate(InSceneState, GetTargetRequirements(), [](UActorComponent& Component)
	{
		return Component.GetOwner()->Implements<UMetaHumanCharacterEditorActorInterface>();
	});

	// Restrict the tool to a single target
	return NumTargets == 1;
}

UInteractiveTool* UMetaHumanCharacterEditorEyesToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	UMetaHumanCharacterEditorEyesTool* EyesTool = NewObject<UMetaHumanCharacterEditorEyesTool>(InSceneState.ToolManager);
	EyesTool->SetTarget(Target);

	return EyesTool;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorEyesToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass(),
		}
	);

	return TypeRequirements;
}

void UMetaHumanCharacterEditorEyesToolProperties::CopyFrom(const FMetaHumanCharacterEyesSettings& InEyesSettings)
{
	Presets = InEyesSettings.Presets;
	Iris = InEyesSettings.Iris;
	Sclera = InEyesSettings.Sclera;
}

void UMetaHumanCharacterEditorEyesToolProperties::CopyTo(FMetaHumanCharacterEyesSettings& OutEyesSettings)
{
	OutEyesSettings.Presets = Presets;
	OutEyesSettings.Iris = Iris;
	OutEyesSettings.Sclera = Sclera;
}

bool UMetaHumanCharacterEditorEyesToolProperties::CanEditChange(const FProperty* InProperty) const
{
	bool bIsEditable = Super::CanEditChange(InProperty);

	if (bIsEditable && InProperty != nullptr)
	{
		UMetaHumanCharacterEditorEyesTool* EyesTool = GetTypedOuter<UMetaHumanCharacterEditorEyesTool>();
		check(EyesTool);

		UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(EyesTool->GetTarget());
		check(Character);

		// Only allow Eyes edits when the Editable Material is set
		bIsEditable = Character->SkinSettings.PreviewMaterialType == EMetaHumanCharacterSkinPreviewMaterial::Editable;
	}

	return bIsEditable;
}

void UMetaHumanCharacterEditorEyesTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("EyesToolName", "Eyes"));

	EyesProperties = NewObject<UMetaHumanCharacterEditorEyesToolProperties>(this);
	AddToolPropertySource(EyesProperties);

	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	PreviousEyesSettings = Character->EyesSettings;
	OriginalEyesSettings = PreviousEyesSettings;
	EyesProperties->CopyFrom(PreviousEyesSettings);
}

void UMetaHumanCharacterEditorEyesTool::Shutdown(EToolShutdownType InShutdownType)
{
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

	if (InShutdownType == EToolShutdownType::Accept)
	{
		EyesProperties->CopyTo(OriginalEyesSettings);
		Subsystem->CommitEyesSettings(Character, OriginalEyesSettings);
	}
	else if (InShutdownType == EToolShutdownType::Cancel)
	{
		Subsystem->CommitEyesSettings(Character, OriginalEyesSettings);
	}

	// Add the undo command
	const FText CommandChangeDescription = FText::Format(LOCTEXT("EyesToolCommandChangeTransaction", "{0} Eyes Eyes Tool"), UEnum::GetDisplayValueAsText(InShutdownType));

	TUniquePtr<FEyesToolCommandChange> CommandChange = MakeUnique<FEyesToolCommandChange>(GetToolManager());
	GetToolManager()->GetContextTransactionsAPI()->AppendChange(Character, MoveTemp(CommandChange), CommandChangeDescription);
}

void UMetaHumanCharacterEditorEyesTool::OnPropertyModified(UObject* InPropertySet, FProperty* InProperty)
{
	if (InPropertySet == EyesProperties)
	{
		if (UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target))
		{
			UpdateEyesSettings();

			FMetaHumanCharacterEyesSettings NewEyesSettings;
			EyesProperties->CopyTo(NewEyesSettings);

			TUniquePtr<FEyesToolCommandChange> CommandChange = MakeUnique<FEyesToolCommandChange>(GetToolManager());
			GetToolManager()->GetContextTransactionsAPI()->AppendChange(Character, MoveTemp(CommandChange), LOCTEXT("EyesToolCommandChange", "Edit Eyes"));

			PreviousEyesSettings = NewEyesSettings;
		}
	}
}

void UMetaHumanCharacterEditorEyesTool::UpdateEyesSettings()
{
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	check(Subsystem);

	FMetaHumanCharacterEyesSettings NewEyesSettings;
	EyesProperties->CopyTo(NewEyesSettings);

	Subsystem->ApplyEyesSettings(Character, NewEyesSettings);
}

#undef LOCTEXT_NAMESPACE
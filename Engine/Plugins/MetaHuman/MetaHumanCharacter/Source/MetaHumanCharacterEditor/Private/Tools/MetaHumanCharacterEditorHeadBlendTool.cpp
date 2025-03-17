// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHUmanCharacterEditorHeadBlendTool.h"

#include "Editor/EditorEngine.h"
#include "InteractiveToolManager.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "ToolTargetManager.h"

extern UNREALED_API UEditorEngine* GEditor;

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

class FHeadBlendToolCommandChange : public FToolCommandChange
{
public:

	FHeadBlendToolCommandChange(TNotNull<UInteractiveToolManager*> InToolManager)
		: ToolManager{ InToolManager }
	{
	}

	//~Begin FToolCommandChange interface
	virtual FString ToString() const override
	{
		return TEXT("MetaHuman Character Edit");
	}

	virtual bool HasExpired(UObject* InObject) const override
	{
		return !ToolManager.IsValid();
	}

	void Apply(UObject* InObject) override
	{
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(InObject);

		//TODO
	}

	void Revert(UObject* InObject) override
	{
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(InObject);

		//TODO
	}
	//~End FToolCommandChange interface

protected:

	TWeakObjectPtr<UInteractiveToolManager> ToolManager;

};

bool UMetaHumanCharacterEditorHeadBlendToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	const int32 NumTargets = InSceneState.TargetManager->CountSelectedAndTargetableWithPredicate(InSceneState, GetTargetRequirements(), [](UActorComponent& Component)
	{
		return Component.GetOwner()->Implements<UMetaHumanCharacterEditorActorInterface>();
	});

	// Restrict the tool to a single target
	return NumTargets == 1;
}

UInteractiveTool* UMetaHumanCharacterEditorHeadBlendToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	UMetaHumanCharacterEditorHeadBlendTool* BlendTool = NewObject<UMetaHumanCharacterEditorHeadBlendTool>(InSceneState.ToolManager);
	BlendTool->SetTarget(Target);

	return BlendTool;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorHeadBlendToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass(),
		}
	);

	return TypeRequirements;
}

void UMetaHumanCharacterEditorHeadBlendTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("HeadBlendToolName", "Blend"));

	BlendProperties = NewObject<UMetaHumanCharacterEditorHeadBlendToolProperties>(this);
	AddToolPropertySource(BlendProperties);

	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);
}

void UMetaHumanCharacterEditorHeadBlendTool::Shutdown(EToolShutdownType InShutdownType)
{
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

	// Add the undo command
	const FText CommandChangeDescription = FText::Format(LOCTEXT("HeadBlendToolCommandChangeTransaction", "{0} Blend Tool"), UEnum::GetDisplayValueAsText(InShutdownType));

	TUniquePtr<FHeadBlendToolCommandChange> CommandChange = MakeUnique<FHeadBlendToolCommandChange>(GetToolManager());
	GetToolManager()->GetContextTransactionsAPI()->AppendChange(Character, MoveTemp(CommandChange), CommandChangeDescription);
}

void UMetaHumanCharacterEditorHeadBlendTool::OnPropertyModified(UObject* InPropertySet, FProperty* InProperty)
{
	if (InPropertySet == BlendProperties)
	{
		if (UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target))
		{
			UpdateBlendSettings();
		}
	}
}

void UMetaHumanCharacterEditorHeadBlendTool::UpdateBlendSettings()
{
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	check(Subsystem);

	//TODO
}

#undef LOCTEXT_NAMESPACE
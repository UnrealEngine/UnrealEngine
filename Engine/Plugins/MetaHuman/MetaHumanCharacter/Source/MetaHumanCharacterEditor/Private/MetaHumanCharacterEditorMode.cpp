// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorMode.h"

#include "MetaHumanCharacterEditorCommands.h"
#include "MetaHumanCharacterEditorModeToolkit.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "Tools/MetaHumanCharacterEditorBodyEditingTools.h"
#include "Tools/MetaHumanCharacterEditorConformTool.h"
#include "Tools/MetaHumanCharacterEditorCostumeTools.h"
#include "Tools/MetaHumanCharacterEditorEyesTool.h"
#include "Tools/MetaHumanCharacterEditorFaceEditingTools.h"
#include "Tools/MetaHumanCharacterEditorHeadModelTool.h"
#include "Tools/MetaHumanCharacterEditorMakeupTool.h"
#include "Tools/MetaHumanCharacterEditorPresetsTool.h"
#include "Tools/MetaHumanCharacterEditorSkinTool.h"
#include "Tools/MetaHumanCharacterEditorWardrobeTools.h"
#include "ToolTargetManager.h"
#include "ToolTargets/PrimitiveComponentToolTarget.h"
#include "ToolTargets/SkeletalMeshComponentToolTarget.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

const FEditorModeID UMetaHumanCharacterEditorMode::EM_MetaHumanCharacterEditorModeId = TEXT("EM_MetaHumanCharacterEditorMode");

UMetaHumanCharacterEditorMode::UMetaHumanCharacterEditorMode()
{
	Info = FEditorModeInfo(
		EM_MetaHumanCharacterEditorModeId,
		LOCTEXT("AssetEditorModeName", "MetaHuman")
	);
}

void UMetaHumanCharacterEditorMode::Enter()
{
	Super::Enter();

	RegisterModeTools();
	RegisterModeToolTargetFactories();
}

bool UMetaHumanCharacterEditorMode::ShouldToolStartBeAllowed(const FString& InToolIdentifier) const
{
	// The base class disallows starting tools when in PIE or Simulating
	bool bShouldStartToolBeAllowed = Super::ShouldToolStartBeAllowed(InToolIdentifier);

	UEditorInteractiveToolsContext* ToolsContext = GetInteractiveToolsContext();

	// This will disable the active tool button when the tool is active
	const bool bIsToolAlreadyActive = ToolsContext->GetActiveToolName() == InToolIdentifier;
	if (bIsToolAlreadyActive)
	{
		bShouldStartToolBeAllowed = false;
	}

	return bShouldStartToolBeAllowed;
}

void UMetaHumanCharacterEditorMode::Exit()
{
	// ToolsContext->EndTool only shuts the tool on the next tick, and ToolsContext->DeactivateActiveTool is
	// inaccessible, so we end up having to do this to force the shutdown right now.
	GetToolManager()->DeactivateTool(EToolSide::Mouse, EToolShutdownType::Cancel);

	Super::Exit();
}

void UMetaHumanCharacterEditorMode::ModeTick(float DeltaTime)
{
	Super::ModeTick(DeltaTime);
}

void UMetaHumanCharacterEditorMode::CreateToolkit()
{
	Toolkit = MakeShared<FMetaHumanCharacterEditorModeToolkit>();
}

void UMetaHumanCharacterEditorMode::BindCommands()
{
	// Do not call UEdMode::BindCommands as it will bind the FocusViewportToSelection commands to the GEditor

	const FMetaHumanCharacterEditorToolCommands& ToolCommands = FMetaHumanCharacterEditorToolCommands::Get();
	const TSharedRef<FUICommandList> CommandList = Toolkit->GetToolkitCommands();

	// Hook up to Accept and Cancel commands
	CommandList->MapAction(ToolCommands.AcceptOrCompleteActiveTool,
						   FExecuteAction::CreateWeakLambda(this, [this]
						   {
								UEditorInteractiveToolsContext* ToolsContext = GetInteractiveToolsContext();
								check(ToolsContext);
								ToolsContext->EndTool(EToolShutdownType::Accept);
						   }),
						   FCanExecuteAction::CreateWeakLambda(this, [this]
						   {
								UEditorInteractiveToolsContext* ToolsContext = GetInteractiveToolsContext();
								check(ToolsContext);
								const bool bCanAcceptTool = ToolsContext->CanAcceptActiveTool();
								const bool bCanCompleteTool = ToolsContext->CanCompleteActiveTool();
								return bCanAcceptTool || bCanCompleteTool;
						   }),
						   FGetActionCheckState{},
						   FIsActionButtonVisible::CreateWeakLambda(this, [this]
						   {
								UEditorInteractiveToolsContext* ToolsContext = GetInteractiveToolsContext();
								check(ToolsContext);
								return ToolsContext->ActiveToolHasAccept();
						   }),
						   EUIActionRepeatMode::RepeatDisabled);

	CommandList->MapAction(ToolCommands.CancelOrCompleteActiveTool,
						   FExecuteAction::CreateWeakLambda(this, [this]
						   {
								UEditorInteractiveToolsContext* ToolsContext = GetInteractiveToolsContext();
								check(ToolsContext);
								ToolsContext->EndTool(EToolShutdownType::Cancel);
						   }),
						   FCanExecuteAction::CreateWeakLambda(this, [this]
						   {
								UEditorInteractiveToolsContext* ToolsContext = GetInteractiveToolsContext();
								check(ToolsContext);
								const bool bCanCancelTool = ToolsContext->CanCancelActiveTool();
								const bool bCanCompleteTool = ToolsContext->CanCompleteActiveTool();
								return bCanCancelTool || bCanCompleteTool;
						   }),
						   FGetActionCheckState{},
						   FIsActionButtonVisible::CreateWeakLambda(this, [this]
						   {
								UEditorInteractiveToolsContext* ToolsContext = GetInteractiveToolsContext();
								check(ToolsContext);
								return ToolsContext->ActiveToolHasAccept();
						   }),
						   EUIActionRepeatMode::RepeatDisabled);
}

void UMetaHumanCharacterEditorMode::OnToolStarted(UInteractiveToolManager* InManager, UInteractiveTool* InTool)
{
	Super::OnToolStarted(InManager, InTool);

	// This allows the tool to bind tool specific commands, which is useful in case a tool needs extra actions only while its active
	TSharedPtr<FUICommandList> ToolkitCommands = Toolkit->GetToolkitCommands();	
	FMetaHumanCharacterEditorToolCommands::Get().BindCommandsForCurrentTool(ToolkitCommands, InTool);
}

void UMetaHumanCharacterEditorMode::OnToolEnded(UInteractiveToolManager* InManager, UInteractiveTool* InTool)
{
	Super::OnToolEnded(InManager, InTool);

	TSharedPtr<FUICommandList> ToolkitCommands = Toolkit->GetToolkitCommands();
	FMetaHumanCharacterEditorToolCommands::Get().UnbindActiveCommands(ToolkitCommands);
}

void UMetaHumanCharacterEditorMode::RegisterModeTools()
{
	const FMetaHumanCharacterEditorToolCommands& ToolCommands = FMetaHumanCharacterEditorToolCommands::Get();

	// Note that the identifiers below need to match the command names so that the tool icons can
	// be easily retrieved from the active tool name in UVEditorModeToolkit::OnToolStarted. Otherwise
	// we would need to keep some other mapping from tool identifier to tool icon.

	auto RegisterToolHelper = [this](TSharedPtr<FUICommandInfo> Command, UInteractiveToolBuilder* ToolBuilder)
	{
		RegisterTool(Command, Command->GetCommandName().ToString(), ToolBuilder);
	};

	// Presets Tools
	UMetaHumanCharacterEditorPresetsToolBuilder* PresetsToolBuilder = NewObject<UMetaHumanCharacterEditorPresetsToolBuilder>(this);
	RegisterToolHelper(ToolCommands.BeginPresetsTool, PresetsToolBuilder);

	// Head Tools
	UMetaHumanCharacterEditorConformToolBuilder* ConformToolBuilder = NewObject<UMetaHumanCharacterEditorConformToolBuilder>(this);
	RegisterToolHelper(ToolCommands.BeginConformTools, ConformToolBuilder);

	UMetaHumanCharacterEditorHeadModelToolBuilder* HeadModelToolBuilder = NewObject<UMetaHumanCharacterEditorHeadModelToolBuilder>(this);
	RegisterToolHelper(ToolCommands.BeginHeadModelTools, HeadModelToolBuilder);

	UMetaHumanCharacterEditorFaceEditingToolBuilder* RandomizeFaceToolBuilder = NewObject<UMetaHumanCharacterEditorFaceEditingToolBuilder>(this);
	RandomizeFaceToolBuilder->ToolType = EMetaHumanCharacterFaceEditingTool::Randomize;
	RegisterToolHelper(ToolCommands.RandomizeFaceTool, RandomizeFaceToolBuilder);

	UMetaHumanCharacterEditorFaceEditingToolBuilder* FaceMoveToolBuilder = NewObject<UMetaHumanCharacterEditorFaceEditingToolBuilder>(this);
	FaceMoveToolBuilder->ToolType = EMetaHumanCharacterFaceEditingTool::Move;
	RegisterToolHelper(ToolCommands.BeginFaceMoveTool, FaceMoveToolBuilder);

	UMetaHumanCharacterEditorFaceEditingToolBuilder* FaceSculptToolBuilder = NewObject<UMetaHumanCharacterEditorFaceEditingToolBuilder>(this);
	FaceSculptToolBuilder->ToolType = EMetaHumanCharacterFaceEditingTool::Sculpt;
	RegisterToolHelper(ToolCommands.BeginFaceSculptTool, FaceSculptToolBuilder);

	UMetaHumanCharacterEditorFaceEditingToolBuilder* FaceBlendToolBuilder = NewObject<UMetaHumanCharacterEditorFaceEditingToolBuilder>(this);
	FaceBlendToolBuilder->ToolType = EMetaHumanCharacterFaceEditingTool::Blend;
	RegisterToolHelper(ToolCommands.BeginFaceBlendTool, FaceBlendToolBuilder);

	// Body Tools
	UMetaHumanCharacterEditorBodyToolBuilder* BodyFitToolBuilder = NewObject<UMetaHumanCharacterEditorBodyToolBuilder>(this);
	BodyFitToolBuilder->ToolType = EMetaHumanCharacterBodyEditingTool::Fit;
	RegisterToolHelper(ToolCommands.BeginBodyFitTool, BodyFitToolBuilder);

	UMetaHumanCharacterEditorBodyToolBuilder* LegacyBodyToolBuilder = NewObject<UMetaHumanCharacterEditorBodyToolBuilder>(this);
	LegacyBodyToolBuilder->ToolType = EMetaHumanCharacterBodyEditingTool::Legacy;
	RegisterToolHelper(ToolCommands.BeginLegacyBodyTool, LegacyBodyToolBuilder);

	UMetaHumanCharacterEditorBodyToolBuilder* BlendBodyToolBuilder = NewObject<UMetaHumanCharacterEditorBodyToolBuilder>(this);
	BlendBodyToolBuilder->ToolType = EMetaHumanCharacterBodyEditingTool::Blend;
	RegisterToolHelper(ToolCommands.BeginBodyBlendTool, BlendBodyToolBuilder);

	// Materials Tools
	UMetaHumanCharacterEditorSkinToolBuilder* SkinToolBuilder = NewObject<UMetaHumanCharacterEditorSkinToolBuilder>(this);
	RegisterToolHelper(ToolCommands.BeginSkinTool, SkinToolBuilder);

	UMetaHumanCharacterEditorEyesToolBuilder* EyesToolBuilder = NewObject<UMetaHumanCharacterEditorEyesToolBuilder>(this);
	RegisterToolHelper(ToolCommands.BeginEyesTool, EyesToolBuilder);

	UMetaHumanCharacterEditorMakeupToolBuilder* MakeupToolBuilder = NewObject<UMetaHumanCharacterEditorMakeupToolBuilder>(this);
	RegisterToolHelper(ToolCommands.BeginMakeupTool, MakeupToolBuilder);

	// Wardrobe Tools
	UMetaHumanCharacterEditorWardrobeToolBuilder* WardrobeToolBuilder = NewObject<UMetaHumanCharacterEditorWardrobeToolBuilder>(this);
	WardrobeToolBuilder->ToolType = EMetaHumanCharacterWardrobeEditingTool::Wardrobe;
	RegisterToolHelper(ToolCommands.BeginWardrobeTool, WardrobeToolBuilder);

	// Costume Tools
	UMetaHumanCharacterEditorCostumeToolBuilder* CostumeToolBuilder = NewObject<UMetaHumanCharacterEditorCostumeToolBuilder>(this);
	CostumeToolBuilder->ToolType = EMetaHumanCharacterCostumeEditingTool::Costume;
	RegisterToolHelper(ToolCommands.BeginCostumeTool, CostumeToolBuilder);
}

void UMetaHumanCharacterEditorMode::RegisterModeToolTargetFactories()
{
	// Register the tool target factory for tools that operate on Skeletal Mesh Components
	// Targets are created based on what is selected in the EditorModeManager of the host toolkit,
	// see FMetaHumanCharacterEditorToolkit::LoadMesh for more details.
	// If necessary we can have a custom tool target factory to check for things like a valid mesh to be edited
	// for now this one should be enough as this will match any valid Skeletal Mesh Component
	GetInteractiveToolsContext()->TargetManager->AddTargetFactory(NewObject<USkeletalMeshComponentToolTargetFactory>());
}

#undef LOCTEXT_NAMESPACE

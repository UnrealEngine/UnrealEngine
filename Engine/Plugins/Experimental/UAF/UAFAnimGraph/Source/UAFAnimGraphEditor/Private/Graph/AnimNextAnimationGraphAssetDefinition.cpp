// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextAnimationGraphAssetDefinition.h"

#include "AnimNextRigVMAssetEditorData.h"
#include "ContentBrowserMenuContexts.h"
#include "Diff/SUAFDiff.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "IWorkspaceEditorModule.h"
#include "ToolMenus.h"
#include "UncookedOnlyUtils.h"
#include "Widgets/SWindow.h"
#include "Workspace/AnimNextWorkspaceFactory.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNextAnimationGraphAssetDefinition)

#define LOCTEXT_NAMESPACE "AnimNextAssetDefinitions"

EAssetCommandResult UAssetDefinition_AnimNextAnimationGraph::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	using namespace UE::UAF::Editor;
	using namespace UE::Workspace;

	for (UUAFAnimGraph* Asset : OpenArgs.LoadObjects<UUAFAnimGraph>())
	{
		IWorkspaceEditorModule& WorkspaceEditorModule = FModuleManager::Get().LoadModuleChecked<IWorkspaceEditorModule>("WorkspaceEditor");
		WorkspaceEditorModule.OpenWorkspaceForObject(Asset, EOpenWorkspaceMethod::Default, UAnimNextWorkspaceFactory::StaticClass());
	}

	return EAssetCommandResult::Handled;
}

EAssetCommandResult UAssetDefinition_AnimNextAnimationGraph::PerformAssetDiff(const FAssetDiffArgs& DiffArgs) const
{
	UUAFAnimGraph* OldAsset = Cast<UUAFAnimGraph>(DiffArgs.OldAsset);
	UUAFAnimGraph* NewAsset = Cast<UUAFAnimGraph>(DiffArgs.NewAsset);
	if (OldAsset == nullptr && NewAsset == nullptr)
	{
		return EAssetCommandResult::Unhandled;
	}

	const bool bIsSingleAsset = !NewAsset || !OldAsset || (NewAsset->GetName() == OldAsset->GetName());

	FText WindowTitle = LOCTEXT("NamelessUAFAnimGraphDiff", "UAF Animation Graph Diff");
	if (bIsSingleAsset)
	{
		const FString AssetName = NewAsset ? NewAsset->GetName() : OldAsset->GetName();
		WindowTitle = FText::Format(LOCTEXT("UAFAnimGraphDiffTitle", "{0} - UAF Animation Graph Diff"), FText::FromString(AssetName));
	}

	const TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(WindowTitle)
		.ClientSize(FVector2f(1000.f, 800.f));

	Window->SetContent
	(
		SNew(SUAFDiff)
		.AssetOld(OldAsset)
		.AssetNew(NewAsset)
		.OldRevision(DiffArgs.OldRevision)
		.NewRevision(DiffArgs.NewRevision)
		.ShowAssetNames(!bIsSingleAsset)
	);

	const TSharedPtr<SWindow> ActiveModal = FSlateApplication::Get().GetActiveModalWindow();
	if (ActiveModal.IsValid())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(Window, ActiveModal.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(Window);
	}
	return EAssetCommandResult::Handled;
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextModuleAssetDefinition.h"

#include "AnimNextRigVMAssetEditorData.h"
#include "ContentBrowserMenuContexts.h"
#include "Diff/SUAFDiff.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "IWorkspaceEditorModule.h"
#include "IWorkspaceEditor.h"
#include "ToolMenus.h"
#include "UncookedOnlyUtils.h"
#include "Widgets/SWindow.h"
#include "Workspace/AnimNextWorkspaceFactory.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNextModuleAssetDefinition)

#define LOCTEXT_NAMESPACE "AssetDefinition_AnimNextGraph"

EAssetCommandResult UAssetDefinition_AnimNextModule::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	using namespace UE::UAF::Editor;
	using namespace UE::Workspace;

	for (UUAFSystem* Asset : OpenArgs.LoadObjects<UUAFSystem>())
	{
		IWorkspaceEditorModule& WorkspaceEditorModule = FModuleManager::Get().LoadModuleChecked<IWorkspaceEditorModule>("WorkspaceEditor");
		WorkspaceEditorModule.OpenWorkspaceForObject(Asset, EOpenWorkspaceMethod::Default, UAnimNextWorkspaceFactory::StaticClass());
	}

	return EAssetCommandResult::Handled;
}

EAssetCommandResult UAssetDefinition_AnimNextModule::PerformAssetDiff(const FAssetDiffArgs& DiffArgs) const
{
	UUAFSystem* OldAsset = Cast<UUAFSystem>(DiffArgs.OldAsset);
	UUAFSystem* NewAsset = Cast<UUAFSystem>(DiffArgs.NewAsset);
	if (OldAsset == nullptr && NewAsset == nullptr)
	{
		return EAssetCommandResult::Unhandled;
	}

	const bool bIsSingleAsset = !NewAsset || !OldAsset || (NewAsset->GetName() == OldAsset->GetName());

	FText WindowTitle = LOCTEXT("NamelessUAFSystemDiff", "UAF System Diff");
	if (bIsSingleAsset)
	{
		const FString AssetName = NewAsset ? NewAsset->GetName() : OldAsset->GetName();
		WindowTitle = FText::Format(LOCTEXT("UAFSystemDiffTitle", "{0} - UAF System Diff"), FText::FromString(AssetName));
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

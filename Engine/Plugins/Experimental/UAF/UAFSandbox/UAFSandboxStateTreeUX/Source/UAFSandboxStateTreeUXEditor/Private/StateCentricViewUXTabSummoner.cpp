// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateCentricViewUXTabSummoner.h"

#include "IWorkspaceEditor.h"
#include "SStateCentricViewUX.h"
#include "SStateGraphUX.h"
#include "SStateTreeOutlinerUX.h"
#include "Styling/AppStyle.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "UAFSandboxStateTreeUXWidgets.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "StateCentricViewUXTabSummoner"

namespace UE::UAF::StateTreeUX
{
FStateTreeUXTabSummoner::FStateTreeUXTabSummoner(FName InTabId, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp)
	: FWorkflowTabFactory(InTabId, StaticCastSharedPtr<FAssetEditorToolkit>(InHostingApp))
	, WeakWorkspaceEditor(InHostingApp)
{
	bIsSingleton = true;
}

TSharedRef<SWidget> FStateTreeUXTabSummoner::CreateTabBody(const FWorkflowTabSpawnInfo& Info) const
{
	if (const TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = WeakWorkspaceEditor.Pin())
	{
		return MakeBody(WorkspaceEditor.ToSharedRef());
	}
	return SNullWidget::NullWidget;
}

FText FStateTreeUXTabSummoner::GetTabToolTipText(const FWorkflowTabSpawnInfo& Info) const
{
	return ViewMenuTooltip;
}

const FLazyName FStateCentricViewUXTabSummoner::TabId("UAFSandboxStateTreeUX_StateCentricView");

FStateCentricViewUXTabSummoner::FStateCentricViewUXTabSummoner(const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp)
	: FStateTreeUXTabSummoner(TabId.Resolve(), InHostingApp)
{
	TabLabel = LOCTEXT("TabLabel", "State Centric View (UX)");
	TabIcon = FSlateIcon(FStyle::Get().GetStyleSetName(), "TabIcon.SCV");
	ViewMenuDescription = LOCTEXT("ViewMenuDescription", "State Centric View (UX)");
	ViewMenuTooltip = LOCTEXT("ViewMenuTooltip", "Shows the prototype of the uaf-web-ux State Centric View for the focused State Tree.");
}

TSharedRef<SWidget> FStateCentricViewUXTabSummoner::MakeBody(const TSharedRef<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor) const
{
	return SNew(SStateCentricViewUX, WorkspaceEditor);
}

const FLazyName FStateGraphUXTabSummoner::TabId("UAFSandboxStateTreeUX_StateGraph");

FStateGraphUXTabSummoner::FStateGraphUXTabSummoner(const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp)
	: FStateTreeUXTabSummoner(TabId.Resolve(), InHostingApp)
{
	TabLabel = LOCTEXT("GraphTabLabel", "State Graph (UX)");
	TabIcon = FSlateIcon(FStyle::Get().GetStyleSetName(), "TabIcon.Graph");
	ViewMenuDescription = LOCTEXT("GraphViewMenuDescription", "State Graph (UX)");
	ViewMenuTooltip = LOCTEXT("GraphViewMenuTooltip", "Shows the prototype of the uaf-web-ux State Graph: every state as a card and every transition as a wire.");
}

TSharedRef<SWidget> FStateGraphUXTabSummoner::MakeBody(const TSharedRef<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor) const
{
	return SNew(SStateGraphUX, WorkspaceEditor);
}

const FLazyName FStateTreeOutlinerUXTabSummoner::TabId("UAFSandboxStateTreeUX_Outliner");

FStateTreeOutlinerUXTabSummoner::FStateTreeOutlinerUXTabSummoner(const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp)
	: FStateTreeUXTabSummoner(TabId.Resolve(), InHostingApp)
{
	TabLabel = LOCTEXT("OutlinerTabLabel", "State Tree Outliner (UX)");
	TabIcon = FSlateIcon(FStyle::Get().GetStyleSetName(), "TabIcon.Outliner");
	ViewMenuDescription = LOCTEXT("OutlinerViewMenuDescription", "State Tree Outliner (UX)");
	ViewMenuTooltip = LOCTEXT("OutlinerViewMenuTooltip", "Shows the prototype of the uaf-web-ux State Tree Outliner for the focused State Tree.");
}

TSharedRef<SWidget> FStateTreeOutlinerUXTabSummoner::MakeBody(const TSharedRef<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor) const
{
	return SNew(SStateTreeOutlinerUX, WorkspaceEditor);
}

const FLazyName FAnimOpsUXTabSummoner::TabId("UAFSandboxStateTreeUX_AnimOps");

FAnimOpsUXTabSummoner::FAnimOpsUXTabSummoner(const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp)
	: FStateTreeUXTabSummoner(TabId.Resolve(), InHostingApp)
{
	TabLabel = LOCTEXT("AnimOpsTabLabel", "AnimOps (UX)");
	TabIcon = FSlateIcon(FStyle::Get().GetStyleSetName(), "TabIcon.AnimOps");
	ViewMenuDescription = LOCTEXT("AnimOpsViewMenuDescription", "AnimOps (UX)");
	ViewMenuTooltip = NotInUAFTip(LOCTEXT("AnimOpsWhy", "the design's AnimOps panel has no UAF backend."));
}

TSharedRef<SWidget> FAnimOpsUXTabSummoner::MakeBody(const TSharedRef<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor) const
{
	// Greyed, not hidden: the panel is part of the design, so it is listed with the reason it is empty
	return SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.Padding(24.0f)
		[
			SNew(STextBlock)
			.Text(NotInUAFTip(LOCTEXT("AnimOpsBodyWhy", "the design's AnimOps panel has no UAF backend, so there is nothing to show here.")))
			.Justification(ETextJustify::Center)
			.AutoWrapText(true)
			.ColorAndOpacity(FStyle::Color("TextFaint"))
		];
}
}

#undef LOCTEXT_NAMESPACE

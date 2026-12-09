// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/ProvenanceViewerWidgetUtils.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "ProvenanceLineage/ProvenanceViewerApp.h"
#include "ProvenanceLineage/Widgets/SProvenanceViewer.h"
#include "ProvenanceStyle.h"
#include "Widgets/SWindow.h"

namespace UE::AssetProvenanceUI::ProvenanceViewerWidgetUtilsDetail
{
/** Parents the window to the editor's root window, so it stays above the editor. */
static void ShowWindow(const TSharedRef<SWindow>& InWindow)
{
	const TSharedPtr<SWindow> RootWindow = FGlobalTabmanager::Get()->GetRootWindow();
	if (RootWindow)
	{
		FSlateApplication::Get().AddWindowAsNativeChild(InWindow, RootWindow.ToSharedRef());
		return;
	}

	FSlateApplication::Get().AddWindow(InWindow);
}
}

namespace UE::AssetProvenanceUI
{
void OpenProvenanceLineageWindow(TAttribute<const AssetProvenance::IProvenanceReader*> InReader, const FText& InTitle)
{
	const TSharedRef<SWidget> Content = MakeProvenanceLineageWidget(MoveTemp(InReader));
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(InTitle)
		.ClientSize(FProvenanceStyle::Get().GetVector("ProvenanceLineage.WindowSize"))
		[
			Content
		];

	ProvenanceViewerWidgetUtilsDetail::ShowWindow(Window);

	// So Alt+Left and Alt+Right work before anything is clicked. Not SetWidgetToFocusOnActivate: that would reset focus on every reactivation.
	FSlateApplication::Get().SetAllUserFocus(Content, EFocusCause::SetDirectly);
}

TSharedRef<SWidget> MakeProvenanceLineageWidget(TAttribute<const AssetProvenance::IProvenanceReader*> InReader)
{
	const TSharedRef<FProvenanceViewerApp> App = MakeShared<FProvenanceViewerApp>(InReader);
	return SNew(SProvenanceViewer, App);
}
}

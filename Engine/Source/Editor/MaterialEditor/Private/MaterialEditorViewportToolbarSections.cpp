// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialEditorViewportToolbarSections.h"
#include "EditorViewportCommands.h"
#include "MaterialEditorActions.h"
#include "SEditorViewport.h"
#include "SMaterialEditorViewport.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "Styling/SlateIconFinder.h"
#include "ViewportToolbar/UnrealEdViewportToolbar.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"

#define LOCTEXT_NAMESPACE "MaterialEditorViewportToolbarSections"

TSharedRef<SWidget> UE::MaterialEditor::CreateShowMenuWidget(const TSharedRef<SMaterialEditor3DPreviewViewport>& InMaterialEditorViewport, bool bInShowViewportStatsToggle
)
{
	InMaterialEditorViewport->OnFloatingButtonClicked();

	// We generate a menu via UToolMenus, so we can use FillShowSubmenu call from both old and new toolbar
	FName OldShowMenuName = "MaterialEditor.OldViewportToolbar.Show";

	if (!UToolMenus::Get()->IsMenuRegistered(OldShowMenuName))
	{
		UToolMenu* Menu = UToolMenus::Get()->RegisterMenu(OldShowMenuName, NAME_None, EMultiBoxType::Menu, false);
		Menu->AddDynamicSection(
			"BaseSection",
			FNewToolMenuDelegate::CreateLambda(
				[ViewportWeak = InMaterialEditorViewport.ToWeakPtr(), bInShowViewportStatsToggle](UToolMenu* InMenu)
				{
					if (TSharedPtr<SMaterialEditor3DPreviewViewport> Viewport = ViewportWeak.Pin())
					{
						UUnrealEdViewportToolbarContext* const ContextObject = NewObject<UUnrealEdViewportToolbarContext>();
						ContextObject->Viewport = ViewportWeak;
						InMenu->Context.AddObject(ContextObject);

						UE::MaterialEditor::FillShowSubmenu(InMenu, bInShowViewportStatsToggle);
					}
				}
			)
		);
	}

	FToolMenuContext MenuContext;
	{
		MenuContext.AppendCommandList(InMaterialEditorViewport->GetCommandList());

		// Add the UnrealEd viewport toolbar context.
		{
			UUnrealEdViewportToolbarContext* const ContextObject =
				UE::UnrealEd::CreateViewportToolbarDefaultContext(InMaterialEditorViewport);

			MenuContext.AddObject(ContextObject);
		}
	}

	return UToolMenus::Get()->GenerateWidget(OldShowMenuName, MenuContext);
}

FToolMenuEntry UE::MaterialEditor::CreateShowSubmenu()
{
	FToolMenuEntry Entry = FToolMenuEntry::InitSubMenu(
		"Show",
		LOCTEXT("ShowSubmenuLabel", "Show"),
		LOCTEXT("ShowSubmenuTooltip", "Show options"),
		FNewToolMenuDelegate::CreateLambda(
			[](UToolMenu* Submenu) -> void
			{
				UE::MaterialEditor::FillShowSubmenu(Submenu);
			}
		)
	);
	Entry.Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "Level.VisibleHighlightIcon16x");
	Entry.InsertPosition.Position = EToolMenuInsertType::Last;
	Entry.ToolBarData.LabelOverride = FText();
	Entry.ToolBarData.ResizeParams.ClippingPriority = 800;

	return Entry;
}

void UE::MaterialEditor::FillShowSubmenu(UToolMenu* InMenu, bool bInShowViewportStatsToggle)
{
	if (UUnrealEdViewportToolbarContext* const EditorViewportContext =
			InMenu->FindContext<UUnrealEdViewportToolbarContext>())
	{
		if (TSharedPtr<SMaterialEditor3DPreviewViewport> StaticMeshEditorViewport =
				StaticCastSharedPtr<SMaterialEditor3DPreviewViewport>(EditorViewportContext->Viewport.Pin()))
		{
			FToolMenuSection& UnnamedSection = InMenu->FindOrAddSection(NAME_None);

			if (bInShowViewportStatsToggle)
			{
				UnnamedSection.AddMenuEntry(
					FEditorViewportCommands::Get().ToggleStats, LOCTEXT("ViewportStatsLabel", "Viewport Stats")
				);

				UnnamedSection.AddSeparator(NAME_None);
			}

			UnnamedSection.AddMenuEntry(FMaterialEditorCommands::Get().ToggleMaterialStats);
		}
	}
}

void UE::MaterialEditor::ExtendPreviewSceneSettingsSubmenu(FName InSubmenuName)
{
	UToolMenu* const Submenu = UToolMenus::Get()->ExtendMenu(InSubmenuName);
	if (!Submenu)
	{
		return;
	}

	FToolMenuSection& PreviewMeshSection = Submenu->FindOrAddSection(
		"AssetViewerPreviewMeshSection", LOCTEXT("AssetViewerPreviewMeshSectionLabel", "Preview Mesh Options")
	);
	FToolMenuEntry& SphereEntry =
		PreviewMeshSection.AddMenuEntry(FMaterialEditorCommands::Get().SetSpherePreview);
	SphereEntry.SetShowInToolbarTopLevel(true);

	FToolMenuEntry& CylinderEntry =
		PreviewMeshSection.AddMenuEntry(FMaterialEditorCommands::Get().SetCylinderPreview);
	CylinderEntry.SetShowInToolbarTopLevel(true);

	FToolMenuEntry& PlaneEntry =
		PreviewMeshSection.AddMenuEntry(FMaterialEditorCommands::Get().SetPlanePreview);
	PlaneEntry.SetShowInToolbarTopLevel(true);

	FToolMenuEntry& CubeEntry = PreviewMeshSection.AddMenuEntry(FMaterialEditorCommands::Get().SetCubePreview);
	CubeEntry.SetShowInToolbarTopLevel(true);

	FToolMenuEntry& MeshFromSelectionEntry =
		PreviewMeshSection.AddMenuEntry(FMaterialEditorCommands::Get().SetPreviewMeshFromSelection);
	MeshFromSelectionEntry.Label =
		LOCTEXT("SetPreviewMeshFromSelectionLabel", "Static Mesh in Content Browser");
	MeshFromSelectionEntry.SetShowInToolbarTopLevel(true);
	MeshFromSelectionEntry.Icon = FSlateIconFinder::FindIconForClass(UStaticMesh::StaticClass());

	FToolMenuSection& ProfileOptionsSection = Submenu->FindOrAddSection(
		"AssetViewerProfileOptionsSection",
		LOCTEXT("AssetViewerProfileOptionsSectionLabel", "Preview Scene Options")
	);
	ProfileOptionsSection.AddMenuEntry(FMaterialEditorCommands::Get().TogglePreviewBackground);
}

#undef LOCTEXT_NAMESPACE

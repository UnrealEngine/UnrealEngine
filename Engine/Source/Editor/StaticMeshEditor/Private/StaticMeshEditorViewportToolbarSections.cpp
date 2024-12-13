// Copyright Epic Games, Inc. All Rights Reserved.

#include "StaticMeshEditorViewportToolbarSections.h"

#include "SStaticMeshEditorViewport.h"
#include "StaticMeshEditorActions.h"
#include "StaticMeshViewportLODCommands.h"
#include "ToolMenu.h"
#include "ToolMenuSection.h"
#include "ToolMenus.h"
#include "ViewportToolbar/UnrealEdViewportToolbar.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"

#define LOCTEXT_NAMESPACE "StaticMeshEditorViewportToolbarSections"

namespace UE::StaticMeshEditor::Private
{
void PopulateLODSubmenu(UToolMenu* InMenu)
{
	if (UUnrealEdViewportToolbarContext* const EditorViewportContext =
			InMenu->FindContext<UUnrealEdViewportToolbarContext>())
	{
		if (TSharedPtr<SStaticMeshEditorViewport> StaticMeshEditorViewport =
				StaticCastSharedPtr<SStaticMeshEditorViewport>(EditorViewportContext->Viewport.Pin()))
		{
			const FStaticMeshViewportLODCommands& Actions = FStaticMeshViewportLODCommands::Get();

			FToolMenuSection& PreviewLODSection =
				InMenu->FindOrAddSection("StaticMeshViewportPreviewLODs", LOCTEXT("ShowLOD_PreviewLabel", "Preview LODs"));

			PreviewLODSection.AddMenuEntry(Actions.LODAuto);
			PreviewLODSection.AddMenuEntry(Actions.LOD0);

			int32 LODCount = StaticMeshEditorViewport->GetLODModelCount();
			for (int32 LODId = 1; LODId < LODCount; ++LODId)
			{
				FString TitleLabel = FString::Printf(TEXT(" LOD %d"), LODId);

				FUIAction Action(
					FExecuteAction::CreateSP(
						StaticMeshEditorViewport.ToSharedRef(), &SStaticMeshEditorViewport::OnSetLODModel, LODId + 1
					),
					FCanExecuteAction(),
					FIsActionChecked::CreateSP(
						StaticMeshEditorViewport.ToSharedRef(), &SStaticMeshEditorViewport::IsLODModelSelected, LODId + 1
					)
				);

				PreviewLODSection.AddMenuEntry(
					FName(TitleLabel),
					FText::FromString(TitleLabel),
					FText::GetEmpty(),
					FSlateIcon(),
					Action,
					EUserInterfaceActionType::RadioButton
				);
			}
		}
	}
}
} // namespace UE::StaticMeshEditor::Private

FText UE::StaticMeshEditor::GetLODMenuLabel(const TSharedPtr<SStaticMeshEditorViewport>& InStaticMeshEditorViewport)
{
	FText Label = LOCTEXT("LODMenu_AutoLabel", "LOD Auto");

	if (InStaticMeshEditorViewport)
	{
		int32 LODSelectionType = InStaticMeshEditorViewport->GetLODSelection();

		if (LODSelectionType > 0)
		{
			FString TitleLabel = FString::Printf(TEXT("LOD %d"), LODSelectionType - 1);
			Label = FText::FromString(TitleLabel);
		}
	}

	return Label;
}

void UE::StaticMeshEditor::ExtendCameraSubmenu(FName InCameraOptionsSubmenuName)
{
	UToolMenu* const Submenu = UToolMenus::Get()->ExtendMenu(InCameraOptionsSubmenuName);

	FToolMenuSection& PositioningSection =
		Submenu->FindOrAddSection("Positioning", LOCTEXT("PositioningLabel", "Positioning"));

	PositioningSection.AddEntry(UE::UnrealEd::CreateCameraSpeedMenu());
}

FToolMenuEntry UE::StaticMeshEditor::CreateLODSubmenu()
{
	FToolMenuEntry Entry = FToolMenuEntry::InitDynamicEntry(
		"DynamicLODOptions",
		FNewToolMenuSectionDelegate::CreateLambda(
			[](FToolMenuSection& InDynamicSection) -> void
			{
				if (UUnrealEdViewportToolbarContext* const EditorViewportContext =
						InDynamicSection.FindContext<UUnrealEdViewportToolbarContext>())
				{
					TWeakPtr<SStaticMeshEditorViewport> StaticMeshEditorViewportWeak =
						StaticCastSharedPtr<SStaticMeshEditorViewport>(EditorViewportContext->Viewport.Pin());

					// Label updates based on currently selected LOD
					const TAttribute<FText> Label = TAttribute<FText>::CreateLambda(
						[StaticMeshEditorViewportWeak]()
						{
							if (TSharedPtr<SStaticMeshEditorViewport> Viewport = StaticMeshEditorViewportWeak.Pin())
							{
								return GetLODMenuLabel(Viewport);
							}

							return LOCTEXT("LODSubmenuLabel", "LOD");
						}
					);

					FToolMenuEntry& Entry = InDynamicSection.AddSubMenu(
						"LOD",
						Label,
						FText(),
						FNewToolMenuDelegate::CreateLambda(
							[](UToolMenu* Submenu) -> void
							{
								UE::StaticMeshEditor::Private::PopulateLODSubmenu(Submenu);
							}
						)
					);
					Entry.InsertPosition.Position = EToolMenuInsertType::Last;
					Entry.ToolBarData.ResizeParams.ClippingPriority = 800;
				}
			}
		)
	);
	return Entry;
}

FToolMenuEntry UE::StaticMeshEditor::CreateShowSubmenu()
{
	FToolMenuEntry Entry = FToolMenuEntry::InitSubMenu(
		"Show",
		LOCTEXT("ShowSubmenuLabel", "Show"),
		FText(),
		FNewToolMenuDelegate::CreateLambda(
			[](UToolMenu* Submenu) -> void
			{
				FillShowSubmenu(Submenu);
			}
		)
	);
	Entry.Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "Level.VisibleHighlightIcon16x");
	Entry.InsertPosition.Position = EToolMenuInsertType::Last;
	Entry.ToolBarData.LabelOverride = FText();
	Entry.ToolBarData.ResizeParams.ClippingPriority = 800;

	return Entry;
}

TSharedRef<SWidget> UE::StaticMeshEditor::GenerateLODMenuWidget(const TSharedPtr<SStaticMeshEditorViewport>& InStaticMeshEditorViewport
)
{
	if (!InStaticMeshEditorViewport)
	{
		return SNullWidget::NullWidget;
	}

	// We generate a menu via UToolMenus, so we can use FillShowSubmenu call from both old and new toolbar
	FName OldShowMenuName = "StaticMeshEditor.OldViewportToolbar.LODMenu";

	if (!UToolMenus::Get()->IsMenuRegistered(OldShowMenuName))
	{
		if (UToolMenu* Menu = UToolMenus::Get()->RegisterMenu(OldShowMenuName, NAME_None, EMultiBoxType::Menu, false))
		{
			Menu->AddDynamicSection(
				"BaseSection",
				FNewToolMenuDelegate::CreateLambda(
					[](UToolMenu* InMenu)
					{
						UE::StaticMeshEditor::Private::PopulateLODSubmenu(InMenu);
					}
				)
			);
		}
	}

	FToolMenuContext MenuContext;
	{
		MenuContext.AppendCommandList(InStaticMeshEditorViewport->GetCommandList());

		// Add the UnrealEd viewport toolbar context.
		{
			UUnrealEdViewportToolbarContext* const ContextObject =
				UE::UnrealEd::CreateViewportToolbarDefaultContext(InStaticMeshEditorViewport);

			MenuContext.AddObject(ContextObject);
		}
	}

	return UToolMenus::Get()->GenerateWidget(OldShowMenuName, MenuContext);
}

TSharedRef<SWidget> UE::StaticMeshEditor::GenerateShowMenuWidget(const TSharedPtr<SStaticMeshEditorViewport>& InStaticMeshEditorViewport
)
{
	if (!InStaticMeshEditorViewport)
	{
		return SNullWidget::NullWidget;
	}

	InStaticMeshEditorViewport->OnFloatingButtonClicked();

	// We generate a menu via UToolMenus, so we can use FillShowSubmenu call from both old and new toolbar
	FName OldShowMenuName = "StaticMesh.OldViewportToolbar.Show";

	if (!UToolMenus::Get()->IsMenuRegistered(OldShowMenuName))
	{
		UToolMenu* Menu = UToolMenus::Get()->RegisterMenu(OldShowMenuName, NAME_None, EMultiBoxType::Menu, false);
		Menu->AddDynamicSection(
			"BaseSection",
			FNewToolMenuDelegate::CreateLambda(
				[](UToolMenu* InMenu)
				{
					constexpr bool bShowGridToggle = true;
					FillShowSubmenu(InMenu);
				}
			)
		);
	}

	FToolMenuContext MenuContext;
	{
		MenuContext.AppendCommandList(InStaticMeshEditorViewport->GetCommandList());

		// Add the UnrealEd viewport toolbar context.
		{
			UUnrealEdViewportToolbarContext* const ContextObject =
				UE::UnrealEd::CreateViewportToolbarDefaultContext(InStaticMeshEditorViewport);

			MenuContext.AddObject(ContextObject);
		}
	}

	return UToolMenus::Get()->GenerateWidget(OldShowMenuName, MenuContext);
}

void UE::StaticMeshEditor::FillShowSubmenu(UToolMenu* InMenu)
{
	if (UUnrealEdViewportToolbarContext* const EditorViewportContext =
			InMenu->FindContext<UUnrealEdViewportToolbarContext>())
	{
		if (TSharedPtr<SStaticMeshEditorViewport> StaticMeshEditorViewport =
				StaticCastSharedPtr<SStaticMeshEditorViewport>(EditorViewportContext->Viewport.Pin()))
		{
			FToolMenuSection& UnnamedSection = InMenu->FindOrAddSection(NAME_None);
			const FStaticMeshEditorCommands& Commands = FStaticMeshEditorCommands::Get();

			UnnamedSection.AddMenuEntry(Commands.SetShowNaniteFallback);
			UnnamedSection.AddMenuEntry(Commands.SetShowDistanceField);
			UnnamedSection.AddMenuEntry(Commands.SetShowRayTracingFallback);

			FToolMenuSection& MeshComponentsSection =
				InMenu->FindOrAddSection("MeshComponents", LOCTEXT("MeshComponments", "Mesh Components"));

			MeshComponentsSection.AddMenuEntry(Commands.SetShowSockets);
			MeshComponentsSection.AddMenuEntry(Commands.SetShowVertices);
			MeshComponentsSection.AddMenuEntry(Commands.SetShowVertexColor);
			MeshComponentsSection.AddMenuEntry(Commands.SetShowNormals);
			MeshComponentsSection.AddMenuEntry(Commands.SetShowTangents);
			MeshComponentsSection.AddMenuEntry(Commands.SetShowBinormals);

			MeshComponentsSection.AddSeparator(NAME_None);

			MeshComponentsSection.AddMenuEntry(Commands.SetShowPivot);

			bool bShowGridToggle = !EditorViewportContext->ExcludedShowMenuFlags.Contains(FEngineShowFlags::SF_Grid);
			if (bShowGridToggle)
			{
				MeshComponentsSection.AddMenuEntry(Commands.SetShowGrid);
			}

			MeshComponentsSection.AddMenuEntry(Commands.SetShowBounds);
			MeshComponentsSection.AddMenuEntry(Commands.SetShowSimpleCollision);
			MeshComponentsSection.AddMenuEntry(Commands.SetShowComplexCollision);
			MeshComponentsSection.AddMenuEntry(Commands.SetShowPhysicalMaterialMasks);
		}
	}
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Viewport/CharacterEditorViewModesMenu.h"

// SlateCore
#include "Styling/AppStyle.h"

// ToolMenus
#include "ToolMenus.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"

// UnrealEd
#include "EditorViewportClient.h"
#include "SEditorViewport.h"
#include "ViewportToolbar/UnrealEdViewportToolbar.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"

// CommonMenuExtensions (GPU visualization view-mode command sets)
#include "BufferVisualizationMenuCommands.h"
#include "NaniteVisualizationMenuCommands.h"
#include "LumenVisualizationMenuCommands.h"
#include "SubstrateVisualizationMenuCommands.h"
#include "GroomVisualizationMenuCommands.h"
#include "VirtualShadowMapVisualizationMenuCommands.h"

// Engine
#include "GroomVisualizationData.h"
#include "VirtualShadowMapVisualizationData.h"

// RenderCore
#include "RenderUtils.h"

#define LOCTEXT_NAMESPACE "CharacterEditorViewModesMenu"

namespace UE::CharacterEdit::ViewModesMenu
{
	/** Appends the visualization view modes. Dynamic section: resolves the client at generate time. */
	static void PopulateVisualizationViewModes(UToolMenu* InMenu)
	{
		UUnrealEdViewportToolbarContext* Context = InMenu->FindContext<UUnrealEdViewportToolbarContext>();
		if (!Context)
		{
			return;
		}

		const TSharedPtr<SEditorViewport> EditorViewport = Context->Viewport.Pin();
		if (!EditorViewport)
		{
			return;
		}

		const TWeakPtr<FEditorViewportClient> WeakClient = EditorViewport->GetViewportClient();

		FToolMenuSection& Section = InMenu->FindOrAddSection("ViewMode");

		Section.AddSubMenu(
			"VisualizeBufferViewMode",
			LOCTEXT("VisualizeBufferViewModeDisplayName", "Buffer Visualization"),
			LOCTEXT("BufferVisualizationMenu_ToolTip", "Select a mode for buffer visualization"),
			FNewMenuDelegate::CreateStatic(&FBufferVisualizationMenuCommands::BuildVisualisationSubMenu),
			FUIAction(
				FExecuteAction(),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([WeakClient]()
				{
					if (const TSharedPtr<FEditorViewportClient> Client = WeakClient.Pin())
					{
						return Client->IsViewModeEnabled(VMI_VisualizeBuffer);
					}
					return false;
				})
			),
			EUserInterfaceActionType::RadioButton,
			/* bInOpenSubMenuOnClick = */ false,
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "EditorViewport.VisualizeBufferMode")
		);

		Section.AddSubMenu(
			"VisualizeNaniteViewMode",
			LOCTEXT("VisualizeNaniteViewModeDisplayName", "Nanite Visualization"),
			LOCTEXT("NaniteVisualizationMenu_ToolTip", "Select a mode for Nanite visualization"),
			FNewMenuDelegate::CreateStatic(&FNaniteVisualizationMenuCommands::BuildVisualisationSubMenu),
			FUIAction(
				FExecuteAction(),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([WeakClient]()
				{
					if (const TSharedPtr<FEditorViewportClient> Client = WeakClient.Pin())
					{
						return Client->IsViewModeEnabled(VMI_VisualizeNanite);
					}
					return false;
				})
			),
			EUserInterfaceActionType::RadioButton,
			/* bInOpenSubMenuOnClick = */ false,
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "EditorViewport.VisualizeNaniteMode")
		);

		Section.AddSubMenu(
			"VisualizeLumenViewMode",
			LOCTEXT("VisualizeLumenViewModeDisplayName", "Lumen"),
			LOCTEXT("LumenVisualizationMenu_ToolTip", "Select a mode for Lumen visualization"),
			FNewMenuDelegate::CreateStatic(&FLumenVisualizationMenuCommands::BuildVisualisationSubMenu),
			FUIAction(
				FExecuteAction(),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([WeakClient]()
				{
					if (const TSharedPtr<FEditorViewportClient> Client = WeakClient.Pin())
					{
						return Client->IsViewModeEnabled(VMI_VisualizeLumen);
					}
					return false;
				})
			),
			EUserInterfaceActionType::RadioButton,
			/* bInOpenSubMenuOnClick = */ false,
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "EditorViewport.VisualizeLumenMode")
		);

		if (Substrate::IsSubstrateEnabled())
		{
			Section.AddSubMenu(
				"VisualizeSubstrateViewMode",
				LOCTEXT("VisualizeSubstrateViewModeDisplayName", "Substrate"),
				LOCTEXT("SubstrateVisualizationMenu_ToolTip", "Select a mode for Substrate visualization"),
				FNewMenuDelegate::CreateStatic(&FSubstrateVisualizationMenuCommands::BuildVisualisationSubMenu),
				FUIAction(
					FExecuteAction(),
					FCanExecuteAction(),
					FIsActionChecked::CreateLambda([WeakClient]()
					{
						if (const TSharedPtr<FEditorViewportClient> Client = WeakClient.Pin())
						{
							return Client->IsViewModeEnabled(VMI_VisualizeSubstrate);
						}
						return false;
					})
				),
				EUserInterfaceActionType::RadioButton,
				/* bInOpenSubMenuOnClick = */ false,
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "EditorViewport.VisualizeSubstrateMode")
			);
		}

		if (IsGroomEnabled())
		{
			Section.AddEntry(FGroomVisualizationMenuCommands::BuildVisualizationSubMenuItem(WeakClient));
		}

		Section.AddSubMenu(
			"VisualizeVirtualShadowMapViewMode",
			LOCTEXT("VisualizeVirtualShadowMapViewModeDisplayName", "Virtual Shadow Map"),
			LOCTEXT("VirtualShadowMapVisualizationMenu_ToolTip", "Select a mode for virtual shadow map visualization"),
			FNewMenuDelegate::CreateStatic(&FVirtualShadowMapVisualizationMenuCommands::BuildVisualisationSubMenu),
			FUIAction(
				FExecuteAction(),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([WeakClient]()
				{
					if (const TSharedPtr<FEditorViewportClient> Client = WeakClient.Pin())
					{
						return GetVirtualShadowMapVisualizationData().IsVSMViewMode(Client->GetViewMode());
					}
					return false;
				})
			),
			EUserInterfaceActionType::RadioButton,
			/* bInOpenSubMenuOnClick = */ false,
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "EditorViewport.VisualizeVirtualShadowMapMode")
		);
	}
}

void FCharacterEditorViewModesMenu::AddViewModesSubmenu(FToolMenuSection& InSection, FName InViewportToolbarMenuName)
{
	// Engine base view modes.
	InSection.AddEntry(UE::UnrealEd::CreateViewModesSubmenu());

	// Extend that submenu (registered as "<toolbar>.ViewModes") with the visualization modes.
	if (UToolMenu* ViewModesSubmenu =
			UToolMenus::Get()->ExtendMenu(UToolMenus::JoinMenuPaths(InViewportToolbarMenuName, "ViewModes")))
	{
		ViewModesSubmenu->AddDynamicSection(
			"CharacterEditorViewModesVisualizers",
			FNewToolMenuDelegate::CreateLambda(
				[](UToolMenu* InDynamicMenu) -> void
				{
					UE::CharacterEdit::ViewModesMenu::PopulateVisualizationViewModes(InDynamicMenu);
				}));
	}
}

void FCharacterEditorViewModesMenu::BindVisualizationCommands(FUICommandList& InCommandList, const TSharedRef<FEditorViewportClient>& InClient)
{
	FBufferVisualizationMenuCommands::Get().BindCommands(InCommandList, InClient);
	FNaniteVisualizationMenuCommands::Get().BindCommands(InCommandList, InClient);
	FLumenVisualizationMenuCommands::Get().BindCommands(InCommandList, InClient);
	if (Substrate::IsSubstrateEnabled())
	{
		FSubstrateVisualizationMenuCommands::Get().BindCommands(InCommandList, InClient);
	}
	if (IsGroomEnabled())
	{
		FGroomVisualizationMenuCommands::Get().BindCommands(InCommandList, InClient);
	}
	FVirtualShadowMapVisualizationMenuCommands::Get().BindCommands(InCommandList, InClient);
}

#undef LOCTEXT_NAMESPACE

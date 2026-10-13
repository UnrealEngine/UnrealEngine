// Copyright Epic Games, Inc. All Rights Reserved.

#include "Viewport/CharacterEditorViewportMenus.h"

#include "Misc/Attribute.h"
#include "Styling/AppStyle.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "ToolMenus.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"

#include "EditorViewportClient.h"
#include "SEditorViewport.h"
#include "ViewportToolbar/UnrealEdViewportToolbar.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"

#include "ShowFlagMenuCommands.h"
#include "BufferVisualizationMenuCommands.h"
#include "NaniteVisualizationMenuCommands.h"
#include "LumenVisualizationMenuCommands.h"
#include "SubstrateVisualizationMenuCommands.h"
#include "GroomVisualizationMenuCommands.h"
#include "VirtualShadowMapVisualizationMenuCommands.h"

#include "GroomVisualizationData.h"
#include "VirtualShadowMapVisualizationData.h"

#include "RenderUtils.h"
#include "Tools/Viewport/CharacterEditViewportProfileTool.h"

#define LOCTEXT_NAMESPACE "CharacterEditorViewModesMenu"

namespace UE::CharacterEdit::Viewport::Private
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

void UE::CharacterEdit::Viewport::AddViewModesSubmenu(FToolMenuSection& InSection, FName InViewportToolbarMenuName)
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
					UE::CharacterEdit::Viewport::Private::PopulateVisualizationViewModes(InDynamicMenu);
				}));
	}
}

void UE::CharacterEdit::Viewport::BindVisualizationCommands(FUICommandList& InCommandList, const TSharedRef<FEditorViewportClient>& InClient)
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

void UE::CharacterEdit::Viewport::AddShowFlagsSubmenu(FToolMenuSection& InSection, FUIAction InUseDefaultsAction)
{
	if (!InUseDefaultsAction.ExecuteAction.IsBound())
	{
		InUseDefaultsAction.CanExecuteAction = FCanExecuteAction::CreateLambda([]()
		{
			return false;
		});
	}
	InSection.AddEntry(UE::UnrealEd::CreateShowSubmenu(FNewToolMenuDelegate::CreateLambda([InUseDefaultsAction](UToolMenu* InMenu)
	{
		FToolMenuSection& DefaultsSection = InMenu->FindOrAddSection("Defaults");
		DefaultsSection.AddMenuEntry(
			"UseDefaults",
			NSLOCTEXT("CharacterEditorViewportMenus", "UseDefaults", "Use Defaults"),
			NSLOCTEXT("CharacterEditorViewportMenus", "UseDefaultsTooltip", "Reset show flags to the active viewport profile's defaults."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelViewport.UseDefaultShowFlags"),
			InUseDefaultsAction);
		DefaultsSection.AddSeparator("DefaultsSeparator");
		UE::UnrealEd::AddDefaultShowFlags(InMenu);
	})));
}

void UE::CharacterEdit::Viewport::BindShowFlagCommands(FUICommandList& InCommandList, const TSharedRef<FEditorViewportClient>& InClient)
{
	FShowFlagMenuCommands::Get().BindCommands(InCommandList, InClient);
}

#undef LOCTEXT_NAMESPACE

#define LOCTEXT_NAMESPACE "CharacterViewportProfileToolMenu"

FToolMenuEntry UE::CharacterEdit::Viewport::CreateViewportProfileSubmenu(TNotNull<UCharacterEditViewportProfileTool*> InTool)
{
	const TWeakObjectPtr<UCharacterEditViewportProfileTool> WeakTool(NotNullGet(InTool));
	const TAttribute<FText> Label = TAttribute<FText>::CreateLambda([WeakTool]()
	{
		if (const UCharacterEditViewportProfileTool* Tool = WeakTool.Get())
		{
			const FText DisplayName = Tool->GetActiveDisplayName();
			if (!DisplayName.IsEmpty())
			{
				return DisplayName;
			}
		}
		return LOCTEXT("ViewportProfileLabel", "Viewport Profile");
	});

	FToolMenuEntry Entry = FToolMenuEntry::InitSubMenu(
		"ViewportProfile",
		Label,
		LOCTEXT("ViewportProfileTooltip", "Select a viewport profile."),
		FNewToolMenuDelegate::CreateLambda([WeakTool](UToolMenu* InMenu)
		{
			if (UCharacterEditViewportProfileTool* Tool = WeakTool.Get())
			{
				PopulateViewportProfileMenu(InMenu, Tool);
			}
		}),
		FUIAction(
			FExecuteAction(),
			FCanExecuteAction::CreateLambda([WeakTool]()
			{
				const UCharacterEditViewportProfileTool* Tool = WeakTool.Get();
				return Tool && Tool->GetActiveProfile() && !Tool->GetProfiles().IsEmpty();
			})),
		EUserInterfaceActionType::Button,
		false,
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "EditorViewport.LitMode"));
	Entry.ToolBarData.ResizeParams.ClippingPriority = 800;
	return Entry;
}

void UE::CharacterEdit::Viewport::PopulateViewportProfileMenu(UToolMenu* InMenu, TNotNull<UCharacterEditViewportProfileTool*> InTool)
{
	if (!InMenu || !InTool->GetActiveProfile())
	{
		return;
	}

	const TWeakObjectPtr<UCharacterEditViewportProfileTool> WeakTool(NotNullGet(InTool));
	FToolMenuSection& Section = InMenu->FindOrAddSection("ViewportProfiles", LOCTEXT("ViewportProfilesSection", "Viewport Profiles"));
	for (const FCharacterEditViewportProfile& Profile : InTool->GetProfiles())
	{
		const FName ProfileName = Profile.ProfileName;
		const FText DisplayName = Profile.DisplayName.IsEmpty() ? FText::FromName(ProfileName) : Profile.DisplayName;
		Section.AddMenuEntry(
			ProfileName,
			DisplayName,
			FText::Format(LOCTEXT("SelectProfileTooltip", "Apply viewport profile: {0} ({1}). Selecting it again restores its authored viewport settings."), DisplayName, FText::FromName(ProfileName)),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([WeakTool, ProfileName]()
				{
					if (UCharacterEditViewportProfileTool* CurrentTool = WeakTool.Get())
					{
						if (CurrentTool->GetActiveProfileName() == ProfileName)
						{
							// Reselection restores authored viewport settings, including preview post processing, without an undo entry.
							CurrentTool->RefreshViewport();
						}
						else
						{
							CurrentTool->SetActiveProfile(ProfileName);
						}
					}
				}),
				FCanExecuteAction::CreateLambda([WeakTool, ProfileName]()
				{
					const UCharacterEditViewportProfileTool* CurrentTool = WeakTool.Get();
					const UCharacterViewportProfileConfig* Config = CurrentTool ? CurrentTool->GetConfig() : nullptr;
					return Config && Config->FindProfileByName(ProfileName);
				}),
				FIsActionChecked::CreateLambda([WeakTool, ProfileName]()
				{
					const UCharacterEditViewportProfileTool* CurrentTool = WeakTool.Get();
					return CurrentTool && CurrentTool->GetActiveProfileName() == ProfileName;
				})),
			EUserInterfaceActionType::RadioButton);
	}
}

#undef LOCTEXT_NAMESPACE

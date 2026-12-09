// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Viewport/CharacterEditorViewportMenus.h"

#include "Misc/Attribute.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "ToolMenus.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "InputCoreTypes.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Colors/SColorPicker.h"
#include "ScopedTransaction.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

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
#define LOCTEXT_NAMESPACE "CharacterEditorViewportDebugMenu"

namespace UE::CharacterEdit::Viewport::Private
{
	struct FViewportDebugPartMenu
	{
		TWeakObjectPtr<UCharacterEditViewportProfileTool> ProfileTool;
		FName Part;

		UCharacterEditViewportProfileTool* GetTool() const
		{
			return ProfileTool.Get();
		}

		FCharacterViewportDebugPartSettings GetSettings() const
		{
			if (const UCharacterEditViewportProfileTool* Tool = GetTool())
			{
				if (const FCharacterViewportDebugPartSettings* Settings = Tool->GetDebugSettings().Parts.Find(Part))
				{
					return *Settings;
				}
			}
			return FCharacterViewportDebugPartSettings();
		}

		bool IsAvailable() const
		{
			const UCharacterEditViewportProfileTool* Tool = GetTool();
			return Tool && Tool->HasViewportController() && Tool->IsDebugPartAvailable(Part);
		}

		bool AreGlobalBonesEnabled() const
		{
			const UCharacterEditViewportProfileTool* Tool = GetTool();
			return Tool && Tool->AreGlobalBonesEnabled();
		}

		bool AreBoneColorControlsEnabled() const
		{
			return IsAvailable() && GetSettings().bShowBones && !AreGlobalBonesEnabled();
		}

		bool CanEditBoneColor() const
		{
			return AreBoneColorControlsEnabled() && !GetSettings().bUseMultiColoredBones;
		}
	};

	static void AddDebugToggle(
		FToolMenuSection& InSection,
		const FViewportDebugPartMenu& InPartMenu,
		FName InName,
		const FText& InLabel,
		const FText& InTooltip,
		bool FCharacterViewportDebugPartSettings::* InMember,
		const FSlateIcon& InIcon = FSlateIcon())
	{
		InSection.AddMenuEntry(InName, InLabel, InTooltip, InIcon, FUIAction(
			FExecuteAction::CreateLambda([InPartMenu, InMember]()
			{
				if (InPartMenu.IsAvailable())
				{
					if (UCharacterEditViewportProfileTool* Tool = InPartMenu.GetTool())
					{
						FCharacterViewportDebugPartSettings Settings = InPartMenu.GetSettings();
						Settings.*InMember = !(Settings.*InMember);
						Tool->SetDebugPartSettings(InPartMenu.Part, Settings);
					}
				}
			}),
			FCanExecuteAction::CreateLambda([InPartMenu]()
			{
				return InPartMenu.IsAvailable();
			}),
			FIsActionChecked::CreateLambda([InPartMenu, InMember]()
			{
				return InPartMenu.GetSettings().*InMember;
			})),
			EUserInterfaceActionType::ToggleButton);
	}

	static void AddColoredBonesToggle(FToolMenuSection& InSection, const FViewportDebugPartMenu& InPartMenu)
	{
		InSection.AddMenuEntry("ColoredBones", LOCTEXT("ColoredBones", "Colored Bones"),
			LOCTEXT("ColoredBonesTooltip", "Use a distinct color for each bone. This control is available only when this part's custom bones are visible."),
			FSlateIcon(), FUIAction(
				FExecuteAction::CreateLambda([InPartMenu]()
				{
					if (InPartMenu.AreBoneColorControlsEnabled())
					{
						if (UCharacterEditViewportProfileTool* Tool = InPartMenu.GetTool())
						{
							FCharacterViewportDebugPartSettings Settings = InPartMenu.GetSettings();
							Settings.bUseMultiColoredBones = !Settings.bUseMultiColoredBones;
							Tool->SetDebugPartSettings(InPartMenu.Part, Settings);
						}
					}
				}),
				FCanExecuteAction::CreateLambda([InPartMenu]()
				{
					return InPartMenu.AreBoneColorControlsEnabled();
				}),
				FIsActionChecked::CreateLambda([InPartMenu]()
				{
					return InPartMenu.GetSettings().bUseMultiColoredBones;
				})),
			EUserInterfaceActionType::ToggleButton);
	}

	static TSharedRef<SWidget> CreateDebugValueRow(const FText& InLabel, const TSharedRef<SWidget>& InControl)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(38.0f, 0.0f, 8.0f, 0.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(120.0f)
				[
					SNew(STextBlock)
					.Font(FAppStyle::GetWidgetStyle<FTextBlockStyle>("Menu.Label").Font)
					.Text(InLabel)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 0.0f, 8.0f, 0.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(110.0f)
				[
					InControl
				]
			];
	}

	static void AddBoneColorPicker(FToolMenuSection& InSection, const FViewportDebugPartMenu& InPartMenu)
	{
		InSection.AddEntry(FToolMenuEntry::InitWidget("BoneColor",
			CreateDebugValueRow(LOCTEXT("BoneColor", "Bone Color"),
				SNew(SColorBlock)
				.Color_Lambda([InPartMenu]()
				{
					return InPartMenu.GetSettings().BoneColor;
				})
				.IsEnabled_Lambda([InPartMenu]()
				{
					return InPartMenu.CanEditBoneColor();
				})
				.ShowBackgroundForAlpha(false)
				.AlphaDisplayMode(EColorBlockAlphaDisplayMode::Ignore)
				.Size(FVector2D(72.0f, 18.0f))
				.OnMouseButtonDown_Lambda([InPartMenu](const FGeometry&, const FPointerEvent& MouseEvent)
				{
					if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !InPartMenu.CanEditBoneColor())
					{
						return FReply::Unhandled();
					}

					FColorPickerArgs PickerArgs;
					PickerArgs.bIsModal = true;
					PickerArgs.bOnlyRefreshOnOk = true;
					PickerArgs.bUseAlpha = false;
					PickerArgs.bClampValue = true;
					PickerArgs.InitialColor = InPartMenu.GetSettings().BoneColor;
					PickerArgs.OnColorCommitted = FOnLinearColorValueChanged::CreateLambda([InPartMenu](const FLinearColor InColor)
					{
						if (InPartMenu.CanEditBoneColor())
						{
							if (UCharacterEditViewportProfileTool* Tool = InPartMenu.GetTool())
							{
								FCharacterViewportDebugPartSettings Settings = InPartMenu.GetSettings();
								Settings.BoneColor = InColor;
								Tool->SetDebugPartSettings(InPartMenu.Part, Settings);
							}
						}
					});
					// The tool-menu popup closes when the modal picker opens, so intentionally do not parent the picker to it.
					OpenColorPicker(PickerArgs);
					return FReply::Handled();
				})
			), FText::GetEmpty()));
	}

	static TOptional<float> GetFloatMetaData(const FProperty& InProperty, FName InKey)
	{
		const FString& Value = InProperty.GetMetaData(InKey);
		return Value.IsEmpty() ? TOptional<float>() : TOptional<float>(FCString::Atof(*Value));
	}

	/** InPropertyName names a float member of FCharacterViewportDebugPartSettings; its ClampMin/ClampMax metadata bounds the slider. */
	static void AddDebugNumber(
		FToolMenuSection& InSection,
		const FViewportDebugPartMenu& InPartMenu,
		FName InPropertyName,
		const FText& InLabel,
		bool FCharacterViewportDebugPartSettings::* InEnabledMember)
	{
		const FFloatProperty* Property = FindFProperty<FFloatProperty>(FCharacterViewportDebugPartSettings::StaticStruct(), InPropertyName);
		if (!ensureMsgf(Property, TEXT("'%s' is not a float property of FCharacterViewportDebugPartSettings"), *InPropertyName.ToString()))
		{
			return;
		}

		const TOptional<float> Minimum = GetFloatMetaData(*Property, TEXT("ClampMin"));
		const TOptional<float> Maximum = GetFloatMetaData(*Property, TEXT("ClampMax"));

		auto SetValue = [InPartMenu, Property](float InValue)
		{
			if (InPartMenu.IsAvailable())
			{
				if (UCharacterEditViewportProfileTool* Tool = InPartMenu.GetTool())
				{
					FCharacterViewportDebugPartSettings Settings = InPartMenu.GetSettings();
					Property->SetPropertyValue_InContainer(&Settings, InValue);
					Tool->SetDebugPartSettings(InPartMenu.Part, Settings);
				}
			}
		};

		// Each drag step opens a nested tool transaction; the outer one folds the whole drag into a single undo entry.
		TSharedRef<TUniquePtr<FScopedTransaction>> DragTransaction = MakeShared<TUniquePtr<FScopedTransaction>>();

		InSection.AddEntry(FToolMenuEntry::InitWidget(InPropertyName,
			CreateDebugValueRow(InLabel,
				SNew(SBorder)
				.BorderImage(FAppStyle::Get().GetBrush("Menu.WidgetBorder"))
				.Padding(FMargin(1.0f))
				[
					SNew(SSpinBox<float>)
					.Style(&FAppStyle::Get(), "Menu.SpinBox")
					.Font(FAppStyle::GetFontStyle(TEXT("MenuItem.Font")))
					.MinValue(Minimum)
					.MaxValue(Maximum)
					.MinSliderValue(Minimum)
					.MaxSliderValue(Maximum)
					.IsEnabled_Lambda([InPartMenu, InEnabledMember]()
					{
						return InPartMenu.IsAvailable() && InPartMenu.GetSettings().*InEnabledMember
							&& (InEnabledMember != &FCharacterViewportDebugPartSettings::bShowBones || !InPartMenu.AreGlobalBonesEnabled());
					})
					.Value_Lambda([InPartMenu, Property]()
					{
						const FCharacterViewportDebugPartSettings Settings = InPartMenu.GetSettings();
						return Property->GetPropertyValue_InContainer(&Settings);
					})
					.OnBeginSliderMovement_Lambda([DragTransaction]()
					{
						*DragTransaction = MakeUnique<FScopedTransaction>(LOCTEXT("EditViewportDebugSettings", "Edit Viewport Debug Settings"));
					})
					.OnEndSliderMovement_Lambda([DragTransaction](float)
					{
						DragTransaction->Reset();
					})
					.OnValueChanged_Lambda(SetValue)
					.OnValueCommitted_Lambda([SetValue](float InValue, ETextCommit::Type)
					{
						SetValue(InValue);
					})
				]
			), FText::GetEmpty()));
	}

	static void PopulateDebugPartMenu(UToolMenu* InMenu, const FViewportDebugPartMenu& InPartMenu)
	{
		FToolMenuSection& Bones = InMenu->AddSection("Bones", LOCTEXT("BonesSection", "Bone Drawing"));
		AddDebugToggle(Bones, InPartMenu, "Bones", LOCTEXT("Bones", "Bones"),
			LOCTEXT("BonesTooltip", "Draw bones for this part. Global Show > Bones takes precedence; this selection is retained while global bones are enabled."),
			&FCharacterViewportDebugPartSettings::bShowBones);
		AddColoredBonesToggle(Bones, InPartMenu);
		AddBoneColorPicker(Bones, InPartMenu);
		AddDebugNumber(Bones, InPartMenu, GET_MEMBER_NAME_CHECKED(FCharacterViewportDebugPartSettings, BoneSize),
			LOCTEXT("BoneSize", "Bone Size"), &FCharacterViewportDebugPartSettings::bShowBones);

		FToolMenuSection& Axes = InMenu->AddSection("LocalAxes", LOCTEXT("AxesSection", "Local Rotation Axes"));
		AddDebugToggle(Axes, InPartMenu, "LocalAxes", LOCTEXT("LocalAxes", "Local Rotation Axes"),
			LOCTEXT("LocalAxesTooltip", "Draw the local rotation axes of this part's bones, independently of bone display."),
			&FCharacterViewportDebugPartSettings::bShowLocalAxes);
		AddDebugNumber(Axes, InPartMenu, GET_MEMBER_NAME_CHECKED(FCharacterViewportDebugPartSettings, AxesLength),
			LOCTEXT("AxesLength", "Axes Length"), &FCharacterViewportDebugPartSettings::bShowLocalAxes);
		AddDebugNumber(Axes, InPartMenu, GET_MEMBER_NAME_CHECKED(FCharacterViewportDebugPartSettings, AxesThickness),
			LOCTEXT("AxesThickness", "Axes Thickness"), &FCharacterViewportDebugPartSettings::bShowLocalAxes);

		FToolMenuSection& Vertices = InMenu->AddSection("Vertices", LOCTEXT("VerticesSection", "Vertices"));
		AddDebugToggle(Vertices, InPartMenu, "Vertices", LOCTEXT("Vertices", "Vertices"),
			LOCTEXT("VerticesTooltip", "Draw up to 5,000 sampled vertex positions at the current LOD. Requires CPU skinning and synchronizes with the renderer each frame; viewport performance may decrease."),
			&FCharacterViewportDebugPartSettings::bShowVertices);
		AddDebugNumber(Vertices, InPartMenu, GET_MEMBER_NAME_CHECKED(FCharacterViewportDebugPartSettings, VertexSize),
			LOCTEXT("VertexSize", "Point Size"), &FCharacterViewportDebugPartSettings::bShowVertices);

		FToolMenuSection& ShowVertex = InMenu->AddSection("ShowVertex", LOCTEXT("ShowVertexSection", "Vertex Normal Visualization"));
		AddDebugToggle(ShowVertex, InPartMenu, "Normals", LOCTEXT("Normals", "Normals"),
			LOCTEXT("NormalsTooltip", "Draw vertex normals for this part. Requires CPU skinning and may reduce viewport performance."),
			&FCharacterViewportDebugPartSettings::bShowNormals,
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "AnimViewportMenu.SetShowNormals", "AnimViewportMenu.SetShowNormals.Small"));
		AddDebugToggle(ShowVertex, InPartMenu, "Tangents", LOCTEXT("Tangents", "Tangents"),
			LOCTEXT("TangentsTooltip", "Draw vertex tangents for this part. Requires CPU skinning and may reduce viewport performance."),
			&FCharacterViewportDebugPartSettings::bShowTangents,
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "AnimViewportMenu.SetShowTangents", "AnimViewportMenu.SetShowTangents.Small"));
		AddDebugToggle(ShowVertex, InPartMenu, "Binormals", LOCTEXT("Binormals", "Binormals"),
			LOCTEXT("BinormalsTooltip", "Draw vertex binormals for this part. Requires CPU skinning and may reduce viewport performance."),
			&FCharacterViewportDebugPartSettings::bShowBinormals,
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "AnimViewportMenu.SetShowBinormals", "AnimViewportMenu.SetShowBinormals.Small"));
	}
}

FToolMenuEntry UE::CharacterEdit::Viewport::CreateViewportDebugSubmenu(
	TWeakObjectPtr<UCharacterEditViewportProfileTool> InTool)
{
	return FToolMenuEntry::InitSubMenu(
		"CharacterDebug", FText::GetEmpty(),
		LOCTEXT("CharacterDebugTooltip", "Character Debug: Configure per-mesh debug drawing without changing the character or viewport profile."),
		FNewToolMenuDelegate::CreateLambda([InTool](UToolMenu* InMenu)
		{
			FToolMenuSection& Reset = InMenu->AddSection("Reset");
			Reset.AddMenuEntry("ResetCharacterDebug", LOCTEXT("UseDebugDefaults", "Use Defaults"),
				LOCTEXT("ResetCharacterDebugTooltip", "Reset debug settings for all configured meshes. Global show flags and viewport profiles are unchanged."),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelViewport.UseDefaultShowFlags"), FUIAction(
					FExecuteAction::CreateLambda([InTool]()
					{
						if (UCharacterEditViewportProfileTool* Tool = InTool.Get())
						{
							if (Tool->HasViewportController())
							{
								Tool->ResetDebugSettings();
							}
						}
					}),
					FCanExecuteAction::CreateLambda([InTool]()
					{
						const UCharacterEditViewportProfileTool* Tool = InTool.Get();
						return Tool && Tool->HasViewportController();
					})));
			Reset.AddSeparator("DefaultsSeparator");

			FToolMenuSection& Parts = InMenu->AddSection("Parts", LOCTEXT("CharacterDebugSection", "Character Debug"));
			if (const UCharacterEditViewportProfileTool* Tool = InTool.Get())
			{
				for (const FCharacterViewportDebugPartDefinition& Part : Tool->GetDebugParts())
				{
					const Private::FViewportDebugPartMenu PartMenu{InTool, Part.Name};
					Parts.AddSubMenu(Part.Name,
						Part.DisplayName.IsEmpty() ? FText::FromName(Part.Name) : Part.DisplayName,
						FText::GetEmpty(),
						FNewToolMenuDelegate::CreateLambda([PartMenu](UToolMenu* InPartMenu)
						{
							Private::PopulateDebugPartMenu(InPartMenu, PartMenu);
						}), false, FSlateIcon(), false);
				}
			}
		}),
		FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([InTool]()
		{
			const UCharacterEditViewportProfileTool* Tool = InTool.Get();
			return Tool && Tool->HasViewportController() && !Tool->GetDebugParts().IsEmpty();
		})),
		EUserInterfaceActionType::Button, false,
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.SkeletalMeshComponent"), false);
}

#undef LOCTEXT_NAMESPACE

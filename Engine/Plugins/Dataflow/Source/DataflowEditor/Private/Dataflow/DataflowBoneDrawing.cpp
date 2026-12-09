// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/DataflowBoneDrawing.h"

#include "Dataflow/DataflowEditorCommands.h"
#include "Dataflow/DataflowEditorOptions.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "DataflowBoneDrawing"

namespace UE::Dataflow::BoneDrawing
{
	namespace Private
	{
		static const FDataflowBoneDrawSettings& GetSettings()
		{
			return GetDefault<UDataflowEditorOptions>()->BoneDrawSettings;
		}

		static void EditSettings(const bool bSaveConfig, TFunctionRef<void(FDataflowBoneDrawSettings&)> EditFunc)
		{
			FDataflowBoneDrawSettings Settings = GetSettings();
			EditFunc(Settings);
			GetMutableDefault<UDataflowEditorOptions>()->SetBoneDrawSettings(Settings, bSaveConfig);
		}

		/** Saves the config when destroyed with the bone size widget, i.e. when the menu closes, if the size was changed */
		struct FBoneDrawSizeConfigSaver
		{
			~FBoneDrawSizeConfigSaver()
			{
				if (bDirty && UObjectInitialized())
				{
					GetMutableDefault<UDataflowEditorOptions>()->SaveConfig();
				}
			}

			bool bDirty = false;
		};

		static void MakeBoneDrawingMenu(FMenuBuilder& MenuBuilder)
		{
			MenuBuilder.BeginSection(TEXT("BoneDrawing"), LOCTEXT("BoneDrawingSectionName", "Bone Drawing"));
			{
				// Spinning (drag or mouse wheel) doesn't always commit the value, so the config is saved when the menu closes
				const TSharedRef<FBoneDrawSizeConfigSaver> ConfigSaver = MakeShared<FBoneDrawSizeConfigSaver>();

				const TSharedRef<SWidget> BoneDrawSizeWidget =
					SNew(SBox)
					.HAlign(HAlign_Right)
					[
						SNew(SBox)
						.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
						.WidthOverride(100.0f)
						[
							SNew(SSpinBox<float>)
							.ToolTipText(LOCTEXT("BoneDrawSizeToolTip", "Change bone size in viewport."))
							.MinValue(0.0f)
							.MaxSliderValue(10.0f)
							.SupportDynamicSliderMaxValue(true)
							.Value_Lambda([]()
							{
								return GetSettings().BoneDrawSize;
							})
							.OnValueChanged_Lambda([ConfigSaver](const float BoneDrawSize)
							{
								constexpr bool bSaveConfig = false;
								EditSettings(bSaveConfig, [BoneDrawSize](FDataflowBoneDrawSettings& Settings)
								{
									Settings.BoneDrawSize = BoneDrawSize;
								});
								ConfigSaver->bDirty = true;
							})
						]
					];
				MenuBuilder.AddWidget(BoneDrawSizeWidget, LOCTEXT("BoneDrawSize", "Bone Draw Size:"));

				const FDataflowEditorCommandsImpl& Commands = FDataflowEditorCommands::Get();
				MenuBuilder.AddMenuEntry(Commands.ShowBoneDrawAll);
				MenuBuilder.AddMenuEntry(Commands.ShowBoneDrawSelected);
				MenuBuilder.AddMenuEntry(Commands.ShowBoneDrawSelectedAndParents);
				MenuBuilder.AddMenuEntry(Commands.ShowBoneDrawSelectedAndChildren);
				MenuBuilder.AddMenuEntry(Commands.ShowBoneDrawSelectedAndParentsAndChildren);
				MenuBuilder.AddMenuEntry(Commands.ShowBoneDrawNone);
			}
			MenuBuilder.EndSection();

			MenuBuilder.BeginSection(TEXT("BoneColors"), LOCTEXT("BoneColorsSectionName", "Bone Colors"));
			{
				MenuBuilder.AddMenuEntry(FDataflowEditorCommands::Get().ShowBoneColors);
			}
			MenuBuilder.EndSection();
		}
	}

	void ExtendMenu(FMenuBuilder& MenuBuilder)
	{
		MenuBuilder.AddMenuEntry(FDataflowEditorCommands::Get().ToggleBonesVisibility);
		MenuBuilder.AddSubMenu(
			LOCTEXT("BoneDrawingSubMenu", "Bone Drawing"),
			LOCTEXT("BoneDrawingSubMenuToolTip", "Choose which bones are drawn, and how"),
			FNewMenuDelegate::CreateStatic(&Private::MakeBoneDrawingMenu));
	}

	void BindCommands(FUICommandList& CommandList)
	{
		const FDataflowEditorCommandsImpl& Commands = FDataflowEditorCommands::Get();
		constexpr bool bSaveConfig = true;

		CommandList.MapAction(
			Commands.ToggleBonesVisibility,
			FExecuteAction::CreateLambda([]()
			{
				Private::EditSettings(bSaveConfig, [](FDataflowBoneDrawSettings& Settings)
				{
					Settings.BoneDrawMode = (Settings.BoneDrawMode == EBoneDrawMode::None) ? EBoneDrawMode::All : EBoneDrawMode::None;
				});
			}),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([]()
			{
				return Private::GetSettings().BoneDrawMode != EBoneDrawMode::None;
			}));
		
		auto MapCommand = [&CommandList](const TSharedPtr<const FUICommandInfo> Command, EBoneDrawMode::Type BoneDrawMode)
		{
			CommandList.MapAction(
				Command,
				FExecuteAction::CreateLambda([BoneDrawMode]()
				{
					Private::EditSettings(bSaveConfig, [BoneDrawMode](FDataflowBoneDrawSettings& Settings)
					{
						Settings.BoneDrawMode = BoneDrawMode;
					});
				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([BoneDrawMode]()
				{
					return Private::GetSettings().BoneDrawMode == static_cast<uint32>(BoneDrawMode);
				}));
		};
		
		MapCommand(Commands.ShowBoneDrawAll, EBoneDrawMode::All);
		MapCommand(Commands.ShowBoneDrawSelected, EBoneDrawMode::Selected);
		MapCommand(Commands.ShowBoneDrawSelectedAndParents, EBoneDrawMode::SelectedAndParents);
		MapCommand(Commands.ShowBoneDrawSelectedAndChildren, EBoneDrawMode::SelectedAndChildren);
		MapCommand(Commands.ShowBoneDrawSelectedAndParentsAndChildren, EBoneDrawMode::SelectedAndParentsAndChildren);
		MapCommand(Commands.ShowBoneDrawNone, EBoneDrawMode::None);
		
		CommandList.MapAction(
			Commands.ShowBoneColors,
			FExecuteAction::CreateLambda([]()
			{
				Private::EditSettings(bSaveConfig, [](FDataflowBoneDrawSettings& Settings)
				{
					Settings.bUseMultiColor = !Settings.bUseMultiColor;
				});
			}),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([]()
			{
				return Private::GetSettings().bUseMultiColor;
			}));
	}
}

#undef LOCTEXT_NAMESPACE

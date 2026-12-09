// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Camera/CharacterCameraToolMenu.h"

// Core
#include "Math/UnrealMathUtility.h"

// CoreUObject
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

// SlateCore
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"

// Slate
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"

// ToolMenus
#include "ToolMenus.h"
#include "Framework/Commands/UIAction.h"

// CharacterEditTools
#include "Tools/Camera/CharacterCameraConfig.h"

// CharacterEditToolsEditor
#include "Camera/CharacterCameraTool.h"

#define LOCTEXT_NAMESPACE "CharacterCameraToolMenu"

namespace UE::CharacterEdit::CameraMenu
{
	constexpr float MinFieldOfView = 5.0f;
	constexpr float MaxFieldOfView = 170.0f;
	constexpr float MinFocalLength = 1.0f;
	constexpr float MaxFocalLength = 1000.0f;
	constexpr float MinNearClip = 0.001f;
	constexpr float MaxNearClip = 100.0f;
	constexpr float MinFarClip = 0.01f;
	constexpr float MaxFarClip = 100000.0f;

	/** Hard-coded focal-length presets (mm) surfaced as "Lens Presets" (mirrors the reference). */
	constexpr float LensPresetsFocalLengthMM[] = { 35.0f, 50.0f, 100.0f };

	// Field-of-view <-> focal-length conversion (mirrors the reference). Default sensor width from
	// UCineCameraSettings (Super 35mm - Academy).
	constexpr float DefaultSensorWidth = 24.89f;

	float FOVToFocalLength(float FOVDegrees)
	{
		const float ClampedFOV = FMath::Clamp(FOVDegrees, UE_SMALL_NUMBER, 179.0f);
		const float TanHalfFOV = FMath::Tan(FMath::DegreesToRadians(ClampedFOV / 2.0f));
		return (DefaultSensorWidth / 2.0f) / FMath::Max(TanHalfFOV, UE_SMALL_NUMBER);
	}

	float FocalLengthToFOV(float FocalLength)
	{
		return FocalLength > UE_SMALL_NUMBER
			? FMath::RadiansToDegrees(2.0f * FMath::Atan(DefaultSensorWidth / (2.0f * FocalLength)))
			: 0.0f;
	}

	using FWeakTool = TWeakObjectPtr<UCharacterCameraTool>;

	/** Wraps a control in the right-aligned bordered box used by the reference view rows. */
	TSharedRef<SWidget> MakeMenuControlBox(const TSharedRef<SWidget>& InControl)
	{
		return
			SNew(SBox)
			.HAlign(HAlign_Right)
			[
				SNew(SBox)
				.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
				.WidthOverride(100.0f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::Get().GetBrush("Menu.WidgetBorder"))
					.Padding(FMargin(1.0f))
					[
						InControl
					]
				]
			];
	}

	TSharedRef<SWidget> MakeFocalLengthWidget(FWeakTool InWeakTool)
	{
		return MakeMenuControlBox(
			SNew(SSpinBox<float>)
			.Style(&FAppStyle::Get(), "Menu.SpinBox")
			.Font(FAppStyle::GetFontStyle(TEXT("MenuItem.Font")))
			.ToolTipText(LOCTEXT("FocalLengthTooltip", "Focal length in mm. Changes the field of view."))
			.MinValue(MinFocalLength)
			.MaxValue(MaxFocalLength)
			.Value_Lambda([InWeakTool]()
			{
				const UCharacterCameraTool* Tool = InWeakTool.Get();
				return FOVToFocalLength(Tool ? Tool->GetFOV() : MaxFieldOfView);
			})
			.OnValueChanged_Lambda([InWeakTool](float InValue)
			{
				if (UCharacterCameraTool* Tool = InWeakTool.Get())
				{
					Tool->SetFOV(FocalLengthToFOV(InValue));
				}
			}));
	}

	TSharedRef<SWidget> MakeFieldOfViewWidget(FWeakTool InWeakTool)
	{
		return MakeMenuControlBox(
			SNew(SSpinBox<float>)
			.Style(&FAppStyle::Get(), "Menu.SpinBox")
			.Font(FAppStyle::GetFontStyle(TEXT("MenuItem.Font")))
			.ToolTipText(LOCTEXT("FieldOfViewTooltip", "Field of view of the viewport's camera, in degrees."))
			.MinValue(MinFieldOfView)
			.MaxValue(MaxFieldOfView)
			.Value_Lambda([InWeakTool]()
			{
				const UCharacterCameraTool* Tool = InWeakTool.Get();
				return Tool ? Tool->GetFOV() : MaxFieldOfView;
			})
			.OnValueChanged_Lambda([InWeakTool](float InValue)
			{
				if (UCharacterCameraTool* Tool = InWeakTool.Get())
				{
					Tool->SetFOV(InValue);
				}
			}));
	}

	TSharedRef<SWidget> MakeNearPlaneWidget(FWeakTool InWeakTool)
	{
		return MakeMenuControlBox(
			SNew(SSpinBox<float>)
			.Style(&FAppStyle::Get(), "Menu.SpinBox")
			.Font(FAppStyle::GetFontStyle(TEXT("MenuItem.Font")))
			.ToolTipText(LOCTEXT("NearViewPlaneTooltip", "Distance to use as the near view plane."))
			.MinValue(MinNearClip)
			.MaxValue(MaxNearClip)
			.Value_Lambda([InWeakTool]()
			{
				const UCharacterCameraTool* Tool = InWeakTool.Get();
				return Tool ? Tool->GetNearClipPlane() : MinNearClip;
			})
			.OnValueChanged_Lambda([InWeakTool](float InValue)
			{
				if (UCharacterCameraTool* Tool = InWeakTool.Get())
				{
					Tool->SetNearClipPlane(InValue);
				}
			}));
	}

	TSharedRef<SWidget> MakeFarPlaneWidget(FWeakTool InWeakTool)
	{
		return MakeMenuControlBox(
			SNew(SSpinBox<float>)
			.Style(&FAppStyle::Get(), "Menu.SpinBox")
			.Font(FAppStyle::GetFontStyle(TEXT("MenuItem.Font")))
			.ToolTipText(LOCTEXT("FarViewPlaneTooltip", "Distance to use as the far view plane."))
			.MinValue(MinFarClip)
			.MaxValue(MaxFarClip)
			.SliderExponent(3.0f)
			// The maximum reads/writes as "Infinity" (stored as 0 = no far clip).
			.OnGetDisplayValue_Lambda([](float InValue) -> TOptional<FText>
			{
				return InValue >= MaxFarClip ? TOptional<FText>(LOCTEXT("Infinity", "Infinity")) : TOptional<FText>();
			})
			.Value_Lambda([InWeakTool]()
			{
				const UCharacterCameraTool* Tool = InWeakTool.Get();
				const float Override = Tool ? Tool->GetFarClipPlaneOverride() : 0.0f;
				return Override > 0.0f ? Override : MaxFarClip;
			})
			.OnValueChanged_Lambda([InWeakTool](float InValue)
			{
				if (UCharacterCameraTool* Tool = InWeakTool.Get())
				{
					Tool->SetFarClipPlane(InValue >= MaxFarClip ? 0.0f : InValue);
				}
			}));
	}

	TSharedRef<SWidget> MakeLensPresetsWidget(FWeakTool InWeakTool)
	{
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);

		for (const float PresetFocalLengthMM : LensPresetsFocalLengthMM)
		{
			const FText Label = FText::Format(LOCTEXT("LensPresetLabel", "{0}mm"), FText::AsNumber(static_cast<int32>(PresetFocalLengthMM)));

			Row->AddSlot()
				.FillWidth(1.0f)
				.Padding(2.0f, 0.0f)
				[
					SNew(SButton)
					.HAlign(HAlign_Center)
					.ContentPadding(FMargin(8.0f, 2.0f))
					.ToolTipText(FText::Format(LOCTEXT("LensPresetTooltip", "Set focal length to {0}mm."), FText::AsNumber(static_cast<int32>(PresetFocalLengthMM))))
					.OnClicked_Lambda([InWeakTool, PresetFocalLengthMM]()
					{
						if (UCharacterCameraTool* Tool = InWeakTool.Get())
						{
							Tool->SetFOV(FocalLengthToFOV(PresetFocalLengthMM));
						}
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.TextStyle(FAppStyle::Get(), "SmallButtonText")
						.Text(Label)
					]
				];
		}

		return SNew(SBox).Padding(FMargin(8.0f, 2.0f))[ Row ];
	}

	TSharedRef<SWidget> MakeResetWidget(FWeakTool InWeakTool)
	{
		return
			SNew(SBox)
			.Padding(FMargin(32.0f, 2.0f, 12.0f, 4.0f))
			[
				SNew(SButton)
				.HAlign(HAlign_Center)
				.ContentPadding(FMargin(4.0f, 2.0f))
				.Text(LOCTEXT("ResetCameraDefaultsLabel", "Reset Camera Defaults"))
				.ToolTipText(LOCTEXT("ResetCameraDefaultsTooltip", "Reset field of view and near/far view planes to their defaults."))
				.OnClicked_Lambda([InWeakTool]()
				{
					if (UCharacterCameraTool* Tool = InWeakTool.Get())
					{
						Tool->ResetCameraDefaults();
					}
					return FReply::Handled();
				})
			];
	}
}

void FCharacterCameraToolMenu::PopulateMenu(UToolMenu* InMenu, UCharacterCameraTool* InTool)
{
	using namespace UE::CharacterEdit::CameraMenu;

	if (!InMenu || !InTool)
	{
		return;
	}

	const FWeakTool WeakTool(InTool);

	// Framing — a vertical radio list (native menu entries stack vertically).
	if (const UCharacterCameraConfig* Config = InTool->GetConfig())
	{
		FToolMenuSection& Section = InMenu->FindOrAddSection("Framing", LOCTEXT("FramingSection", "Framing"));

		// Auto Frame (only for hosts that opt in): reframe on the frame the host requests, e.g. per active tool.
		if (InTool->IsAutoFrameAvailable())
		{
			FUIAction Action;
			Action.ExecuteAction = FExecuteAction::CreateLambda([WeakTool]()
			{
				if (UCharacterCameraTool* Tool = WeakTool.Get())
				{
					Tool->SetAutoFrameEnabled(!Tool->IsAutoFrameEnabled());
				}
			});
			Action.GetActionCheckState = FGetActionCheckState::CreateLambda([WeakTool]()
			{
				const UCharacterCameraTool* Tool = WeakTool.Get();
				const bool bEnabled = Tool && Tool->IsAutoFrameEnabled();
				return bEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			});

			Section.AddMenuEntry(
				"AutoFrame",
				LOCTEXT("AutoFrameLabel", "Follow Tool Focus"),
				LOCTEXT("AutoFrameTooltip", "When you switch tools, move the camera to the part of the character the tool edits. Turn off to keep the camera where you put it."),
				FSlateIcon(),
				Action,
				EUserInterfaceActionType::ToggleButton);

			Section.AddSeparator("AutoFrameSeparator");
		}

		for (const FCharacterCameraFrame& Frame : Config->Frames)
		{
			const FName FrameName = Frame.Name;

			FUIAction Action;
			Action.ExecuteAction = FExecuteAction::CreateLambda([WeakTool, FrameName]()
			{
				if (UCharacterCameraTool* Tool = WeakTool.Get())
				{
					Tool->FocusOnFrame(FrameName);
				}
			});
			Action.GetActionCheckState = FGetActionCheckState::CreateLambda([WeakTool, FrameName]()
			{
				const UCharacterCameraTool* Tool = WeakTool.Get();
				const bool bActive = Tool && Tool->GetActiveFrameName() == FrameName;
				return bActive ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			});

			Section.AddMenuEntry(
				FrameName,
				Frame.DisplayName.IsEmpty() ? FText::FromName(FrameName) : Frame.DisplayName,
				FText::GetEmpty(),
				FSlateIcon(),
				Action,
				EUserInterfaceActionType::RadioButton);
		}
	}

	// Lens Presets — a row of field-of-view preset buttons.
	{
		FToolMenuSection& Section = InMenu->FindOrAddSection("LensPresets", LOCTEXT("LensPresetsSection", "Lens Presets"));
		Section.AddEntry(FToolMenuEntry::InitWidget("LensPresets", MakeLensPresetsWidget(WeakTool), FText::GetEmpty()));
	}

	// View — labelled rows hosting the numeric controls, plus reset.
	{
		FToolMenuSection& Section = InMenu->FindOrAddSection("View", LOCTEXT("ViewSection", "View"));

		FToolMenuEntry FocalLength = FToolMenuEntry::InitWidget("CameraFocalLength", MakeFocalLengthWidget(WeakTool), LOCTEXT("FocalLengthLabel", "Focal Length (mm)"), /*bNoIndent*/ false);
		FocalLength.Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "ViewportToolbar.FieldOfView");
		Section.AddEntry(FocalLength);

		FToolMenuEntry FieldOfView = FToolMenuEntry::InitWidget("CameraFOV", MakeFieldOfViewWidget(WeakTool), LOCTEXT("FieldOfViewLabel", "Field of View"), /*bNoIndent*/ false);
		FieldOfView.Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "ViewportToolbar.FieldOfView");
		Section.AddEntry(FieldOfView);

		FToolMenuEntry NearPlane = FToolMenuEntry::InitWidget("CameraNearViewPlane", MakeNearPlaneWidget(WeakTool), LOCTEXT("NearViewPlaneLabel", "Near View Plane"), /*bNoIndent*/ false);
		NearPlane.Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "ViewportToolbar.NearViewPlane");
		Section.AddEntry(NearPlane);

		FToolMenuEntry FarPlane = FToolMenuEntry::InitWidget("CameraFarViewPlane", MakeFarPlaneWidget(WeakTool), LOCTEXT("FarViewPlaneLabel", "Far View Plane"), /*bNoIndent*/ false);
		FarPlane.Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "ViewportToolbar.FarViewPlane");
		Section.AddEntry(FarPlane);

		Section.AddEntry(FToolMenuEntry::InitWidget("ResetCameraDefaults", MakeResetWidget(WeakTool), FText::GetEmpty(), /*bNoIndent*/ true));
	}

	// Speed — distance-scaled camera speed toggle.
	{
		FToolMenuSection& Section = InMenu->FindOrAddSection("Speed", LOCTEXT("SpeedSection", "Speed"));

		FUIAction Action;
		Action.ExecuteAction = FExecuteAction::CreateLambda([WeakTool]()
		{
			if (UCharacterCameraTool* Tool = WeakTool.Get())
			{
				Tool->SetUseDistanceScaledCameraSpeed(!Tool->IsUsingDistanceScaledCameraSpeed());
			}
		});
		Action.GetActionCheckState = FGetActionCheckState::CreateLambda([WeakTool]()
		{
			const UCharacterCameraTool* Tool = WeakTool.Get();
			const bool bEnabled = Tool && Tool->IsUsingDistanceScaledCameraSpeed();
			return bEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		});

		Section.AddMenuEntry(
			"DistanceScaledCameraSpeed",
			LOCTEXT("DistanceScaledSpeedLabel", "Distance-Scaled Camera Speed"),
			LOCTEXT("DistanceScaledSpeedTooltip", "Scale camera movement speed by distance to the look-at point."),
			FSlateIcon(),
			Action,
			EUserInterfaceActionType::ToggleButton);
	}
}

#undef LOCTEXT_NAMESPACE

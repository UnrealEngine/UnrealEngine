// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Customization/CharacterMaterialEditColorCustomization.h"

// Core
#include "Math/Color.h"

// InputCore
#include "InputCoreTypes.h"

// SlateCore
#include "Input/Events.h"
#include "Input/Reply.h"

// Slate
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Colors/SColorPicker.h"
#include "Widgets/Layout/SBox.h"

// PropertyEditor
#include "DetailWidgetRow.h"
#include "IDetailsView.h"
#include "PropertyEditorDelegates.h"
#include "PropertyHandle.h"

#define LOCTEXT_NAMESPACE "CharacterMaterialEditColorCustomization"

void FCharacterMaterialEditColorCustomization::Register(const TSharedPtr<IDetailsView>& InDetailsView)
{
	if (!InDetailsView.IsValid())
	{
		return;
	}

	// The customization owns the struct type it targets (FLinearColor), so callers do not name it.
	InDetailsView->RegisterInstancedCustomPropertyTypeLayout(
		TBaseStructure<FLinearColor>::Get()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCharacterMaterialEditColorCustomization::MakeInstance));
}

TSharedRef<IPropertyTypeCustomization> FCharacterMaterialEditColorCustomization::MakeInstance()
{
	return MakeShared<FCharacterMaterialEditColorCustomization>();
}

void FCharacterMaterialEditColorCustomization::MakeHeaderRow(TSharedRef<IPropertyHandle>& InStructPropertyHandle, FDetailWidgetRow& Row)
{
	// Mirrors FColorStructCustomization's color block, but routes the click to our own picker (below) so the
	// edit commits per mouse-release. The R/G/B/A child rows and reset-to-default come from the base class
	// (we don't override CustomizeChildren / reset). bIgnoreAlpha / OnGetColorForColorBlock are base members.
	Row.NameContent()
	[
		InStructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.MinDesiredWidth(125.0f)
	[
		SNew(SBox)
		.Padding(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
		.VAlign(VAlign_Center)
		[
			SNew(SColorBlock)
			.Color(this, &FCharacterMaterialEditColorCustomization::OnGetColorForColorBlock)
			.ShowBackgroundForAlpha(true)
			.AlphaDisplayMode(bIgnoreAlpha ? EColorBlockAlphaDisplayMode::Ignore : EColorBlockAlphaDisplayMode::Separate)
			.OnMouseButtonDown(this, &FCharacterMaterialEditColorCustomization::OnColorBlockMouseButtonDown)
			.Size(FVector2D(70.0f, 20.0f))
			.CornerRadius(FVector4(4.0f, 4.0f, 4.0f, 4.0f))
		]
	];

	// Reset-to-default needs no override here: the host tool seeds its property set CDO with a
	// default-constructed State of the edited type, so the engine's standard archetype-based reset works for
	// this row, the R/G/B/A children, and the parent struct rows alike.
}

FReply FCharacterMaterialEditColorCustomization::OnColorBlockMouseButtonDown(const FGeometry& /*MyGeometry*/, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	if (!StructPropertyHandle.IsValid())
	{
		return FReply::Unhandled();
	}

	FLinearColor InitialColor = FLinearColor::White;
	GetColorAsLinear(InitialColor);

	// The picker outlives this customization (it lives in its own window), so its callbacks must not depend on
	// `this`. Capture the property handle weakly plus shared drag-state by value. The bool/color are shared
	// (not copied) so PickBegin/Commit/PickEnd all mutate the same drag flag and last color.
	const TWeakPtr<IPropertyHandle> WeakHandle = StructPropertyHandle;
	const TSharedRef<bool> bDragging = MakeShared<bool>(false);
	const TSharedRef<FLinearColor> LastColor = MakeShared<FLinearColor>(InitialColor);

	// Writes the color through the property handle. Interactive writes preview only (the tool's PreviewState,
	// no commit, no transaction); a finished write commits as its own undo transaction (the tool's Commit).
	auto WriteColor = [WeakHandle](FLinearColor InColor, bool bInteractive)
	{
		if (TSharedPtr<IPropertyHandle> Handle = WeakHandle.Pin())
		{
			const EPropertyValueSetFlags::Type Flags = bInteractive
				? (EPropertyValueSetFlags::InteractiveChange | EPropertyValueSetFlags::NotTransactable)
				: EPropertyValueSetFlags::DefaultFlags;
			Handle->SetValueFromFormattedString(InColor.ToString(), Flags);
		}
	};

	FColorPickerArgs PickerArgs;
	PickerArgs.bUseAlpha = !bIgnoreAlpha;
	PickerArgs.bOnlyRefreshOnMouseUp = false;
	PickerArgs.bOnlyRefreshOnOk = false;
	PickerArgs.InitialColor = InitialColor;
	// Deliberately NO GEditor->BeginTransaction (unlike FColorStructCustomization::CreateColorPicker): with no
	// window-lifetime transaction held open, each finished write below finalizes its own transaction -> one
	// undo step per mouse-release.
	PickerArgs.OnColorCommitted = FOnLinearColorValueChanged::CreateLambda(
		[WriteColor, bDragging, LastColor](FLinearColor NewColor)
		{
			*LastColor = NewColor;
			// Mid-drag: preview only. Edits outside an interactive drag (typed value / single click) commit now.
			WriteColor(NewColor, *bDragging);
		});
	PickerArgs.OnInteractivePickBegin = FSimpleDelegate::CreateLambda([bDragging]() { *bDragging = true; });
	PickerArgs.OnInteractivePickEnd = FSimpleDelegate::CreateLambda(
		[WriteColor, bDragging, LastColor]()
		{
			*bDragging = false;
			// Commit the whole drag as a single finished edit -> one undo transaction per release. A duplicate
			// trailing OnColorCommitted is harmless: the tool's Commit() early-outs when WorkingState == State.
			WriteColor(*LastColor, /*bInteractive*/ false);
		});

	OpenColorPicker(PickerArgs);

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE

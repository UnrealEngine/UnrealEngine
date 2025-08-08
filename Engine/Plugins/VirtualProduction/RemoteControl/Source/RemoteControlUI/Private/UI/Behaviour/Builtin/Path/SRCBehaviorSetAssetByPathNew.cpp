// Copyright Epic Games, Inc. All Rights Reserved.

#include "SRCBehaviorSetAssetByPathNew.h"

#include "Behaviour/Builtin/Path/RCSetAssetByPathBehaviorNew.h"
#include "IDetailTreeNode.h"
#include "RemoteControlPreset.h"
#include "SlateOptMacros.h"
#include "SPositiveActionButton.h"
#include "Styling/StyleColors.h"
#include "UI/Behaviour/Builtin/Path/RCBehaviorSetAssetByPathModelNew.h"
#include "UI/RemoteControlPanelStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SRCBehaviorSetAssetByPathNew"

class SPositiveActionButton;

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void SRCBehaviorSetAssetByPathNew::Construct(const FArguments& InArgs, TSharedRef<FRCSetAssetByPathBehaviorModelNew> InBehaviourItem)
{
	SetAssetByPathWeakPtr = InBehaviourItem;
	PathBehaviour = Cast<URCSetAssetByPathBehaviorNew>(InBehaviourItem->GetBehaviour());
	if (!PathBehaviour.IsValid())
	{
		ChildSlot
		[
			SNullWidget::NullWidget
		];
		return;
	}

	const TSharedRef<SHorizontalBox> InternalExternalSwitchWidget = SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		.Padding(FMargin(3.0f, 0.0f))
		.FillWidth(1.0f)
		.AutoWidth()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("AffectsTexturesOnly", "For Texture Sources:"))
		]

		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		.Padding(FMargin(3.0f,0.0f))
		.FillWidth(1.0f)
		.AutoWidth()
		[
			SNew(SButton)
			.Text(FText::FromString(FString("Internal")))
			.ButtonColorAndOpacity(this, &SRCBehaviorSetAssetByPathNew::GetInternalWidgetColor)
			.OnPressed(this, &SRCBehaviorSetAssetByPathNew::OnInternalExternalSwitchWidgetPressed, true)
		]
	
		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		.Padding(FMargin(3.0f,0.0f))
		.FillWidth(1.0f)
		.AutoWidth()
		[
			SNew(SButton)
			.Text(FText::FromString(FString("External")))
			.ButtonColorAndOpacity(this, &SRCBehaviorSetAssetByPathNew::GetExternalWidgetColor)
			.OnPressed(this, &SRCBehaviorSetAssetByPathNew::OnInternalExternalSwitchWidgetPressed, false)
		];
	
	ChildSlot
	.Padding(8.f, 4.f)
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		[
			InternalExternalSwitchWidget
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			InBehaviourItem->GetPropertyWidget()
		]
	];
}

void SRCBehaviorSetAssetByPathNew::OnInternalExternalSwitchWidgetPressed(bool bInIsInternal) const
{
	if (!PathBehaviour.IsValid())
	{
		return;
	}

	PathBehaviour->bInternal = bInIsInternal;

	if (const TSharedPtr<const FRCSetAssetByPathBehaviorModelNew>& SetAssetPath = SetAssetByPathWeakPtr.Pin())
	{
		SetAssetPath->RefreshPreview();
	}
}

FSlateColor SRCBehaviorSetAssetByPathNew::GetExternalWidgetColor() const
{
	if (!PathBehaviour.IsValid())
	{
		return FAppStyle::Get().GetSlateColor("Colors.AccentRed");
	}

	return PathBehaviour->bInternal 
		? FAppStyle::Get().GetSlateColor("Colors.AccentWhite") 
		: FAppStyle::Get().GetSlateColor("Colors.Highlight");
}

FSlateColor SRCBehaviorSetAssetByPathNew::GetInternalWidgetColor() const
{
	if (!PathBehaviour.IsValid())
	{
		return FAppStyle::Get().GetSlateColor("Colors.AccentRed");
	}

	return PathBehaviour->bInternal 
		? FAppStyle::Get().GetSlateColor("Colors.Highlight") 
		: FAppStyle::Get().GetSlateColor("Colors.AccentWhite");
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

#undef LOCTEXT_NAMESPACE

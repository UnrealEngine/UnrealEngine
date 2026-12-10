// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowRendering/DataflowRenderSettingsRootCustomization.h"

#include "DataflowRendering/DataflowRenderableTypeSettings.h"
#include "IDetailsView.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Styling/StarshipCoreStyle.h"
#include "Styling/StyleColors.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SExpanderArrow.h"

#define LOCTEXT_NAMESPACE "DataflowRenderSettingsRootCustomization"

namespace UE::Dataflow
{
	namespace Private
	{
		/** Tall enough to clear the step up from the category font without crowding the cards below. */
		static constexpr float HeaderHeight = 24.0f;

		static constexpr float AccentBarWidth = 6.0f;
	}

	FDataflowRenderSettingsRootCustomization::FDataflowRenderSettingsRootCustomization(const TSharedRef<IDetailsView>& InDetailsView, FSimpleDelegate InOnSettingsChanged)
		: DetailsView(InDetailsView)
		, OnSettingsChanged(MoveTemp(InOnSettingsChanged))
	{
	}

	TSharedPtr<SWidget> FDataflowRenderSettingsRootCustomization::CustomizeObjectHeader(const FDetailsObjectSet& InRootObjectSet, const TSharedPtr<ITableRow>& InTableRow)
	{
		const UClass* SettingsClass = InRootObjectSet.CommonBaseClass;

		const TSharedRef<SHorizontalBox> Header = SNew(SHorizontalBox);

		Header->AddSlot()
			.AutoWidth()
			.Padding(0.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(SBox)
				.WidthOverride(Private::AccentBarWidth)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("WhiteBrush"))
					.ColorAndOpacity(TAttribute<FSlateColor>::CreateSP(this, &FDataflowRenderSettingsRootCustomization::GetAccentColor, SettingsClass))
				]
			];

		// Owning the whole row costs us the arrow the table would otherwise draw, so put it back.
		// The row is not always hosted in a table view, hence the null check.
		if (InTableRow)
		{
			Header->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SExpanderArrow, InTableRow)
				];
		}

		if (FindVisibilityProperty(SettingsClass))
		{
			Header->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ContentPadding(0.0f)
					.ToolTipText(LOCTEXT("ToggleVisibilityToolTip", "Show or hide what this renders in the construction view"))
					.OnClicked(FOnClicked::CreateSP(this, &FDataflowRenderSettingsRootCustomization::OnToggleVisibilityClicked, SettingsClass))
					[
						SNew(SImage)
						.ColorAndOpacity(FSlateColor::UseForeground())
						.Image(TAttribute<const FSlateBrush*>::CreateSP(this, &FDataflowRenderSettingsRootCustomization::GetVisibilityBrush, SettingsClass))
					]
				];
		}

		Header->AddSlot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(UDataflowRenderableTypeSettings::GetSettingsDisplayName(SettingsClass))
				.TextStyle(FAppStyle::Get(), "DetailsView.CategoryTextStyle")
				// Categories below this row use SmallBold, so step up a size to outrank them.
				.Font(FStyleFonts::Get().NormalBold)
				.TransformPolicy(ETextTransformPolicy::ToUpper)
			];

		return SNew(SBox)
			.HeightOverride(Private::HeaderHeight)
			.Padding(FMargin(2.0f, 0.0f, 4.0f, 0.0f))
			[
				Header
			];
	}

	bool FDataflowRenderSettingsRootCustomization::ShouldDisplayHeader(const FDetailsObjectSet& InRootObjectSet) const
	{
		// Render settings always get a header, even when they are the only block on show: it names
		// what is being rendered, and it is where the visibility toggle lives. The same view hosts
		// the active tool's properties, which are left as they were.
		const UClass* CommonBaseClass = InRootObjectSet.CommonBaseClass;
		return CommonBaseClass && CommonBaseClass->IsChildOf<UDataflowRenderableTypeSettings>();
	}

	bool FDataflowRenderSettingsRootCustomization::AreObjectsVisible(const FDetailsObjectSet& InRootObjectSet) const
	{
		// The header's toggle drives what the scene renders, never whether the panel lists it -
		// hiding the rows would take away the only way back.
		return true;
	}

	IDetailRootObjectCustomization::EExpansionArrowUsage FDataflowRenderSettingsRootCustomization::GetExpansionArrowUsage() const
	{
		// Default has the table wrap our widget in a slot with 16px of bottom padding while centring
		// its own arrow over the whole row, which leaves the title floating above its own arrow.
		// Custom hands us the bare row so the two line up and the band can set its own height.
		return EExpansionArrowUsage::Custom;
	}

	/*static*/ FBoolProperty* FDataflowRenderSettingsRootCustomization::FindVisibilityProperty(const UClass* SettingsClass)
	{
		const FName PropertyName = UDataflowRenderableTypeSettings::GetVisibilityPropertyName(SettingsClass);
		if (PropertyName.IsNone())
		{
			return nullptr;
		}

		return FindFProperty<FBoolProperty>(SettingsClass, PropertyName);
	}

	UDataflowRenderableTypeSettings* FDataflowRenderSettingsRootCustomization::FindSettingsObject(const UClass* SettingsClass) const
	{
		const TSharedPtr<IDetailsView> DetailsViewPtr = DetailsView.Pin();
		if (!DetailsViewPtr || !SettingsClass)
		{
			return nullptr;
		}

		for (const TWeakObjectPtr<UObject>& SelectedObject : DetailsViewPtr->GetSelectedObjects())
		{
			UObject* Object = SelectedObject.Get();
			if (Object && Object->GetClass() == SettingsClass)
			{
				return Cast<UDataflowRenderableTypeSettings>(Object);
			}
		}

		return nullptr;
	}

	FSlateColor FDataflowRenderSettingsRootCustomization::GetAccentColor(const UClass* SettingsClass) const
	{
		if (const UDataflowRenderableTypeSettings* Settings = FindSettingsObject(SettingsClass))
		{
			return Settings->GetAccentColor();
		}

		return FStyleColors::AccentGray;
	}

	const FSlateBrush* FDataflowRenderSettingsRootCustomization::GetVisibilityBrush(const UClass* SettingsClass) const
	{
		bool bVisible = true;
		if (const FBoolProperty* VisibilityProperty = FindVisibilityProperty(SettingsClass))
		{
			if (const UDataflowRenderableTypeSettings* Settings = FindSettingsObject(SettingsClass))
			{
				bVisible = VisibilityProperty->GetPropertyValue_InContainer(Settings);
			}
		}

		return FAppStyle::Get().GetBrush(bVisible ? "Icons.Visible" : "Icons.Hidden");
	}

	FReply FDataflowRenderSettingsRootCustomization::OnToggleVisibilityClicked(const UClass* SettingsClass)
	{
		FBoolProperty* VisibilityProperty = FindVisibilityProperty(SettingsClass);
		UDataflowRenderableTypeSettings* Settings = FindSettingsObject(SettingsClass);
		if (!VisibilityProperty || !Settings)
		{
			return FReply::Handled();
		}

		void* ValueAddress = VisibilityProperty->ContainerPtrToValuePtr<void>(Settings);
		VisibilityProperty->SetPropertyValue(ValueAddress, !VisibilityProperty->GetPropertyValue(ValueAddress));

		// Settings objects are transient, so there is nothing to transact; the edit still has to
		// go through PostEditChangeProperty because some of them derive other state from it.
		FPropertyChangedEvent PropertyChangedEvent(VisibilityProperty, EPropertyChangeType::ValueSet);
		Settings->PostEditChangeProperty(PropertyChangedEvent);

		// The details view only reports edits made through its own rows, so the scene would
		// otherwise keep rendering what the toggle just turned off.
		OnSettingsChanged.ExecuteIfBound();

		return FReply::Handled();
	}
}

#undef LOCTEXT_NAMESPACE

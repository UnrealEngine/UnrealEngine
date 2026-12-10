// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicAudioObjectRow.h"

#include "DetailLayoutBuilder.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Internationalization/Internationalization.h"
#include "Layout/Margin.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/StyleColors.h"
#include "SubsonicAudioHandleTypes.h"
#include "SubsonicEventCollection.h"
#include "SubsonicParameterStore.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicAudioObjectRow"


namespace UE::Subsonic::Editor
{
	void SSubsonicAudioObjectRow::Construct(const FArguments& InArgs, const USubsonicEventCollection& InCollection, const FAudioObject& InAudioObject)
	{
		IsSelectedAttribute = InArgs._IsSelected;
		OnSelect = InArgs._OnSelect;
		OnRename = InArgs._OnRename;
		Collection = &InCollection;
		AudioObject = InAudioObject;

		const FText TypeName = AudioHandleTypes::GetDisplayName(AudioObject.HandleType);
		FText UsesToolTip = FText::Format(LOCTEXT("UnusedToolTip", "No action of this collection uses this {0}."), TypeName);
		if (!AudioObject.EventNames.IsEmpty())
		{
			TArray<FText> EventTexts;
			for (const FName EventName : AudioObject.EventNames)
			{
				EventTexts.Add(FText::FromName(EventName));
			}
			UsesToolTip = FText::Format(LOCTEXT("UsesToolTipFormat", "Used in: {0}"), FText::Join(LOCTEXT("EventListSeparator", ", "), EventTexts));
		}

		const FText SourceText = AudioObject.Source == FAudioObject::ESource::Inherited
			? FText::Format(LOCTEXT("InheritedFromFormat", "Inherited from {0}"), AudioObject.SourceCollectionName)
			: FText::GetEmpty();

		FText NameToolTip = AudioObject.Description.IsEmpty()
			? FText::Format(LOCTEXT("AudioObjectToolTip", "{0} ({1})."), TypeName, SourceText.IsEmpty() ? LOCTEXT("AudioObjectToolTip_Local", "Local") : SourceText)
			: AudioObject.Description;
		if (!AudioObject.Tags.IsEmpty())
		{
			TArray<FText> TagTexts;
			for (const FName TagName : AudioObject.Tags)
			{
				TagTexts.Add(FText::FromName(TagName));
			}
			NameToolTip = FText::Format(LOCTEXT("NameToolTipWithTags", "{0}\n\nTags: {1}"), NameToolTip, FText::Join(LOCTEXT("TagSeparator", ", "), TagTexts));
		}

		const TWeakObjectPtr<const USubsonicEventCollection> WeakCollection = Collection;
		const FName OldName = AudioObject.Name;

		ChildSlot
		[
			// Clear until the row is selected, so the Details row's own color shows through, lighter while the pointer is
			// over it.
			SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("DetailsView.CategoryMiddle"))
			.BorderBackgroundColor_Lambda([this]()
			{
				return IsSelectedAttribute.Get(false) ? FStyleColors::Select : FStyleColors::Transparent;
			})
			.Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f))
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SAssignNew(NameText, SInlineEditableTextBlock)
					.Text(FText::FromName(AudioObject.Name))
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.ToolTipText(NameToolTip)
					// Bound but never true, so a click on the name goes on to the row, which selects it, and neither a click
					// nor a double-click edits the name.
					.IsSelected_Lambda([]()
					{
						return false;
					})
					.OnVerifyTextChanged_Lambda([WeakCollection, OldName](const FText& NewText, FText& OutError)
					{
						const USubsonicEventCollection* RenamedCollection = WeakCollection.Get();
						OutError = RenamedCollection ? AudioHandleTypes::GetRenameError(RenamedCollection->GetDefinition(), NewText.ToString(), OldName) : FText::GetEmpty();
						return OutError.IsEmpty();
					})
					.OnTextCommitted(this, &SSubsonicAudioObjectRow::OnNameCommitted)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SComboButton)
					.HasDownArrow(true)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ContentPadding(FMargin(0.0f, 0.0f, 2.0f, 0.0f))
					.ButtonContent()
					[
						SNullWidget::NullWidget
					]
					.OnGetMenuContent(this, &SSubsonicAudioObjectRow::BuildMenu)
					.OnMenuOpenChanged(this, &SSubsonicAudioObjectRow::OnMenuOpenChanged)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(6.0f, 0.0f, 0.0f, 0.0f)
				[
					AudioObject.Diagnostic.IsSet() ? MakeDiagnosticIcon(AudioObject.Diagnostic.GetValue()) : SNullWidget::NullWidget
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNullWidget::NullWidget
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(6.0f, 0.0f)
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text(FText::Format(LOCTEXT("UsedByFormat", "Used by {0} {0}|plural(one=action,other=actions)"), FText::AsNumber(AudioObject.NumActions)))
					.ToolTipText(UsesToolTip)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(6.0f, 0.0f)
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Visibility(SourceText.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
					.Text(SourceText)
				]
			]
		];
	}

	void SSubsonicAudioObjectRow::BeginRename()
	{
		if (!CanRename())
		{
			return;
		}

		// Not started at once: the menu that asks for it gives keyboard focus back to what held it before the menu opened,
		// which would end the edit as it starts.
		RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSPLambda(this, [this](double, float)
		{
			if (NameText.IsValid())
			{
				NameText->EnterEditingMode();
			}
			return EActiveTimerReturnType::Stop;
		}));
	}

	bool SSubsonicAudioObjectRow::CanRename() const
	{
		return AudioObject.Source == FAudioObject::ESource::Local;
	}

	FText SSubsonicAudioObjectRow::GetRenameToolTip() const
	{
		const FText TypeName = AudioHandleTypes::GetDisplayName(AudioObject.HandleType);
		return CanRename()
			? FText::Format(LOCTEXT("RenameMenuEntryToolTip", "Rename this {0}. Every action of this collection that uses it follows; other collections keep the old name."), TypeName)
			: FText::Format(LOCTEXT("RenameInheritedMenuEntryToolTip", "{1} declares this {0}, so it can only be renamed there."), TypeName, AudioObject.SourceCollectionName);
	}

	FReply SSubsonicAudioObjectRow::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		const FKey Button = MouseEvent.GetEffectingButton();
		if (Button != EKeys::LeftMouseButton && Button != EKeys::RightMouseButton)
		{
			return FReply::Unhandled();
		}

		OnSelect.ExecuteIfBound(AudioObject.Name);

		// A right-click goes on to the Details row, which opens the row's menu when the button comes up.
		return Button == EKeys::LeftMouseButton ? FReply::Handled() : FReply::Unhandled();
	}

	TSharedRef<SWidget> SSubsonicAudioObjectRow::BuildMenu()
	{
		constexpr bool bShouldCloseWindowAfterMenuSelection = true;
		FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, nullptr);
		MenuBuilder.AddMenuEntry(
			LOCTEXT("RenameMenuEntry", "Rename"),
			GetRenameToolTip(),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
			FUIAction(FExecuteAction::CreateSP(this, &SSubsonicAudioObjectRow::BeginRename), FCanExecuteAction::CreateSP(this, &SSubsonicAudioObjectRow::CanRename)));
		return MenuBuilder.MakeWidget();
	}

	void SSubsonicAudioObjectRow::OnMenuOpenChanged(bool bIsOpen)
	{
		// The drop-down takes its own click, which never reaches OnMouseButtonDown, so the Details panel shows the object
		// its menu acts on.
		if (bIsOpen)
		{
			OnSelect.ExecuteIfBound(AudioObject.Name);
		}
	}

	void SSubsonicAudioObjectRow::OnNameCommitted(const FText& NewText, ETextCommit::Type CommitType)
	{
		const FName NewName = AudioHandleTypes::ParseName(NewText.ToString());
		if (CommitType == ETextCommit::OnCleared || NewName.IsNone() || NewName.IsEqual(AudioObject.Name, ENameCase::CaseSensitive) || !AudioObject.HandleType)
		{
			return;
		}

		// Kept alive through the rename, which can rebuild the Details view and this row with it.
		const TSharedRef<SSubsonicAudioObjectRow> KeepAlive = SharedThis(this);
		const bool bWasSelected = IsSelectedAttribute.Get(false);
		OnRename.ExecuteIfBound(*AudioObject.HandleType, AudioObject.Name, NewName);

		// The selection follows a rename that took.
		const USubsonicEventCollection* RenamedCollection = Collection.Get();
		const FSubsonicParameterStore* SourceStore = nullptr;
		if (bWasSelected && RenamedCollection && RenamedCollection->GetDefinition().FindEffectiveCollectionParameterDesc(NewName, SourceStore))
		{
			OnSelect.ExecuteIfBound(NewName);
		}
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE

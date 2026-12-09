// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/VerseAccessPreviewWidgets.h"

#include "AccessSpecifier/VerseAccessPreview.h"
#include "DataStorage/Features.h"
#include "DetailWidgetRow.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/SlateDelegates.h"
#include "IDetailPropertyRow.h"
#include "IDetailsView.h"
#include "IPropertyTypeCustomization.h"
#include "IStructureDetailsView.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "TedsVersePathRegistry.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SVersePathBuilderWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VerseAccessPreviewWidgets"

namespace UE::EntityPrefabEditor::AccessPreviewWidgets::Private
{
	// The widgets are made for a live scope row, so an error only means it went away; show Default then
	FVerseAccessPreviewColumn GetAccessPreviewOrDefault(UE::Editor::DataStorage::ICoreProvider& Storage, FTedsRowHandle ScopeRow)
	{
		const TValueOrError<FVerseAccessPreviewColumn, UE::UnifiedError::FError> AccessPreview =
			UE::EntityEditor::AccessSpecifier::GetAccessPreview(Storage, ScopeRow);
		return AccessPreview.HasValue() ? AccessPreview.GetValue() : FVerseAccessPreviewColumn();
	}

	// Shows ScopedVerseRow as a normal details row, with a Verse path picker as its value
	class FScopedVersePathCustomization : public IPropertyTypeCustomization
	{
	public:
		FScopedVersePathCustomization(FOnGetContent InMakePicker, TAttribute<bool> InIsResetVisible, FSimpleDelegate InOnReset)
			: MakePicker(MoveTemp(InMakePicker))
			, IsResetVisible(MoveTemp(InIsResetVisible))
			, OnReset(MoveTemp(InOnReset))
		{
		}

		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow,
			IPropertyTypeCustomizationUtils& CustomizationUtils) override
		{
			HeaderRow
			.NameContent()
			[
				PropertyHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(250.f)
			[
				MakePicker.Execute()
			]
			// The picker doesn't write through PropertyHandle, so the default reset check wouldn't notice the paths it sets
			.OverrideResetToDefault(FResetToDefaultOverride::Create(IsResetVisible, OnReset));
		}

		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder,
			IPropertyTypeCustomizationUtils& CustomizationUtils) override
		{
		}

	private:
		FOnGetContent MakePicker;
		TAttribute<bool> IsResetVisible;
		FSimpleDelegate OnReset;
	};

	// Gives only ScopedVerseRow the picker, not every row handle in the settings
	class FScopedVersePathIdentifier : public IPropertyTypeIdentifier
	{
	public:
		virtual bool IsPropertyTypeCustomized(const IPropertyHandle& PropertyHandle) const override
		{
			const FProperty* Property = PropertyHandle.GetProperty();
			return Property != nullptr
				&& Property->GetOwnerStruct() == FVerseAccessPreviewColumn::StaticStruct()
				&& Property->GetFName() == GET_MEMBER_NAME_CHECKED(FVerseAccessPreviewColumn, ScopedVerseRow);
		}
	};
}

void SVerseAccessPreviewBanner::Construct(const FArguments& InArgs)
{
	AccessPreview = InArgs._AccessPreview;

	SetVisibility(MakeAttributeSP(this, &SVerseAccessPreviewBanner::GetBannerVisibility));

	const FSimpleDelegate OnOpenSettings = InArgs._OnOpenSettings;
	ChildSlot
	[
		// A panel with a warning outline, from the engine's rounded panel and warning outline brushes
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ExpandableArea.Border"))
		.Padding(0.f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("RoundedWarning"))
			.HAlign(HAlign_Center)
			.Padding(FMargin(8.f, 5.f))
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(0.f, 0.f, 6.f, 0.f))
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.WarningWithColor"))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(this, &SVerseAccessPreviewBanner::GetBannerText)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(6.f, 0.f, 0.f, 0.f))
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("OpenSettingsToolTip", "Open the Preview Access settings."))
					.OnClicked_Lambda([OnOpenSettings]() -> FReply
					{
						OnOpenSettings.ExecuteIfBound();
						return FReply::Handled();
					})
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.OpenInExternalEditor"))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
			]
		]
	];
}

EVisibility SVerseAccessPreviewBanner::GetBannerVisibility() const
{
	// Shown in Scoped mode before a path is chosen too, so the bar says what's missing
	return AccessPreview.Get().Mode != EVerseAccessPreviewMode::None ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SVerseAccessPreviewBanner::GetBannerText() const
{
	const FVerseAccessPreviewColumn Preview = AccessPreview.Get();
	switch (Preview.Mode)
	{
	case EVerseAccessPreviewMode::None:
	{
		return FText::GetEmpty();
	}
	case EVerseAccessPreviewMode::Public:
	{
		return LOCTEXT("PreviewingPublic", "Previewing Access Specifiers (Public)");
	}
	case EVerseAccessPreviewMode::Scoped:
	{
		using namespace UE::Editor::DataStorage;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Storage == nullptr || !Preview.IsPreviewActive())
		{
			return LOCTEXT("PreviewingScopedNoPath", "Previewing Access Specifiers (Scoped): choose a Verse path in the settings");
		}
		// Built each time, since a rename changes the path without changing its row
		return FText::Format(LOCTEXT("PreviewingScoped", "Previewing Access Specifiers (Scoped from {0})"),
			FText::FromString(GetVersePathStringForRow(*Storage, Preview.PreviewVerseRow).GetValueOr(FString())));
	}
	}
	return FText::GetEmpty();
}

void SVerseAccessPreviewSettings::Construct(const FArguments& InArgs)
{
	using namespace UE::EntityPrefabEditor::AccessPreviewWidgets::Private;

	Storage = InArgs._Storage;
	ScopeRow = InArgs._ScopeRow;
	check(Storage != nullptr);

	// The details view edits a copy, which is published when an edit finishes and refreshed when the preview changes elsewhere
	AccessPreviewStruct = MakeShared<TStructOnScope<FVerseAccessPreviewColumn>>(GetAccessPreviewOrDefault(*Storage, ScopeRow));
	LastAccessPreviewVersion = Storage->GetScopeDataVersion<FVerseAccessPreviewColumn>(ScopeRow);

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.bShowOptions = false;

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	DetailsView = PropertyEditorModule.CreateStructureDetailView(DetailsViewArgs, FStructureDetailsViewArgs(), nullptr);
	DetailsView->GetOnFinishedChangingPropertiesDelegate().AddSP(this, &SVerseAccessPreviewSettings::OnFinishedChangingProperties);

	DetailsView->GetDetailsView()->RegisterInstancedCustomPropertyTypeLayout(FTedsRowHandle::StaticStruct()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateSPLambda(this, [this]() -> TSharedRef<IPropertyTypeCustomization>
		{
			FOnGetContent MakePicker = FOnGetContent::CreateSP(this, &SVerseAccessPreviewSettings::MakeScopedVersePathPicker);
			TAttribute<bool> IsResetVisible = TAttribute<bool>::CreateSP(this, &SVerseAccessPreviewSettings::IsScopedVersePathSet);
			FSimpleDelegate OnReset = FSimpleDelegate::CreateSP(this, &SVerseAccessPreviewSettings::ResetScopedVersePath);
			return MakeShared<FScopedVersePathCustomization>(MoveTemp(MakePicker), MoveTemp(IsResetVisible), MoveTemp(OnReset));
		}),
		MakeShared<FScopedVersePathIdentifier>());
	DetailsView->SetStructureData(AccessPreviewStruct);

	ChildSlot
	[
		SNew(SBox)
		.IsEnabled_Lambda([Storage = Storage, ScopeRow = ScopeRow]() -> bool
		{
			return UE::EntityEditor::AccessSpecifier::IsAccessPreviewAvailable(*Storage, ScopeRow);
		})
		[
			DetailsView->GetWidget().ToSharedRef()
		]
	];
}

void SVerseAccessPreviewSettings::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	using namespace UE::EntityPrefabEditor::AccessPreviewWidgets::Private;

	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// Scope data has no change notification, so the copy is refreshed when the published version moves
	const UE::Editor::DataStorage::Scope::FScopeDataVersion AccessPreviewVersion = Storage->GetScopeDataVersion<FVerseAccessPreviewColumn>(ScopeRow);
	if (AccessPreviewVersion != LastAccessPreviewVersion)
	{
		LastAccessPreviewVersion = AccessPreviewVersion;
		*AccessPreviewStruct->Get() = GetAccessPreviewOrDefault(*Storage, ScopeRow);
		DetailsView->SetStructureData(AccessPreviewStruct);
	}
}

void SVerseAccessPreviewSettings::OnFinishedChangingProperties(const FPropertyChangedEvent& PropertyChangedEvent)
{
	UE::EntityEditor::AccessSpecifier::SetAccessPreview(*Storage, ScopeRow, *AccessPreviewStruct->Get());
}

void SVerseAccessPreviewSettings::OnScopedVersePathChanged(FTedsRowHandle NewRow)
{
	using namespace UE::EntityPrefabEditor::AccessPreviewWidgets::Private;

	// The picker reports no row for a path it can't use, which clears the preview's path while its warning says why
	if (NewRow == AccessPreviewStruct->Get()->ScopedVerseRow)
	{
		return;
	}

	AccessPreviewStruct->Get()->ScopedVerseRow = NewRow;
	UE::EntityEditor::AccessSpecifier::SetAccessPreview(*Storage, ScopeRow, *AccessPreviewStruct->Get());

	// Takes the published copy now, so Tick doesn't rebuild the details view and clear the picker's text and warning
	*AccessPreviewStruct->Get() = GetAccessPreviewOrDefault(*Storage, ScopeRow);
	LastAccessPreviewVersion = Storage->GetScopeDataVersion<FVerseAccessPreviewColumn>(ScopeRow);
}

bool SVerseAccessPreviewSettings::IsScopedVersePathSet() const
{
	return AccessPreviewStruct->Get()->ScopedVerseRow != FTedsRowHandle{};
}

void SVerseAccessPreviewSettings::ResetScopedVersePath()
{
	// Publishing moves the version, so Tick rebuilds the details view and the picker comes back empty
	AccessPreviewStruct->Get()->ScopedVerseRow = FTedsRowHandle{};
	UE::EntityEditor::AccessSpecifier::SetAccessPreview(*Storage, ScopeRow, *AccessPreviewStruct->Get());
}

TSharedRef<SWidget> SVerseAccessPreviewSettings::MakeScopedVersePathPicker()
{
	return SNew(SVersePathBuilderWidget)
		.Storage(Storage)
		.InitialSelection(AccessPreviewStruct->Get()->ScopedVerseRow)
		.OnPathChanged(this, &SVerseAccessPreviewSettings::OnScopedVersePathChanged);
}

#undef LOCTEXT_NAMESPACE

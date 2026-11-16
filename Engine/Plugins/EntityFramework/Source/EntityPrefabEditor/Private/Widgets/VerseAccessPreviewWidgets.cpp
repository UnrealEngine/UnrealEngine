// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/VerseAccessPreviewWidgets.h"

#include "AccessSpecifier/VerseAccessPreview.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "UObject/StructOnScope.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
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
	return AccessPreview.Get().IsPreviewActive() ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SVerseAccessPreviewBanner::GetBannerText() const
{
	switch (AccessPreview.Get().Mode)
	{
	case EVerseAccessPreviewMode::None:
	{
		return FText::GetEmpty();
	}
	case EVerseAccessPreviewMode::AsPublished:
	{
		return LOCTEXT("PreviewingAsPublished", "Previewing Access Specifiers (As Published)");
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
	AccessPreviewStruct = MakeShared<FStructOnScope>(FVerseAccessPreviewColumn::StaticStruct());
	*reinterpret_cast<FVerseAccessPreviewColumn*>(AccessPreviewStruct->GetStructMemory()) = GetAccessPreviewOrDefault(*Storage, ScopeRow);
	LastAccessPreviewVersion = Storage->GetScopeDataVersion<FVerseAccessPreviewColumn>(ScopeRow);

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.bShowOptions = false;

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	DetailsView = PropertyEditorModule.CreateStructureDetailView(DetailsViewArgs, FStructureDetailsViewArgs(), AccessPreviewStruct);
	DetailsView->GetOnFinishedChangingPropertiesDelegate().AddSP(this, &SVerseAccessPreviewSettings::OnFinishedChangingProperties);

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
		*reinterpret_cast<FVerseAccessPreviewColumn*>(AccessPreviewStruct->GetStructMemory()) = GetAccessPreviewOrDefault(*Storage, ScopeRow);
		DetailsView->SetStructureData(AccessPreviewStruct);
	}
}

void SVerseAccessPreviewSettings::OnFinishedChangingProperties(const FPropertyChangedEvent& PropertyChangedEvent)
{
	UE::EntityEditor::AccessSpecifier::SetAccessPreview(*Storage, ScopeRow,
		*reinterpret_cast<const FVerseAccessPreviewColumn*>(AccessPreviewStruct->GetStructMemory()));
}

#undef LOCTEXT_NAMESPACE

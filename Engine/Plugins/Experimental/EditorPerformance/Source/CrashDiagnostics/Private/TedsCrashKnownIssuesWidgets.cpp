// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsCrashKnownIssuesWidgets.h"

#include "CrashKnownIssuesManager.h"
#include "CrashKnownIssuesProvider.h"
#include "Algo/Find.h"
#include "Columns/SlateHeaderColumns.h"
#include "Columns/TedsCrashColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Styling/AppStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SHyperlink.h"

#define LOCTEXT_NAMESPACE "TedsCrashKnownIssuesWidgets"

namespace UE::Editor::CrashDiagnostics::Private
{
	/** Return the issues which a registered provider found and trusts */
	static TArray<FEditorCrashKnownIssue> GetTrustedIssues(const TArray<FEditorCrashKnownIssue>& Issues)
	{
		return Issues.FilterByPredicate(&ICrashKnownIssuesProvider::IsTrustedIssue);
	}

	/** Return the first issue which a registered provider found and trusts, or null if there is none */
	static const FEditorCrashKnownIssue* FindFirstTrustedIssue(const TArray<FEditorCrashKnownIssue>& Issues)
	{
		return Algo::FindByPredicate(Issues, &ICrashKnownIssuesProvider::IsTrustedIssue);
	}
}

///////////////////////////////////
// FEditorCrashKnownIssuesWidgetConstructor
///////////////////////////////////

TSharedPtr<SWidget> FEditorCrashKnownIssuesWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	const FEditorCrashKnownIssuesColumn* KnownIssues = DataStorage->GetColumn<FEditorCrashKnownIssuesColumn>(TargetRow);
	if (!ensure(KnownIssues))
	{
		return SNullWidget::NullWidget;
	}

	TSharedRef<SVerticalBox> VerticalBox = SNew(SVerticalBox);
	for (const FEditorCrashKnownIssue& Issue : UE::Editor::CrashDiagnostics::Private::GetTrustedIssues(KnownIssues->Issues))
	{
		VerticalBox->AddSlot()
		.HAlign(HAlign_Left)
		.Padding(0.f, 0.f, 0.f, 3.f)
		[
			SNew(SHyperlink)
			.Text(FText::Format(LOCTEXT("KnownIssueLinkText", "{0} {1}"), Issue.TypeDisplayName, FText::FromString(Issue.Title)))
			.ToolTipText(FText::Format(
				LOCTEXT("KnownIssueLinkTooltip", "Open {0} {1}:\n{2}"),
				Issue.TypeDisplayName,
				FText::FromString(Issue.Title),
				FText::FromString(Issue.URL)))
			.OnNavigate_Lambda([Issue]()
			{
				UE::Editor::CrashDiagnostics::FCrashKnownIssuesManager::LaunchTrustedIssueURL(Issue);
			})
		];
	}

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
		[
			MoveTemp(VerticalBox)
		];
}

FText FEditorCrashKnownIssuesWidgetConstructor::CreateWidgetDisplayNameText(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::RowHandle Row) const
{
	return LOCTEXT("KnownIssueDisplayName", "Known Issues");
}


///////////////////////////////////
// FEditorCrashKnownIssuesCompactWidgetConstructor
///////////////////////////////////

TSharedPtr<SWidget> FEditorCrashKnownIssuesCompactWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	UE::Editor::DataStorage::FAttributeBinder Binder(TargetRow, DataStorage);

	TAttribute<bool> IsPending = Binder.BindColumnsPresence<FEditorCrashKnownIssuesPendingTag>([](bool bHasPendingTag)
	{
		return bHasPendingTag;
	});

	TAttribute<TOptional<FEditorCrashKnownIssue>> FirstTrustedIssue = Binder.BindData(&FEditorCrashKnownIssuesColumn::Issues, [](const TArray<FEditorCrashKnownIssue>& AllIssues)
	{
		const FEditorCrashKnownIssue* Issue = UE::Editor::CrashDiagnostics::Private::FindFirstTrustedIssue(AllIssues);
		return Issue ? TOptional<FEditorCrashKnownIssue>(*Issue) : TOptional<FEditorCrashKnownIssue>();
	});

	TAttribute<FText> ToolTipText = Binder.BindData(&FEditorCrashKnownIssuesColumn::Issues, [](const TArray<FEditorCrashKnownIssue>& AllIssues)
	{
		const TArray<FEditorCrashKnownIssue> Issues = UE::Editor::CrashDiagnostics::Private::GetTrustedIssues(AllIssues);
		if (Issues.IsEmpty())
		{
			return FText::GetEmpty();
		}
		if (Issues.Num() > 1)
		{
			return FText::Format(
				LOCTEXT("FirstKnownIssueLinkTooltip", "Open {0} {1}:\n{2}\nThe details panel lists all the links."),
				Issues[0].TypeDisplayName,
				FText::FromString(Issues[0].Title),
				FText::FromString(Issues[0].URL));
		}
		return FText::Format(LOCTEXT("KnownIssueLinkTooltip", "Open {0} {1}:\n{2}"),
			Issues[0].TypeDisplayName,
			FText::FromString(Issues[0].Title),
			FText::FromString(Issues[0].URL));
	});

	return SNew(SOverlay)
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SCircularThrobber)
			.Radius(7.0f)
			.Visibility_Lambda([IsPending]()
			{
				return IsPending.Get() ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.ToolTipText(LOCTEXT("KnownIssueQueryPendingTooltip", "Searching for the known issues of this crash"))
		]
		+ SOverlay::Slot()
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ContentPadding(0.f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.Visibility_Lambda([IsPending, FirstTrustedIssue]()
			{
				return (IsPending.Get() || !FirstTrustedIssue.Get().IsSet()) ? EVisibility::Collapsed : EVisibility::Visible;
			})
			.ToolTipText(MoveTemp(ToolTipText))
			.OnClicked_Lambda([FirstTrustedIssue]()
			{
				if (const TOptional<FEditorCrashKnownIssue> Issue = FirstTrustedIssue.Get())
				{
					UE::Editor::CrashDiagnostics::FCrashKnownIssuesManager::LaunchTrustedIssueURL(*Issue);
				}
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Link"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		];
}


///////////////////////////////////
// FEditorCrashKnownIssuesHeaderWidgetConstructor
///////////////////////////////////

TSharedPtr<SWidget> FEditorCrashKnownIssuesHeaderWidgetConstructor::CreateWidget(const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return SNew(SImage)
		.Image(FAppStyle::GetBrush("Icons.Link"))
		.ColorAndOpacity(FSlateColor::UseForeground())
		.ToolTipText(LOCTEXT("KnownIssueHeaderTooltip", "Link to known issues if available"));
}

bool FEditorCrashKnownIssuesHeaderWidgetConstructor::FinalizeWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle Row,
	const TSharedPtr<SWidget>& Widget)
{
	DataStorage->AddColumn(Row, FHeaderWidgetSizeColumn
		{
			.ColumnSizeMode = EColumnSizeMode::Manual,
			.Width = 30.0f
		});
	return true;
}

#undef LOCTEXT_NAMESPACE

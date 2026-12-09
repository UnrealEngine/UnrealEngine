// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingWidgets.h"

#include "IRewindDebugger.h"
#include "InputCoreTypes.h"
#include "Framework/Application/SlateApplication.h"
#include "NavigationEventReadModel.h"
#include "NavigationObjectResolver.h"
#include "NavigationPathfindingPresentation.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleDefaults.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableViewBase.h"

#define LOCTEXT_NAMESPACE "NavigationPathfindingWidgets"

void SNavigationPathfindingAction::Construct(const FArguments& Arguments)
{
	FArguments StyledArguments = Arguments;
	static const FTextBlockStyle ActionTextStyle = FTextBlockStyle(
		FCoreStyle::Get().GetWidgetStyle<FTextBlockStyle>("ButtonText"))
		.SetFont(FCoreStyle::GetDefaultFontStyle("Regular", 9));
	StyledArguments.TextStyle(&ActionTextStyle);
	StyledArguments.ContentPadding(FMargin(4.f, 2.f));
	StyledArguments.NormalPaddingOverride(FMargin(0.f));
	StyledArguments.PressedPaddingOverride(FMargin(0.f));
	SButton::Construct(StyledArguments);
}

FVector2D SNavigationPathfindingAction::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	const FVector2D Size = SButton::ComputeDesiredSize(LayoutScaleMultiplier);
	return FVector2D(FMath::Max(Size.X, UE::Navigation::Rewind::PathfindingActionWidth),
		UE::Navigation::Rewind::PathfindingActionHeight);
}

void SNavigationPathfindingPreviewRow::Construct(const FArguments& Arguments)
{
	Model = Arguments._Model;
	Target = Arguments._Target;
	const FSlateColor SelectionColor = FAppStyle::Get().GetSlateColor("Colors.Select");
	SButton::Construct(SButton::FArguments().ButtonStyle(FAppStyle::Get(), "SimpleButton")
		.ContentPadding(0.f)
		.OnHovered_Lambda([this]() { Model->GetPathfindingViewModel().PreviewItem(Target, this); })
		.OnUnhovered_Lambda([this]() { Model->GetPathfindingViewModel().ClearPreview(Target, this); })
		.OnClicked_Lambda([this, OnSelected = Arguments._OnSelected]()
		{
			FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
			if (View.SelectQuery(Target.Query, View.SelectedQuery != Target.Query))
			{
				OnSelected.ExecuteIfBound();
				if (Target.Kind != ENavigationPathfindingTargetKind::Query)
				{
					View.InspectItem(Target);
				}
			}
			return FReply::Handled();
		})
		[
			SNew(SBorder).Padding(0.f).BorderImage(FAppStyle::GetBrush("WhiteBrush"))
			.BorderBackgroundColor_Lambda([this, SelectionColor]()
			{
				return IsQuerySelected() ? SelectionColor.GetSpecifiedColor().CopyWithNewOpacity(0.25f) : FLinearColor::Transparent;
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(3.f)
					[
						SNew(SImage).Image(FAppStyle::GetBrush("WhiteBrush")).ColorAndOpacity(SelectionColor)
						.Visibility_Lambda([this]() { return IsQuerySelected() ? EVisibility::HitTestInvisible : EVisibility::Hidden; })
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.f)[Arguments._Content.Widget]
			]
		]);
}

bool SNavigationPathfindingPreviewRow::IsQuerySelected() const
{
	return Target.Kind == ENavigationPathfindingTargetKind::Query && Target.Query.QueryId != 0
		&& Target.Query == Model->GetPathfindingViewModel().SelectedQuery;
}

SNavigationPathfindingPreviewRow::~SNavigationPathfindingPreviewRow()
{
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	View.ClearFocusedPreview(Target, this);
	View.ClearPreview(Target, this);
}

FReply SNavigationPathfindingPreviewRow::OnFocusReceived(const FGeometry& Geometry, const FFocusEvent& Event)
{
	Model->GetPathfindingViewModel().SetFocusedPreview(Target, this);
	return SButton::OnFocusReceived(Geometry, Event);
}

void SNavigationPathfindingPreviewRow::OnFocusLost(const FFocusEvent& Event)
{
	SButton::OnFocusLost(Event);
	Model->GetPathfindingViewModel().ClearFocusedPreview(Target, this);
	if (!IsHovered())
	{
		Model->GetPathfindingViewModel().ClearPreview(Target, this);
	}
}

void SNavigationPathfindingHoverRow::Construct(const FArguments& Arguments)
{
	Model = Arguments._Model;
	Target = Arguments._Target;
	SBorder::Construct(SBorder::FArguments().Padding(0.f).BorderImage(FStyleDefaults::GetNoBrush())
		[Arguments._Content.Widget]);
}

SNavigationPathfindingHoverRow::~SNavigationPathfindingHoverRow()
{
	Model->GetPathfindingViewModel().ClearPreview(Target, this);
}

void SNavigationPathfindingHoverRow::OnMouseEnter(const FGeometry& Geometry, const FPointerEvent& Event)
{
	SBorder::OnMouseEnter(Geometry, Event);
	Model->GetPathfindingViewModel().PreviewItem(Target, this);
}

void SNavigationPathfindingHoverRow::OnMouseLeave(const FPointerEvent& Event)
{
	SBorder::OnMouseLeave(Event);
	Model->GetPathfindingViewModel().ClearPreview(Target, this);
}

namespace UE::Navigation::Rewind
{
	bool CanPreviewTarget(const FNavigationPathfindingTarget& Target)
	{
		return Target.Query.QueryId != 0 && Target.Kind != ENavigationPathfindingTargetKind::Query;
	}

	TSharedRef<SWidget> MakeHoverPreviewRow(TSharedRef<FNavigationEventReadModel> Model,
		const FNavigationPathfindingTarget& Target, TSharedRef<SWidget> Content)
	{
		if (!CanPreviewTarget(Target))
		{
			return Content;
		}

		return SNew(SNavigationPathfindingHoverRow).Model(Model).Target(Target)[Content];
	}

	class SNavigationPagedRows : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SNavigationPagedRows) {}
			SLATE_ARGUMENT(int32, Count)
			SLATE_ARGUMENT(TFunction<TSharedRef<SWidget>(int32)>, MakeRow)
		SLATE_END_ARGS()

		void Construct(const FArguments& Arguments)
		{
			Count = Arguments._Count;
			MakeRow = Arguments._MakeRow;
			ChildSlot
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Rows, SVerticalBox)]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton).Text(LOCTEXT("PreviousPage", "Previous"))
						.IsEnabled_Lambda([this]()
						{
							return First > 0;
						})
						.OnClicked(this, &SNavigationPagedRows::PreviousPage)
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 0.f)
					[
						SNew(STextBlock).Text_Lambda([this]()
						{
							return FText::Format(LOCTEXT("PageRange", "{0}-{1} of {2}"), First + 1, FMath::Min(First + PageSize, Count), Count);
						})
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton).Text(LOCTEXT("NextPage", "Next"))
						.IsEnabled_Lambda([this]()
						{
							return First + PageSize < Count;
						})
						.OnClicked(this, &SNavigationPagedRows::NextPage)
					]
				]
			];
			UpdatePage();
		}

	private:
		void UpdatePage()
		{
			Rows->ClearChildren();
			for (int32 Index = First; Index < FMath::Min(First + PageSize, Count); ++Index)
			{
				Rows->AddSlot().AutoHeight().Padding(0.f, 2.f)[MakeRow(Index)];
			}
		}
		FReply PreviousPage()
		{
			First = FMath::Max(0, First - PageSize);
			UpdatePage();
			return FReply::Handled();
		}
		FReply NextPage()
		{
			if (First + PageSize < Count)
			{
				First += PageSize;
				UpdatePage();
			}
			return FReply::Handled();
		}
		static constexpr int32 PageSize = 32;
		int32 Count = 0;
		int32 First = 0;
		TSharedPtr<SVerticalBox> Rows;
		TFunction<TSharedRef<SWidget>(int32)> MakeRow;
	};

	static TSharedRef<SWidget> MakeLazyPagedRows(const FText& Title, int32 Count,
		TFunction<TSharedRef<SWidget>(int32)> MakeRow, bool bCollapsed)
	{
		const TSharedRef<SBox> Body = SNew(SBox);
		const auto Populate = [Body, Count, MakeRow]()
		{
			Body->SetContent(SNew(SNavigationPagedRows).Count(Count).MakeRow(MakeRow));
		};
		if (!bCollapsed)
		{
			Populate();
		}
		return SNew(SExpandableArea).InitiallyCollapsed(bCollapsed)
			.OnAreaExpansionChanged_Lambda([Populate](bool bExpanded)
			{
				if (bExpanded)
				{
					Populate();
				}
			})
			.HeaderContent()[SNew(STextBlock).Text(Title)]
			.BodyContent()[Body];
	}

	TSharedRef<SWidget> MakeQueryFocus(TSharedRef<FNavigationEventReadModel> Model,
		FNavigationPathfindingQueryKey Key, FSimpleDelegate OnSelected)
	{
		return SNew(SNavigationPathfindingAction).Text(LOCTEXT("QueryFocus", "Focus"))
			.ToolTipText(LOCTEXT("QueryFocusTip", "Show this recorded pathfind and frame its route."))
			.IsEnabled_Lambda([Model, Key]()
			{
				const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
				return View.FindQuery(Key).IsValid() && View.GetItemBounds({Key}).IsValid;
			})
			.OnClicked_Lambda([Model, Key, OnSelected = MoveTemp(OnSelected)]()
			{
				FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
				if (View.SelectQuery(Key, false))
				{
					OnSelected.ExecuteIfBound();
					View.FocusQuery(Key);
				}

				return FReply::Handled();
			});
	}

	TSharedRef<SWidget> MakePathfindingItemActions(TSharedRef<FNavigationEventReadModel> Model,
		const FNavigationPathfindingTarget& Target, const FBox& Bounds)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SNavigationPathfindingAction).Text(LOCTEXT("InspectItem", "Inspect"))
				.Visibility_Lambda([Model, Target]()
				{
					const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
					return View.bQueryDetails && View.SelectedItem == Target ? EVisibility::Collapsed : EVisibility::Visible;
				})
				.IsEnabled_Lambda([Model, Target]()
				{
					return Model->GetPathfindingViewModel().FindQuery(Target.Query).IsValid();
				})
				.OnClicked_Lambda([Model, Target]()
				{
					FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
					if (View.SelectedQuery != Target.Query)
					{
						View.SelectQuery(Target.Query);
					}

					View.InspectItem(Target);
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SNavigationPathfindingAction).Text(LOCTEXT("FocusItem", "Focus"))
				.IsEnabled_Lambda([Model, Target, Bounds]()
				{
					return Bounds.IsValid && Model->GetPathfindingViewModel().FindQuery(Target.Query).IsValid()
						&& FNavigationObjectResolver::CanFocusCamera();
				})
				.ToolTipText(LOCTEXT("FocusItemTip", "Frame this recorded item. Disabled when its geometry was not recorded."))
				.OnClicked_Lambda([Model, Target, Bounds]()
				{
					const FNavigationPathfindingViewModel::FQueryPtr Query = Model->GetPathfindingViewModel().FindQuery(Target.Query);
					if (Query && Bounds.IsValid)
					{
						FNavigationObjectResolver::Focus(Query->RecordingTime, Bounds, Model->GetPathfindingViewModel().ResolveWorld(*Query));
					}
					return FReply::Handled();
				})
			];
	}
	TSharedRef<SWidget> MakePathfindingDetailRow(const FText& Label, const FText& Value,
		const FText& ToolTip, TAttribute<float> ValueWrapWidth, TSharedPtr<SWidget> Actions)
	{
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[SNew(SBox).WidthOverride(140.f)
				[SNew(STextBlock).Text(Label).WrapTextAt(136.f)]]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[SNew(STextBlock).Text(Value).ToolTipText(ToolTip).WrapTextAt(ValueWrapWidth)];
		if (Actions)
		{
			Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f, 0.f, 0.f)[Actions.ToSharedRef()];
		}

		return Row;
	}

	TSharedRef<SWidget> MakePathfindingIssueCard(TSharedRef<FNavigationEventReadModel> Model,
		const FNavigationPathfindingIssue& Issue)
	{
		FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
		const FText Severity = Issue.Severity == ENavigationPathfindingIssueSeverity::Error ? LOCTEXT("Error", "Error") :
			Issue.Severity == ENavigationPathfindingIssueSeverity::Warning ? LOCTEXT("Warning", "Warning") : LOCTEXT("Information", "Information");
		TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
		const FLinearColor SeverityColor = Issue.Severity == ENavigationPathfindingIssueSeverity::Error ?
			FLinearColor(1.f, 0.25f, 0.2f) :
			Issue.Severity == ENavigationPathfindingIssueSeverity::Warning ?
			FLinearColor(1.f, 0.75f, 0.2f) : FLinearColor(0.6f, 0.75f, 1.f);
		Content->AddSlot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
			[SNew(STextBlock).Text(Severity).ColorAndOpacity(SeverityColor)]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[SNew(STextBlock).Text(View.GetIssueTitle(Issue)).AutoWrapText(true)]
		];
		Content->AddSlot().AutoHeight().Padding(0.f, 3.f)
		[SNew(STextBlock).Text(View.GetIssueReason(Issue)).AutoWrapText(true)];
		const FText Advice = View.GetIssueAdvice(Issue.Rule);
		if (!Advice.IsEmpty())
		{
			Content->AddSlot().AutoHeight()[SNew(STextBlock).Text(Advice).AutoWrapText(true)];
		}
		const FNavigationPathfindingViewModel::FQueryPtr Query = Issue.QueryIds.IsEmpty() ? nullptr : View.FindQuery(View.MakeKey(Issue.QueryIds.Last()));
		if (Query)
		{
			const FNavigationPathfindingQueryKey Key = View.MakeKey(Query->Id);
			if (Issue.Rule == ENavigationPathfindingIssueRule::EndpointNotNavigable)
			{
				for (const bool bStart : {true, false})
				{
					if (bStart ? !Issue.bStartEndpoint : !Issue.bEndEndpoint)
					{
						continue;
					}

					const FNavigationPathfindingTarget Target{Key, bStart ? ENavigationPathfindingTargetKind::RequestedStart : ENavigationPathfindingTargetKind::RequestedEnd};
					Content->AddSlot().AutoHeight()[MakeHoverPreviewRow(Model, Target, MakePathfindingDetailRow(
						LOCTEXT("IssueEndpoint", "Endpoint"), GetPathfindingItemTitle(Target, Query->GetPointCount()),
						FText::GetEmpty(), 160.f, MakePathfindingItemActions(Model, Target, View.GetItemBounds(Target))))];
				}
			}
		}
		const TSharedRef<TArray<FNavigationPathfindingQueryKey>> Related = MakeShared<TArray<FNavigationPathfindingQueryKey>>();
		for (uint64 QueryId : Issue.QueryIds)
		{
			const FNavigationPathfindingQueryKey Key = View.MakeKey(QueryId);
			if (!(View.bQueryDetails && View.SelectedItem.Kind == ENavigationPathfindingTargetKind::Query && View.SelectedQuery == Key))
			{
				Related->Add(Key);
			}
		}
		if (!Related->IsEmpty())
		{
			Content->AddSlot().AutoHeight().Padding(0.f, 4.f)
			[
				MakeLazyPagedRows(FText::Format(LOCTEXT("RelatedQueries", "Related pathfinds ({0})"), Related->Num()),
					Related->Num(), [Model, Related](int32 Index) -> TSharedRef<SWidget>
					{
						const FNavigationPathfindingQueryKey Key = (*Related)[Index];
						return SNew(SNavigationPathfindingAction).Text(GetPathfindingItemTitle({Key}, 0))
							.IsEnabled_Lambda([Model, Key]()
							{
								return Model->GetPathfindingViewModel().FindQuery(Key).IsValid();
							})
							.OnClicked_Lambda([Model, Key]()
							{
								Model->GetPathfindingViewModel().SelectQuery(Key);
								return FReply::Handled();
							});
					}, Related->Num() > 16)
			];
		}

		return SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(6.f)[Content];
	}

	static TSharedRef<SWidget> WrapDirtyPathfindingMenu(TSharedRef<SWidget> Content)
	{
		return SNew(SBox).MaxDesiredWidth(600.f).MaxDesiredHeight(320.f)
		[SNew(SScrollBox) + SScrollBox::Slot()[Content]];
	}

	static TSharedRef<SWidget> MakeDirtyPathfindingMenuPage(
		TSharedRef<FNavigationEventReadModel> Model,
		TSharedRef<TArray<TSharedPtr<FNavigationEventRow>>> Rows,
		TOptional<FNavigationTileKey> Tile,
		double Time,
		int32 PageStart,
		uint64 ExpectedGeneration)
	{
		FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
		TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
		int32 Shown = 0;
		for (int32 RowIndex = PageStart; RowIndex < Rows->Num() && Shown < 32; ++RowIndex)
		{
			const TSharedPtr<FNavigationEventRow>& Row = (*Rows)[RowIndex];
			const uint64 EventIndex = Row->ProviderEventIndex;
			Content->AddSlot().AutoHeight().Padding(2.f)
			[
				SNew(SComboButton)
				.ButtonContent()[SNew(STextBlock).Text(FText::Format(LOCTEXT("DirtyRequest", "Request #{0} at {1} s"),
					View.GetIdText(EventIndex), FText::AsNumber(Row->RecordingTime)))]
				.OnGetMenuContent_Lambda([Model, EventIndex, Tile, Time, ExpectedGeneration]() -> TSharedRef<SWidget>
				{
					if (ExpectedGeneration != Model->GetSessionGeneration())
					{
						return SNew(STextBlock).Text(LOCTEXT("DirtyRequestExpired", "Evidence no longer retained."));
					}

					FNavigationPathfindingViewModel& CurrentView = Model->GetPathfindingViewModel();
					TSharedRef<SVerticalBox> Associations = SNew(SVerticalBox);
					TArray<FNavigationPathfindingDirtyRelationship> Relationships;
					CurrentView.ReadDirtyQueries(EventIndex, Time, Relationships);
					int32 AssociationCount = 0;
					for (const FNavigationPathfindingDirtyRelationship& Relationship : Relationships)
					{
						if (Tile.IsSet() && !Relationship.CanIncludeTile(FIntPoint(Tile->X, Tile->Y)))
						{
							continue;
						}

						const FNavigationPathfindingQueryKey Key = CurrentView.MakeKey(Relationship.QueryId);
						const FText Label = FText::Format(LOCTEXT("DirtyQuery", "Request #{0} at {1} s: {2} - Select pathfind #{3}"),
							CurrentView.GetIdText(Relationship.DirtyEventIndex), FText::AsNumber(Relationship.DirtyTime),
							CurrentView.GetRelationshipText(Relationship.Kind), CurrentView.GetIdText(Key.QueryId));
						Associations->AddSlot().AutoHeight().Padding(2.f)
						[
							SNew(SButton).Text(Label).OnClicked_Lambda([Model, Key, Relationship, Time]()
							{
								IRewindDebugger* const Debugger = IRewindDebugger::Instance();
								const double Cursor = Debugger ? Debugger->GetScrubTime() : Time;
								FNavigationPathfindingViewModel& Current = Model->GetPathfindingViewModel();
								const FNavigationPathfindingViewModel::FQueryPtr Query = Current.FindQuery(Key);
								if (Query && Query->RecordingTime <= Cursor && Relationship.DirtyTime <= Cursor
									&& (!Relationship.InvalidationTime.IsSet() || Relationship.InvalidationTime.GetValue() <= Cursor))
								{
									Current.SelectQuery(Key, false);
								}

								return FReply::Handled();
							})
						];
						if (++AssociationCount == 32)
						{
							break;
						}
					}
					Associations->AddSlot().AutoHeight()[SNew(STextBlock).Text(AssociationCount ?
						LOCTEXT("RequestAssociations", "Up to 32 associations. Tile matches are candidates, not unique causes.") :
						LOCTEXT("NoRequestAssociations", "No related retained pathfinds through the cursor.")).AutoWrapText(true)];
					return WrapDirtyPathfindingMenu(Associations);
				})
			];
			++Shown;
		}
		const int32 NextPage = PageStart + Shown;
		if (NextPage < Rows->Num())
		{
			Content->AddSlot().AutoHeight().Padding(2.f)
			[
				SNew(SComboButton).ButtonContent()[SNew(STextBlock).Text(LOCTEXT("OlderDirtyRequests", "Older requests"))]
				.OnGetMenuContent_Lambda([Model, Rows, Tile, Time, NextPage, ExpectedGeneration]() -> TSharedRef<SWidget>
				{
					if (ExpectedGeneration != Model->GetSessionGeneration())
					{
						return SNew(STextBlock).Text(LOCTEXT("DirtyRequestExpired", "Evidence no longer retained."));
					}
					return MakeDirtyPathfindingMenuPage(Model, Rows, Tile, Time, NextPage, ExpectedGeneration);
				})
			];
		}

		Content->AddSlot().AutoHeight()
		[SNew(STextBlock).Text(Shown ? LOCTEXT("DirtyBound", "Open a request to find related pathfinds.") :
			LOCTEXT("NoDirtyQueries", "No related retained pathfinds through the cursor.")).AutoWrapText(true)];
		return WrapDirtyPathfindingMenu(Content);
	}

	TSharedRef<SWidget> MakeDirtyPathfindingMenu(TSharedRef<FNavigationEventReadModel> Model,
		const FString& Source, uint64 NavDataId, TOptional<FNavigationTileKey> Tile, double Time, double Begin, uint64 WorldId)
	{
		const TArray<TSharedPtr<FNavigationEventRow>>& AllRows = Model->GetEvents();
		TSharedRef<TArray<TSharedPtr<FNavigationEventRow>>> Rows = MakeShared<TArray<TSharedPtr<FNavigationEventRow>>>();
		for (int32 RowIndex = AllRows.Num() - 1; RowIndex >= 0; --RowIndex)
		{
			const TSharedPtr<FNavigationEventRow>& Row = AllRows[RowIndex];
			if (Row->Kind == ENavigationRecordKind::Dirty && Row->GetSource() == Source && Row->RecordingTime >= Begin
				&& Row->RecordingTime <= Time && (!NavDataId || Row->ObjectId.GetMainId() == NavDataId)
				&& Row->ProviderEventIndex != MAX_uint64)
			{
				const FNavigationRecordedMesh* const Mesh = Model->FindMesh(Row->ObjectId);
				if (WorldId && (!Mesh || Mesh->WorldId != WorldId))
				{
					continue;
				}
				Rows->Add(Row);
			}
		}
		return MakeDirtyPathfindingMenuPage(Model, Rows, Tile, Time, 0, Model->GetSessionGeneration());
	}

	TSharedRef<SWidget> MakeQueryDirtyList(TSharedRef<FNavigationEventReadModel> Model,
		FNavigationPathfindingQueryKey Key, double Time)
	{
		const TSharedRef<TArray<FNavigationPathfindingDirtyRelationship>> Relationships =
			MakeShared<TArray<FNavigationPathfindingDirtyRelationship>>();
		Model->GetPathfindingViewModel().ReadQueryDirty(Key, Time, *Relationships);
		const TSharedRef<TSet<uint64>> Retained = MakeShared<TSet<uint64>>();
		for (const TSharedPtr<FNavigationEventRow>& Row : Model->GetEvents())
		{
			if (Row->Kind == ENavigationRecordKind::Dirty)
			{
				Retained->Add(Row->ProviderEventIndex);
			}
		}
		const auto MakeRow = [Model, Key, Relationships, Retained](int32 Index) -> TSharedRef<SWidget>
		{
			const FNavigationPathfindingDirtyRelationship& Relationship = (*Relationships)[Index];
			const bool bRetained = Retained->Contains(Relationship.DirtyEventIndex);
			const TSharedRef<SWidget> Actions = SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(SNavigationPathfindingAction).Text(LOCTEXT("InspectDirty", "Inspect")).IsEnabled(bRetained)
						.ToolTipText(bRetained ? FText::GetEmpty() : LOCTEXT("DirtyNotRetained", "Evidence no longer retained"))
						.OnClicked_Lambda([Model, Key, EventIndex = Relationship.DirtyEventIndex]()
						{
							Model->GetPathfindingViewModel().OpenRelatedDirty(Key.SessionGeneration, EventIndex);
							return FReply::Handled();
						})
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SNavigationPathfindingAction).Text(LOCTEXT("FocusDirty", "Focus"))
						.IsEnabled_Lambda([Model, Key, Bounds = Relationship.Bounds]()
						{
							return Bounds.IsValid && Model->GetPathfindingViewModel().FindQuery(Key).IsValid()
								&& FNavigationObjectResolver::CanFocusCamera();
						})
						.OnClicked_Lambda([Model, Key, Relationship]()
						{
							const FNavigationPathfindingViewModel& Current = Model->GetPathfindingViewModel();
							const FNavigationPathfindingViewModel::FQueryPtr Query = Current.FindQuery(Key);
							if (Query)
							{
								FNavigationObjectResolver::Focus(Relationship.DirtyTime, Relationship.Bounds, Current.ResolveWorld(*Query));
							}
							return FReply::Handled();
						})
				];
			return MakePathfindingDetailRow(Model->GetPathfindingViewModel().GetRelationshipText(Relationship.Kind),
				FText::Format(LOCTEXT("DirtySourceTime", "{0}, at {1} s"),
					FText::FromString(Relationship.Source), FText::AsNumber(Relationship.DirtyTime)),
				FText::GetEmpty(), 160.f, Actions);
		};
		const TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
		for (int32 Index = 0; Index < FMath::Min(32, Relationships->Num()); ++Index)
		{
			Content->AddSlot().AutoHeight().Padding(2.f, 3.f)[MakeRow(Index)];
		}
		if (Relationships->Num() > 32)
		{
			Content->AddSlot().AutoHeight()
			[
				MakeLazyPagedRows(FText::Format(LOCTEXT("MoreDirty", "More Dirty relationships ({0})"), Relationships->Num() - 32),
					Relationships->Num() - 32, [MakeRow](int32 Index)
					{
						return MakeRow(Index + 32);
					}, true)
			];
		}
		return Content;
	}
}

#undef LOCTEXT_NAMESPACE

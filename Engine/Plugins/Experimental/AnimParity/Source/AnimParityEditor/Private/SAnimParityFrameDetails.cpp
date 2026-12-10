// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SAnimParityFrameDetails.h"

#include "AnimParityProvider.h"
#include "AnimParityTraceUtils.h"
#include "AnimParityTrack.h"
#include "Common/ProviderLock.h"
#include "IRewindDebugger.h"
#include "TraceServices/Model/Frames.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "AnimParityFrameDetails"

namespace UE::AnimParity::Editor
{

namespace Private
{
	const FName PinColumn("Pin");
	const FName BoneColumn("Bone");
	const FName LocalColumn("Local");
	const FName ComponentColumn("Component");
	const FName RootRelativeColumn("RootRelative");
	const FName RotationColumn("Rotation");

	constexpr float RefreshIntervalSeconds = 0.1f;

	FText FormatValue(float InValue)
	{
		FNumberFormattingOptions Options;
		Options.MinimumFractionalDigits = 2;
		Options.MaximumFractionalDigits = 2;
		return FText::AsNumber(InValue, &Options);
	}

	FName GetFocusColumn(EPoseMetric InMetric)
	{
		switch (InMetric)
		{
		case EPoseMetric::MaxRotationError:
		case EPoseMetric::RootOffsetRotation:
		case EPoseMetric::RootDeltaRotation:
			return RotationColumn;
		case EPoseMetric::MaxRootRelativeMarkerError:
			return RootRelativeColumn;
		case EPoseMetric::MaxLocalMarkerError:
		case EPoseMetric::BoneLocalMarkerError:
			return LocalColumn;
		default:
			return ComponentColumn;
		}
	}

	TArray<FString> ParseFilterTerms(const FString& InText)
	{
		static const TCHAR* const Delimiters[] = { TEXT(" "), TEXT(",") };
		TArray<FString> Terms;
		InText.ParseIntoArray(Terms, Delimiters, UE_ARRAY_COUNT(Delimiters), true);
		return Terms;
	}

	bool MatchesAnyTerm(const FString& InName, const TArray<FString>& InTerms)
	{
		return InTerms.ContainsByPredicate([&InName](const FString& InTerm) { return InName.Contains(InTerm, ESearchCase::IgnoreCase); });
	}

	float GetColumnValue(const FAnimParityBoneRow& InRow, FName InColumn)
	{
		if (InColumn == LocalColumn)
		{
			return InRow.Divergence.LocalMarkerErrorCm;
		}
		if (InColumn == RootRelativeColumn)
		{
			return InRow.Divergence.RootRelativeMarkerErrorCm;
		}
		if (InColumn == RotationColumn)
		{
			return InRow.Divergence.RotationErrorDegrees;
		}
		return InRow.Divergence.MarkerErrorCm;
	}
}

/** One bone of the table, with a pin button and one cell per space. */
class SAnimParityBoneTableRow : public SMultiColumnTableRow<TSharedPtr<FAnimParityBoneRow>>
{
public:
	SLATE_BEGIN_ARGS(SAnimParityBoneTableRow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable, TSharedPtr<FAnimParityBoneRow> InRow, uint64 InSubjectId,
		TWeakPtr<FAnimParityScrubState> InScrubState)
	{
		Row = InRow;
		SubjectId = InSubjectId;
		ScrubState = InScrubState;
		SMultiColumnTableRow<TSharedPtr<FAnimParityBoneRow>>::Construct(FSuperRowType::FArguments(), InOwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& InColumnName) override
	{
		if (InColumnName == Private::PinColumn)
		{
			return SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(2.0f, 0.0f))
				.ToolTipText(LOCTEXT("PinTip", "Pin this bone to give it its own tracks."))
				.OnClicked_Lambda([this]()
				{
					if (const TSharedPtr<FAnimParityScrubState> State = ScrubState.Pin())
					{
						State->PinnedBones.FindOrAdd(SubjectId).Toggle(Row->BoneIndex, Row->Name);
					}
					return FReply::Handled();
				})
				[
					SNew(SImage)
					.ColorAndOpacity(FSlateColor::UseForeground())
					.Image_Lambda([this]()
					{
						const TSharedPtr<FAnimParityScrubState> State = ScrubState.Pin();
						const FPinnedBones* const Pinned = State ? State->PinnedBones.Find(SubjectId) : nullptr;
						return FAppStyle::GetBrush(Pinned && Pinned->IsPinned(Row->BoneIndex) ? "Icons.Pinned" : "Icons.Unpinned");
					})
				];
		}

		if (InColumnName == Private::BoneColumn)
		{
			return SNew(STextBlock)
				.Text(FText::FromName(Row->Name))
				.Font(Row->bStartsHere ? FAppStyle::GetFontStyle("NormalFontBold") : FAppStyle::GetFontStyle("NormalFont"))
				.ColorAndOpacity(Row->bStartsHere ? FStyleColors::AccentOrange : FStyleColors::Foreground)
				.ToolTipText(Row->bStartsHere ? LOCTEXT("StartsHereTip", "The difference starts at this bone: its own local error is large.") : FText::GetEmpty());
		}

		return SNew(STextBlock)
			.Justification(ETextJustify::Right)
			.Text(Private::FormatValue(Private::GetColumnValue(*Row, InColumnName)));
	}

private:
	TSharedPtr<FAnimParityBoneRow> Row;
	uint64 SubjectId = 0;
	TWeakPtr<FAnimParityScrubState> ScrubState;
};

void SAnimParityFrameDetails::Construct(const FArguments& InArgs, const FDetailsContext& InContext)
{
	SubjectId = InContext.SubjectId;
	ScrubState = InContext.ScrubState;
	SortColumn = Private::GetFocusColumn(InArgs._FocusMetric);
	const FString InitialInclude = InArgs._FocusBone.IsNone() ? FString() : InArgs._FocusBone.ToString();
	IncludeTerms = Private::ParseFilterTerms(InitialInclude);

	RegisterActiveTimer(Private::RefreshIntervalSeconds, FWidgetActiveTimerDelegate::CreateSP(this, &SAnimParityFrameDetails::Refresh));

	auto MakeColumn = [this](FName InColumn, const FText& InLabel, const FText& InToolTip, float InFill)
	{
		return SHeaderRow::Column(InColumn)
			.DefaultLabel(InLabel)
			.DefaultTooltip(InToolTip)
			.FillWidth(InFill)
			.HAlignHeader(HAlign_Right)
			.HAlignCell(HAlign_Right)
			.SortMode(this, &SAnimParityFrameDetails::GetSortMode, InColumn)
			.OnSort(this, &SAnimParityFrameDetails::OnSortModeChanged);
	};

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Font(FAppStyle::GetFontStyle("SmallFont"))
			.Text_Lambda([this]() { return FrameText; })
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f, 0.0f, 4.0f, 4.0f)
		[
			SNew(SCheckBox)
			.ToolTipText(LOCTEXT("WholeSkeletonTip", "Select a bone to draw it and its parents in the viewport, colored by local error. This draws every bone the include and exclude filters leave in instead."))
			.IsChecked_Lambda([this]()
			{
				const TSharedPtr<FAnimParityScrubState> State = ScrubState.Pin();
				return State && State->bDrawWholeSkeleton ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this](ECheckBoxState InState)
			{
				if (const TSharedPtr<FAnimParityScrubState> State = ScrubState.Pin())
				{
					State->bDrawWholeSkeleton = InState == ECheckBoxState::Checked;
					++State->Version;
				}
			})
			[
				SNew(STextBlock).Text(LOCTEXT("WholeSkeleton", "Draw every bone left by the filters, not just the selected bone's parents"))
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f, 0.0f, 4.0f, 4.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(0.0f, 0.0f, 2.0f, 0.0f)
			[
				SNew(SSearchBox)
				.HintText(LOCTEXT("IncludeHint", "Include, e.g. thigh calf foot"))
				.ToolTipText(LOCTEXT("IncludeTip", "Shows bones whose name contains any of these terms. Separate terms with spaces or commas."))
				.InitialText(FText::FromString(InitialInclude))
				.OnTextChanged_Lambda([this](const FText& InText)
				{
					IncludeTerms = Private::ParseFilterTerms(InText.ToString());
					ApplyFilterAndSort();
				})
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(2.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SSearchBox)
				.HintText(LOCTEXT("ExcludeHint", "Exclude, e.g. ik twist"))
				.ToolTipText(LOCTEXT("ExcludeTip", "Hides bones whose name contains any of these terms. Separate terms with spaces or commas."))
				.OnTextChanged_Lambda([this](const FText& InText)
				{
					ExcludeTerms = Private::ParseFilterTerms(InText.ToString());
					ApplyFilterAndSort();
				})
			]
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SAssignNew(ListView, SListView<FBoneRowPtr>)
			.ListItemsSource(&VisibleRows)
			.SelectionMode(ESelectionMode::Single)
			.OnGenerateRow(this, &SAnimParityFrameDetails::GenerateRow)
			.OnSelectionChanged(this, &SAnimParityFrameDetails::OnRowSelected)
			.HeaderRow
			(
				SNew(SHeaderRow)
				+ SHeaderRow::Column(Private::PinColumn)
				.DefaultLabel(FText::GetEmpty())
				.FixedWidth(24.0f)
				+ SHeaderRow::Column(Private::BoneColumn)
				.DefaultLabel(LOCTEXT("BoneHeader", "Bone"))
				.DefaultTooltip(LOCTEXT("BoneHeaderTip", "Bones where the difference starts are highlighted."))
				.FillWidth(2.0f)
				.SortMode(this, &SAnimParityFrameDetails::GetSortMode, Private::BoneColumn)
				.OnSort(this, &SAnimParityFrameDetails::OnSortModeChanged)
				+ MakeColumn(Private::LocalColumn, LOCTEXT("LocalHeader", "Local cm"),
					LOCTEXT("LocalHeaderTip", "Marker error of the bone relative to its own parent. Large only where a difference starts."), 1.0f)
				+ MakeColumn(Private::ComponentColumn, LOCTEXT("ComponentHeader", "Component cm"),
					LOCTEXT("ComponentHeaderTip", "Marker error in component space, including everything the bone inherits from its parents."), 1.0f)
				+ MakeColumn(Private::RootRelativeColumn, LOCTEXT("RootRelativeHeader", "Root-rel cm"),
					LOCTEXT("RootRelativeHeaderTip", "Marker error with each pose measured relative to its own root bone, so root placement is left out."), 1.0f)
				+ MakeColumn(Private::RotationColumn, LOCTEXT("RotationHeader", "Rot deg"),
					LOCTEXT("RotationHeaderTip", "Rotation error in component space."), 1.0f)
			)
		]
	];

	// The Rewind Debugger rebuilds this view on selection changes, so it fills straight away.
	RefreshNow();
}

EActiveTimerReturnType SAnimParityFrameDetails::Refresh(double InCurrentTime, float InDeltaTime)
{
	RefreshNow();
	return EActiveTimerReturnType::Continue;
}

void SAnimParityFrameDetails::RefreshNow()
{
	IRewindDebugger* const RewindDebugger = IRewindDebugger::Instance();
	const TraceServices::IAnalysisSession* const Session = RewindDebugger ? RewindDebugger->GetAnalysisSession() : nullptr;
	const FAnimParityProvider* const Provider = Session ? FAnimParityProvider::Find(*Session) : nullptr;
	if (Provider == nullptr)
	{
		return;
	}

	const double ScrubTime = RewindDebugger->CurrentTraceTime();
	const double AnalyzedDuration = GetAnalyzedDuration(*Session);
	if (ScrubTime == LastScrubTime && AnalyzedDuration == LastAnalyzedDuration)
	{
		return;
	}
	LastScrubTime = ScrubTime;
	LastAnalyzedDuration = AnalyzedDuration;

	TraceServices::FFrame Frame;
	FAnimParityFrameResult Result;
	bool bFound = false;
	if (FindGameFrame(*Session, ScrubTime, Frame))
	{
		TraceServices::FProviderReadScopeLock ProviderReadScope(*Provider);
		bFound = Provider->FindFrameResult(SubjectId, Frame.StartTime, Frame.EndTime, Result);
	}

	if (!bFound || !Result.bPaired || Result.Pose.bHasNaN)
	{
		if (!bFound)
		{
			FrameText = LOCTEXT("NoFrame", "No comparison frame at this time.");
		}
		else if (!Result.bPaired)
		{
			FrameText = FText::Format(LOCTEXT("FrameUnpaired", "Frame {0}: only one side traced a pose."), FText::AsNumber(Result.Marker.FrameCounter));
		}
		else
		{
			FrameText = FText::Format(LOCTEXT("FrameNaN", "Frame {0}: a pose holds NaN transforms, so the frame is unmeasured."), FText::AsNumber(Result.Marker.FrameCounter));
		}
		AllRows.Reset();
		ApplyFilterAndSort();
		return;
	}

	if (NamesMeshId != Result.BaselineMeshId)
	{
		BoneNames = GetTracedBoneNames(*Session, Result.BaselineMeshId);
		NamesMeshId = Result.BaselineMeshId;
	}

	FFormatNamedArguments Args;
	Args.Add(TEXT("Frame"), FText::AsNumber(Result.Marker.FrameCounter));
	Args.Add(TEXT("BaselineLod"), FText::AsNumber(Result.Marker.BaselineLod));
	Args.Add(TEXT("CandidateLod"), FText::AsNumber(Result.Marker.CandidateLod));
	Args.Add(TEXT("RootOffset"), Private::FormatValue(Result.Pose.RootOffsetTranslationCm));
	Args.Add(TEXT("RootRotation"), Private::FormatValue(Result.Pose.RootOffsetRotationDegrees));
	FrameText = FText::Format(LOCTEXT("FrameInfo", "Frame {Frame}, LOD {BaselineLod} / {CandidateLod}. Root offset {RootOffset} cm, {RootRotation} deg."), Args);
	if (!Result.Pose.bHasLocalSpace)
	{
		FrameText = FText::Format(LOCTEXT("FrameNoHierarchy", "{0} The recording has no bone hierarchy, so local errors are not available."), FrameText);
	}

	RebuildRows(Result);
}

void SAnimParityFrameDetails::RebuildRows(const FAnimParityFrameResult& InResult)
{
	TArray<int32> SourceBones;
	FindSourceBones(InResult.Pose, SourceBones);

	AllRows.Reset(InResult.Pose.Bones.Num());
	for (int32 BoneIndex = 0; BoneIndex < InResult.Pose.Bones.Num(); ++BoneIndex)
	{
		FBoneRowPtr Row = MakeShared<FAnimParityBoneRow>();
		Row->BoneIndex = BoneIndex;
		Row->Name = BoneNames.IsValidIndex(BoneIndex) ? BoneNames[BoneIndex] : FName(*FString::Printf(TEXT("Bone %d"), BoneIndex));
		Row->Divergence = InResult.Pose.Bones[BoneIndex];
		Row->bStartsHere = SourceBones.Contains(BoneIndex);
		AllRows.Add(MoveTemp(Row));
	}

	if (!InResult.Pose.bHasLocalSpace && SortColumn == Private::LocalColumn)
	{
		SortColumn = Private::ComponentColumn;
	}
	ApplyFilterAndSort();
}

void SAnimParityFrameDetails::ApplyFilterAndSort()
{
	VisibleRows.Reset();
	for (const FBoneRowPtr& Row : AllRows)
	{
		const FString Name = Row->Name.ToString();
		const bool bIncluded = IncludeTerms.IsEmpty() || Private::MatchesAnyTerm(Name, IncludeTerms);
		if (bIncluded && !Private::MatchesAnyTerm(Name, ExcludeTerms))
		{
			VisibleRows.Add(Row);
		}
	}

	const bool bAscending = SortMode == EColumnSortMode::Ascending;
	if (SortColumn == Private::BoneColumn)
	{
		VisibleRows.Sort([bAscending](const FBoneRowPtr& InA, const FBoneRowPtr& InB)
		{
			return bAscending ? InA->BoneIndex < InB->BoneIndex : InA->BoneIndex > InB->BoneIndex;
		});
	}
	else
	{
		const FName Column = SortColumn;
		VisibleRows.Sort([bAscending, Column](const FBoneRowPtr& InA, const FBoneRowPtr& InB)
		{
			const float ValueA = Private::GetColumnValue(*InA, Column);
			const float ValueB = Private::GetColumnValue(*InB, Column);
			return bAscending ? ValueA < ValueB : ValueA > ValueB;
		});
	}

	if (const TSharedPtr<FAnimParityScrubState> State = ScrubState.Pin())
	{
		const bool bFilterActive = !IncludeTerms.IsEmpty() || !ExcludeTerms.IsEmpty();
		TArray<int32> FilteredBones;
		if (bFilterActive)
		{
			for (const FBoneRowPtr& Row : VisibleRows)
			{
				FilteredBones.Add(Row->BoneIndex);
			}
			FilteredBones.Sort();
		}

		if (State->FilterSubjectId != SubjectId || State->bFilterActive != bFilterActive || State->FilteredBones != FilteredBones)
		{
			State->FilterSubjectId = SubjectId;
			State->bFilterActive = bFilterActive;
			State->FilteredBones = MoveTemp(FilteredBones);
			++State->Version;
		}
	}

	if (ListView)
	{
		ListView->RequestListRefresh();

		// Rows are rebuilt every scrub, so the selected bone is selected again on its new row.
		const TSharedPtr<FAnimParityScrubState> State = ScrubState.Pin();
		if (State && State->SelectedSubjectId == SubjectId)
		{
			const int32 SelectedBone = State->SelectedBone;
			if (const FBoneRowPtr* const Row = VisibleRows.FindByPredicate([SelectedBone](const FBoneRowPtr& InRow) { return InRow->BoneIndex == SelectedBone; }))
			{
				ListView->SetSelection(*Row, ESelectInfo::Direct);
			}
		}
	}
}

void SAnimParityFrameDetails::OnRowSelected(FBoneRowPtr InRow, ESelectInfo::Type InSelectInfo)
{
	// Direct selection changes come from the row rebuild.
	const TSharedPtr<FAnimParityScrubState> State = ScrubState.Pin();
	if (State == nullptr || InSelectInfo == ESelectInfo::Direct)
	{
		return;
	}

	State->SelectedSubjectId = InRow ? SubjectId : 0;
	State->SelectedBone = InRow ? InRow->BoneIndex : INDEX_NONE;
	++State->Version;
}

TSharedRef<ITableRow> SAnimParityFrameDetails::GenerateRow(FBoneRowPtr InRow, const TSharedRef<STableViewBase>& InOwnerTable)
{
	return SNew(SAnimParityBoneTableRow, InOwnerTable, InRow, SubjectId, ScrubState);
}

EColumnSortMode::Type SAnimParityFrameDetails::GetSortMode(FName InColumn) const
{
	return InColumn == SortColumn ? SortMode : EColumnSortMode::None;
}

void SAnimParityFrameDetails::OnSortModeChanged(EColumnSortPriority::Type InPriority, const FName& InColumn, EColumnSortMode::Type InMode)
{
	SortColumn = InColumn;
	SortMode = InMode;
	ApplyFilterAndSort();
}

} // namespace UE::AnimParity::Editor

#undef LOCTEXT_NAMESPACE

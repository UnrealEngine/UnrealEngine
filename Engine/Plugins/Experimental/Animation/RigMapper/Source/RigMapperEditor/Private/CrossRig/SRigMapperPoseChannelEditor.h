// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Views/SListView.h"

class FRigMapperPoseAuthoringViewModel;

/** Live authoring controls. Rows retain names, never pointers into the replaceable channel arrays. */
class SRigMapperPoseChannelEditor : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SRigMapperPoseChannelEditor)
	{
	}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FRigMapperPoseAuthoringViewModel>& InViewModel, bool bInSource);
	void RefreshChannels();

	/**
	 * Drops the sampled frozen-pose baseline. Required when the session replaces a side's frozen
	 * pose out from under this widget (Load Session, example recall): the baseline then describes a
	 * different pose, and comparing against it could silence the replace-edits confirmation. After
	 * invalidation HasFrozenFrameEdits takes the conservative always-confirm path until the next
	 * Freeze and Edit.
	 */
	void InvalidateFrameBaseline();

private:
	enum class EChannelFilter : uint8
	{
		All,
		Included,
		Modified
	};

	TSharedRef<ITableRow> GenerateChannelRow(TSharedPtr<FString> InName, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<SWidget> MakeFilter(const FText& Label, EChannelFilter Filter);
	void RebuildChannelList();
	void SearchChanged(const FText& InText);
	void FilterChanged(ECheckBoxState InState, EChannelFilter InFilter);
	ECheckBoxState GetFilterState(EChannelFilter InFilter) const;
	ECheckBoxState GetIncluded(FString InName) const;
	void InclusionChanged(ECheckBoxState InState, FString InName);
	double GetChannelValue(FString InName) const;
	TOptional<double> GetSliderMinimum(FString InName) const;
	TOptional<double> GetSliderMaximum(FString InName) const;
	bool IsChannelEditable(FString InName) const;
	FText GetChannelTooltip(FString InName) const;
	void ChannelValueChanged(double InValue, FString InName);
	void ChannelValueCommitted(double InValue, ETextCommit::Type CommitType, FString InName);
	void ChannelSliderFinished(double InValue);
	double GetMixerWeight(FString InName) const;
	void MixerWeightChanged(double InValue, FString InName);
	EVisibility GetMixerVisibility() const;
	EVisibility GetAnimationVisibility() const;
	bool CanEditPose() const;
	bool CanFreezeFrame() const;
	FText GetCounts() const;
	FReply ResetChannels(bool bIncludedOnly);
	FReply IncludeShown(bool bInclude);
	double GetDraftFrameTime() const;
	void DraftFrameTimeChanged(double InValue);
	FReply SampleFrame();
	FReply FreezeFrame();
	void CaptureFrameBaseline();
	bool HasFrozenFrameEdits() const;

	TSharedPtr<FRigMapperPoseAuthoringViewModel> ViewModel;
	TSharedPtr<SListView<TSharedPtr<FString>>> ChannelList;
	TArray<TSharedPtr<FString>> ShownChannels;
	TMap<FString, double> FrameBaseline;
	FString SearchText;
	EChannelFilter ActiveFilter = EChannelFilter::All;
	double DraftFrameTime = 0.0;
	bool bSource = false;
	bool bHasFrameBaseline = false;
	bool bHasDraftFrameTime = false;
};

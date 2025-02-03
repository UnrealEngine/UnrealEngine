// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaSequencer.h"
#include "AvaStaggerToolSettings.h"
#include "Commands/AvaSequencerAction.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainersFwd.h"
#include "ISequencer.h"
#include "MVVM/ViewModelPtr.h"
#include "Math/Range.h"
#include "Misc/FrameNumber.h"
#include "SequencerCoreFwd.h"

class SAvaStaggerTool;
class SWindow;
class UAvaStaggerCurve;

namespace UE::Sequencer
{
	class FChannelModel;
	class FLayerBarModel;
}

class FAvaStaggerTool : public FAvaSequencerAction
{
public:
	explicit FAvaStaggerTool(FAvaSequencer& InOwner);
	virtual ~FAvaStaggerTool();

	TObjectPtr<UAvaSequencerStaggerSettings> GetSettings() const;

	bool HasValidSelection() const;

	bool IsLayerBarSelection() const;
	bool IsKeyFrameSelection() const;

	int32 GetSelectionCount() const;

	void Stagger();

	bool IsAutoAppying() const;

	void OnSequencerSelectionChanged();

	bool CanAlignToPlayhead() const;
	void AlignToPlayhead();

	void CloseToolWindow();

private:
	struct FStaggerLayerBarElement
	{
		explicit FStaggerLayerBarElement(UE::Sequencer::TViewModelPtr<UE::Sequencer::FLayerBarModel> InLayerBarModel);

		UE::Sequencer::TViewModelPtr<UE::Sequencer::FLayerBarModel> LayerBarModel;
		FFrameNumber OriginalFrame;
		FFrameNumber LastOffset;
	};

	struct FStaggerKeyFrameElement
	{
		explicit FStaggerKeyFrameElement(UE::Sequencer::TViewModelPtr<UE::Sequencer::FChannelModel> InKeyChannelModel
			, FKeyHandle InKeyHandle, FFrameNumber InOriginalFrame = 0);

		UE::Sequencer::TViewModelPtr<UE::Sequencer::FChannelModel> KeyChannelModel;
		FKeyHandle KeyHandle;
		FFrameNumber OriginalFrame;
	};

	//~ Begin FAvaSequencerAction
	virtual void MapAction(const TSharedRef<FUICommandList>& InCommandList) override;
	virtual void OnSequencerClosed() override;
	//~ End FAvaSequencerAction

	bool CanExecute() const;
	void Execute();

	void BindToSequencerSelectionChange();
	void UnbindToSequencerSelectionChange();

	void OnResetToDefaults();
	void OnSettingChange(const FName InPropertyName);
	void OnApply();

	FFrameNumber ConvertTime(FFrameTime InSourceTime) const;

	template<typename InElementType>
	FFrameNumber GetStartPosition(const TArray<InElementType>& InElements) const
	{
		FFrameNumber OutFrameNumber;

		switch (Settings->ToolOptions.StartPosition)
		{
		case EAvaSequencerStaggerStartPosition::FirstSelected:
			if (!InElements.IsEmpty())
			{
				OutFrameNumber = InElements[0].OriginalFrame;
			}
			break;

		case EAvaSequencerStaggerStartPosition::FirstInTimeline:
			FindFirstFrameInTimeline(InElements, OutFrameNumber);
			break;

		case EAvaSequencerStaggerStartPosition::Playhead:
			OutFrameNumber = Owner.GetSequencer()->GetGlobalTime().Time.FrameNumber;
			break;

		case EAvaSequencerStaggerStartPosition::PlaybackRange:
			OutFrameNumber = Owner.GetSequencer()->GetPlaybackRange().GetLowerBoundValue();
			break;

		case EAvaSequencerStaggerStartPosition::SelectionRange:
			OutFrameNumber = Owner.GetSequencer()->GetSelectionRange().GetLowerBoundValue();
			break;
		}

		OutFrameNumber += ConvertTime(Settings->ToolOptions.Shift);

		return OutFrameNumber;
	}

	TRange<FFrameNumber> GetOperationRange(const EAvaSequencerStaggerRange InRange) const;

	FFrameNumber GetInterval(const FFrameNumber InRangeSize, const int32 InElementCount, const FFrameNumber InElementSize = 0) const;

	FFrameNumber GetLayerBarOperationOffset(const UE::Sequencer::TViewModelPtr<UE::Sequencer::FLayerBarModel>& InLayerBarModel) const;

	static FFrameNumber CalculateLayerBarFrameSpan(const TArray<FStaggerLayerBarElement>& InStaggerElements, const int32 InStopIndex = INDEX_NONE);

	void CacheOriginalElements();

	FFrameNumber FindFirstLayerBarStaggerPoint() const;
	FFrameNumber FindFirstKeyframeStaggerPoint() const;

	TArray<UE::Sequencer::TViewModelPtr<UE::Sequencer::FLayerBarModel>> GatherAllSelectedLayerBars() const;

	TArray<FStaggerLayerBarElement> GatherSelectionLayerBarElements() const;
	TArray<FStaggerKeyFrameElement> GatherSelectionKeyFrameElements() const;

	FFrameNumber CalculateLocalCurveOffset(const float InCurveTime, const TRange<FFrameNumber>& InRange) const;

	FFrameNumber FindNextStaggerLocation(const FStaggerLayerBarElement& InElement
		, const int32 InElementIndex
		, const FFrameNumber InFirstFrame
		, const FFrameNumber InCurrentFrame) const;
	FFrameNumber FindNextStaggerLocation(const FStaggerKeyFrameElement& InElement
		, const int32 InElementIndex
		, const FFrameNumber InFirstFrame
		, const FFrameNumber InCurrentFrame) const;

	void StaggerLayers();
    void StaggerKeyFrames();

	static void SetKeyFrameElementTime(const FStaggerKeyFrameElement& InElement, const FFrameNumber InKeyTime);

	template<typename InElementType>
	static void FindFirstFrameInTimeline(const TArray<InElementType>& InElements, FFrameNumber& OutFrame)
	{
		bool bFound = false;
		for (const InElementType& Element : InElements)
		{
			if (!bFound || Element.OriginalFrame < OutFrame)
			{
				OutFrame = Element.OriginalFrame;
				bFound = true;
			}
		}
	}

	TSharedPtr<SWindow> ToolWindow;

	TSharedPtr<SAvaStaggerTool> ToolWidget;

	TStrongObjectPtr<UAvaSequencerStaggerSettings> Settings;

	// Cached values at the start of auto-updating
	TArray<FStaggerLayerBarElement> OriginalLayerBarElements;
	TArray<FStaggerKeyFrameElement> OriginalKeyFrameElements;

	int32 CachedLayerBarCount = 0;
	int32 CachedKeyframeCount = 0;

	TRange<FFrameNumber> CachedRange;
	FFrameNumber CachedRangeSize = 0;
	FFrameNumber CachedInterval = 0;
	FFrameNumber CachedShiftFrames = 0;

	FRandomStream RandomStream;
};

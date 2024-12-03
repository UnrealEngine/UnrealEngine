// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaStaggerTool.h"
#include "AvaSequencer.h"
#include "Channels/MovieSceneChannel.h"
#include "Commands/AvaSequencerCommands.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "IKeyArea.h"
#include "ISequencer.h"
#include "Kismet/KismetMathLibrary.h"
#include "Misc/FrameTime.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/ChannelModel.h"
#include "MVVM/ViewModels/LayerBarModel.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "ScopedTransaction.h"
#include "Widgets/SAvaStaggerTool.h"

using namespace UE::Sequencer;

#define LOCTEXT_NAMESPACE "AvaSequencerStagger"

FAvaStaggerTool::FStaggerLayerBarElement::FStaggerLayerBarElement(TViewModelPtr<FLayerBarModel> InLayerBarModel)
	: LayerBarModel(MoveTemp(InLayerBarModel))
{
	const TRange<FFrameNumber> ComputedRange = LayerBarModel->ComputeRange();
	OriginalFrame = ComputedRange.GetLowerBoundValue();
}

FAvaStaggerTool::FStaggerKeyFrameElement::FStaggerKeyFrameElement(TViewModelPtr<FChannelModel> InKeyChannelModel
	, FKeyHandle InKeyHandle, FFrameNumber InOriginalFrame)
	: KeyChannelModel(MoveTemp(InKeyChannelModel))
	, KeyHandle(MoveTemp(InKeyHandle))
	, OriginalFrame(MoveTemp(InOriginalFrame))
{
}

FAvaStaggerTool::FAvaStaggerTool(FAvaSequencer& InOwner)
	: FAvaSequencerAction(InOwner)
{
	Settings.Reset(NewObject<UAvaSequencerStaggerSettings>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional));

	OnResetToDefaults();
}

FAvaStaggerTool::~FAvaStaggerTool()
{
	CloseToolWindow();
}

TObjectPtr<UAvaSequencerStaggerSettings> FAvaStaggerTool::GetSettings() const
{
	return Settings.Get();
}

void FAvaStaggerTool::MapAction(const TSharedRef<FUICommandList>& InCommandList)
{
	InCommandList->MapAction(FAvaSequencerCommands::Get().OpenStaggerTool
		, FExecuteAction::CreateSP(this, &FAvaStaggerTool::Execute)
		, FCanExecuteAction::CreateSP(this, &FAvaStaggerTool::CanExecute));
}

void FAvaStaggerTool::OnSequencerClosed()
{
	CloseToolWindow();
}

bool FAvaStaggerTool::CanExecute() const
{
	return true;
}

void FAvaStaggerTool::Execute()
{
	if (ToolWindow.IsValid())
	{
		ToolWindow->BringToFront();
		return;
	}

	CacheOriginalElements();

	ToolWindow =
		SNew(SWindow)
		.Title(LOCTEXT("StaggerToolDialogTitle", "Stagger Tool"))
		.SizingRule(ESizingRule::Autosized)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		.Content()
		[
			SAssignNew(ToolWidget, SAvaStaggerTool, SharedThis(this))
			.OnResetToDefaults(this, &FAvaStaggerTool::OnResetToDefaults)
			.OnSettingChange(this, &FAvaStaggerTool::OnSettingChange)
			.OnApply(this, &FAvaStaggerTool::OnApply)
		];

	ToolWindow->SetOnWindowClosed(FOnWindowClosed::CreateLambda([this](const TSharedRef<SWindow>&)
		{
			ToolWindow.Reset();
			ToolWindow = nullptr;
		}));

	const TSharedPtr<SWindow> ParentWindow = FSlateApplication::Get().FindBestParentWindowForDialogs(Owner.GetSequencer()->GetSequencerWidget());
	if (ParentWindow.IsValid())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(ToolWindow.ToSharedRef(), ParentWindow.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(ToolWindow.ToSharedRef());
	}

	BindToSequencerSelectionChange();
}

void FAvaStaggerTool::BindToSequencerSelectionChange()
{
	const TSharedRef<ISequencer> Sequencer = Owner.GetSequencer();
	if (const TSharedPtr<FSequencerEditorViewModel> ViewModel = Sequencer->GetViewModel())
	{
		if (const TSharedPtr<FSequencerSelection> Selection = ViewModel->GetSelection())
		{
			Selection->OnChanged.AddSP(this, &FAvaStaggerTool::OnSequencerSelectionChanged);
		}
	}
}

void FAvaStaggerTool::UnbindToSequencerSelectionChange()
{
	const TSharedRef<ISequencer> Sequencer = Owner.GetSequencer();
	if (const TSharedPtr<FSequencerEditorViewModel> ViewModel = Sequencer->GetViewModel())
	{
		if (const TSharedPtr<FSequencerSelection> Selection = ViewModel->GetSelection())
		{
			Selection->OnChanged.RemoveAll(this);
		}
	}
}

void FAvaStaggerTool::OnResetToDefaults()
{
	Settings->ResetToolOptions();
}

void FAvaStaggerTool::OnSettingChange(const FName InPropertyName)
{
	if (InPropertyName == GET_MEMBER_NAME_CHECKED(UAvaSequencerStaggerSettings, bAutoApply)
		&& !Settings->bAutoApply)
	{
		return;
	}

	if (Settings->bAutoApply)
	{
		OnApply();
	}
}

void FAvaStaggerTool::OnApply()
{
	Stagger();
}

void FAvaStaggerTool::OnSequencerSelectionChanged()
{
	CacheOriginalElements();

	if (Settings->bAutoApply)
	{
		OnApply();
	}
}

void FAvaStaggerTool::CloseToolWindow()
{
	if (ToolWindow.IsValid())
	{
		ToolWindow->RequestDestroyWindow();
		ToolWindow.Reset();
		ToolWindow = nullptr;
	}
}

bool FAvaStaggerTool::HasValidSelection() const
{
	return IsLayerBarSelection() || IsKeyFrameSelection();
}

bool FAvaStaggerTool::IsLayerBarSelection() const
{
	return OriginalLayerBarElements.Num() > 1 && OriginalKeyFrameElements.Num() == 0;
}

bool FAvaStaggerTool::IsKeyFrameSelection() const
{
	return OriginalKeyFrameElements.Num() > 1 && OriginalLayerBarElements.Num() == 0;
}

int32 FAvaStaggerTool::GetSelectionCount() const
{
	if (IsLayerBarSelection())
	{
		return OriginalLayerBarElements.Num();
	}

	if (IsKeyFrameSelection())
	{
		return OriginalKeyFrameElements.Num();
	}

	return 0;
}

FFrameNumber FAvaStaggerTool::ConvertTime(FFrameTime InSourceTime) const
{
	const TSharedRef<ISequencer> Sequencer = Owner.GetSequencer();
	const FFrameRate FocusedDisplayRate = Sequencer->GetFocusedDisplayRate();
	const FFrameRate FocusedTickResolution = Sequencer->GetFocusedTickResolution();
	return ConvertFrameTime(InSourceTime, FocusedDisplayRate, FocusedTickResolution).RoundToFrame();
}

TRange<FFrameNumber> FAvaStaggerTool::GetOperationRange(const EAvaSequencerStaggerRange InRange) const
{
	const TSharedRef<ISequencer> Sequencer = Owner.GetSequencer();

	switch (InRange)
	{
	default:
	case EAvaSequencerStaggerRange::Playback:
		return Sequencer->GetPlaybackRange();

	case EAvaSequencerStaggerRange::Selection:
		return Sequencer->GetSelectionRange();

	case EAvaSequencerStaggerRange::Custom:
		const FFrameNumber MaxRange = ConvertTime(Settings->ToolOptions.CustomRange);
		return TRange<FFrameNumber>(0, MaxRange);
	}
}

FFrameNumber FAvaStaggerTool::GetInterval(const FFrameNumber InRangeSize, const int32 InElementCount, const FFrameNumber InElementSize) const
{
	switch (Settings->ToolOptions.Distribution)
	{
	default:
	case EAvaSequencerStaggerDistribution::Increment:
	case EAvaSequencerStaggerDistribution::Decrement:
		{
			FFrameNumber Interval = ConvertTime(Settings->ToolOptions.Interval);
			if (Settings->ToolOptions.Distribution == EAvaSequencerStaggerDistribution::Decrement)
			{
				Interval = Interval * -1;
			}
			return Settings->ToolOptions.bUseCurve && InElementSize.Value != 0 ? InElementSize : Interval;
		}

	case EAvaSequencerStaggerDistribution::Range:
		return InRangeSize.Value / InElementCount;

	case EAvaSequencerStaggerDistribution::Random:
		FRandomStream Stream(Settings->ToolOptions.RandomSeed);
		if (InElementSize > InRangeSize.Value)
		{
			return Stream.RandRange(0, InRangeSize.Value);
		}
		return Stream.RandRange(0, (InRangeSize - InElementSize).Value);
	}
}

FFrameNumber FAvaStaggerTool::CalculateLayerBarFrameSpan(const TArray<FStaggerLayerBarElement>& InStaggerElements, const int32 InStopIndex)
{
	FFrameNumber OutFrame;
	for (int32 Index = 0; Index < InStaggerElements.Num(); ++Index)
	{
		if (Index == InStopIndex)
		{
			break;
		}
		OutFrame += InStaggerElements[Index].LayerBarModel->ComputeRange().Size<FFrameNumber>();
	}
	return MoveTemp(OutFrame);
}

FFrameNumber FAvaStaggerTool::GetLayerBarOperationOffset(const TViewModelPtr<FLayerBarModel>& InLayerBarModel) const
{
	const TRange<FFrameNumber> Range = InLayerBarModel->ComputeRange();
	const FFrameNumber RangeSize = Range.Size<FFrameNumber>();
	const float LayerBarPosition = Settings->ToolOptions.OperationPoint * RangeSize.Value;
	return FMath::FloorToInt32(LayerBarPosition);
}

void FAvaStaggerTool::CacheOriginalElements()
{
	const TSharedPtr<FSequencerSelection> SequencerSelection = GetSequencerSelection();
	if (!SequencerSelection.IsValid())
	{
		return;
	}

	const int32 OutlinerCount = SequencerSelection->Outliner.Num();
	const int32 TrackAreaCount = SequencerSelection->TrackArea.Num();
	const int32 KeyFrameCount = SequencerSelection->KeySelection.Num();

	OriginalLayerBarElements.Empty();
	OriginalKeyFrameElements.Empty();

	if ((OutlinerCount > 1 && TrackAreaCount == 0 && KeyFrameCount == 0)
		|| (OutlinerCount <= 1 && TrackAreaCount > 1 && KeyFrameCount == 0))
	{
		OriginalLayerBarElements = GatherSelectionLayerBarElements();
	}
	else if (OutlinerCount == 0 && TrackAreaCount == 0 && KeyFrameCount > 1)
	{
		OriginalKeyFrameElements = GatherSelectionKeyFrameElements();
	}
}

FFrameNumber FAvaStaggerTool::FindFirstStaggerPoint(const TArrayView<FStaggerLayerBarElement>& InStaggerElements, const TRange<FFrameNumber>& InRange) const
{
	FFrameNumber OutFrameNumber;

	switch (Settings->ToolOptions.Distribution)
	{
	case EAvaSequencerStaggerDistribution::Increment:
		break;

	case EAvaSequencerStaggerDistribution::Decrement:
		break;

	case EAvaSequencerStaggerDistribution::Range:
		switch (Settings->ToolOptions.Range)
		{
		case EAvaSequencerStaggerRange::Playback:
			OutFrameNumber = Owner.GetSequencer()->GetPlaybackRange().GetLowerBoundValue();
			OutFrameNumber += ConvertTime(Settings->ToolOptions.Shift);
			return MoveTemp(OutFrameNumber);

		case EAvaSequencerStaggerRange::Selection:
			OutFrameNumber = Owner.GetSequencer()->GetSelectionRange().GetLowerBoundValue();
			OutFrameNumber += ConvertTime(Settings->ToolOptions.Shift);
			return MoveTemp(OutFrameNumber);

		case EAvaSequencerStaggerRange::Custom:
			break;
		}
		break;

	case EAvaSequencerStaggerDistribution::Random:
		const int32 OriginalElementCount = OriginalLayerBarElements.Num();
		if (OriginalElementCount > 1)
		{
			const TRange<FFrameNumber> Range = GetOperationRange(Settings->ToolOptions.Range);
			const FFrameNumber RangeSize = Range.Size<FFrameNumber>();
			const FFrameNumber ElementSize = OriginalLayerBarElements[0].LayerBarModel->ComputeRange().Size<FFrameNumber>();
			OutFrameNumber = GetInterval(RangeSize, OriginalElementCount, ElementSize);
		}
		break;
	}

	switch (Settings->ToolOptions.StartPosition)
	{
	case EAvaSequencerStaggerStartPosition::FirstSelected:
		if (!InStaggerElements.IsEmpty())
		{
			OutFrameNumber = InStaggerElements[0].OriginalFrame;
		}
		break;

	case EAvaSequencerStaggerStartPosition::FirstInTimeline:
		FindFirstFrameInTimeline(InStaggerElements, OutFrameNumber);
		break;

	case EAvaSequencerStaggerStartPosition::Playhead:
		const TSharedRef<ISequencer> Sequencer = Owner.GetSequencer();
		OutFrameNumber = Sequencer->GetGlobalTime().Time.FrameNumber;
		break;
	}

	if (IsLayerBarSelection())
	{
		if (Settings->ToolOptions.Distribution == EAvaSequencerStaggerDistribution::Random)
		{
			const int32 OriginalElementCount = OriginalLayerBarElements.Num();
			if (OriginalElementCount > 1)
			{
				const TRange<FFrameNumber> Range = GetOperationRange(Settings->ToolOptions.Range);
				const FFrameNumber RangeSize = Range.Size<FFrameNumber>();
				const FFrameNumber ElementSize = OriginalLayerBarElements[0].LayerBarModel->ComputeRange().Size<FFrameNumber>();
				OutFrameNumber += GetInterval(RangeSize, OriginalElementCount, ElementSize);
			}
		}
	}

	OutFrameNumber += ConvertTime(Settings->ToolOptions.Shift);

	return MoveTemp(OutFrameNumber);
}

FFrameNumber FAvaStaggerTool::FindFirstStaggerPoint(const TArrayView<FStaggerKeyFrameElement>& InStaggerElements, const TRange<FFrameNumber>& InRange) const
{
	FFrameNumber OutFrameNumber;

	switch (Settings->ToolOptions.StartPosition)
	{
	case EAvaSequencerStaggerStartPosition::FirstSelected:
		if (!InStaggerElements.IsEmpty())
		{
			OutFrameNumber = InStaggerElements[0].OriginalFrame;
		}
		break;

	case EAvaSequencerStaggerStartPosition::FirstInTimeline:
		FindFirstFrameInTimeline(InStaggerElements, OutFrameNumber);
		break;

	case EAvaSequencerStaggerStartPosition::Playhead:
		const TSharedRef<ISequencer> Sequencer = Owner.GetSequencer();
		OutFrameNumber = Sequencer->GetGlobalTime().Time.FrameNumber;
		break;
	}

	return OutFrameNumber;
}

TArray<TViewModelPtr<FLayerBarModel>> FAvaStaggerTool::GatherAllSelectedLayerBars() const
{
	const TSharedPtr<FSequencerSelection> SequencerSelection = GetSequencerSelection();
	if (!SequencerSelection.IsValid())
	{
		return {};
	}

	TArray<TViewModelPtr<FLayerBarModel>> LayerBarModels;

	const int32 OutlinerCount = SequencerSelection->Outliner.Num();
	const int32 TrackAreaCount = SequencerSelection->TrackArea.Num();

	if (OutlinerCount > 1)
	{
		LayerBarModels.Reserve(OutlinerCount);

		for (const FViewModelPtr& ViewModel : SequencerSelection->Outliner)
		{
			const TViewModelPtr<ITrackAreaExtension> Track = ViewModel.ImplicitCast();
			if (!Track.IsValid())
			{
				continue;
			}

			for (const FViewModelPtr& TrackAreaModel : Track->GetTopLevelChildTrackAreaModels())
			{
				if (const TViewModelPtr<FLayerBarModel> LayerBarModel = TrackAreaModel.ImplicitCast())
				{
					if (!LayerBarModels.Contains(LayerBarModel))
					{
						LayerBarModels.Add(LayerBarModel);
					}
				}
			}

			for (const TViewModelPtr<FLayerBarModel>& LayerBarModel : Track->GetTrackAreaModelListAs<FLayerBarModel>())
			{
				if (!LayerBarModels.Contains(LayerBarModel))
				{
					LayerBarModels.Add(LayerBarModel);
				}
			}
		}
	}
	else if (OutlinerCount <= 1 && TrackAreaCount > 0)
	{
		LayerBarModels.Reserve(TrackAreaCount);

		for (const FViewModelPtr& ViewModel : SequencerSelection->TrackArea)
		{
			if (const TViewModelPtr<FLayerBarModel> LayerBarModel = ViewModel.ImplicitCast())
			{
				LayerBarModels.Add(LayerBarModel);
			}
		}
	}

	// Disallow operations on all layer bars that have a descendant that is selected
	for (const TViewModelPtr<FLayerBarModel>& InLayerBarModel : LayerBarModels)
	{
		const TViewModelPtr<IOutlinerExtension> OutlinerExtension = InLayerBarModel->GetLinkedOutlinerItem();
		if (!OutlinerExtension.IsValid())
		{
			continue;
		}

		for (const TViewModelPtr<IOutlinerExtension>& ChildOutlinerExtension : OutlinerExtension.AsModel()->GetDescendantsOfType<IOutlinerExtension>())
		{
			if (SequencerSelection->Outliner.IsSelected(ChildOutlinerExtension))
			{
				return {};
			}
		}
	}

	return LayerBarModels;
}

TArray<FAvaStaggerTool::FStaggerLayerBarElement> FAvaStaggerTool::GatherSelectionLayerBarElements() const
{
	TArray<TViewModelPtr<FLayerBarModel>> LayerBarModels = GatherAllSelectedLayerBars();

	// Compute range and set original frame
	TArray<FStaggerLayerBarElement> OutElements;
	OutElements.Append(MoveTemp(LayerBarModels));

	for (FStaggerLayerBarElement& Element : OutElements)
	{
		Element.OriginalFrame = Element.LayerBarModel->ComputeRange().GetLowerBoundValue();
	}

	return OutElements;
}

TArray<FAvaStaggerTool::FStaggerKeyFrameElement> FAvaStaggerTool::GatherSelectionKeyFrameElements() const
{
	TArray<FStaggerKeyFrameElement> OutElements;

	const TSharedPtr<FSequencerSelection> SequencerSelection = GetSequencerSelection();
	if (!SequencerSelection.IsValid())
	{
		return OutElements;
	}

	// Gather all the selected keyframe handles
	OutElements.Reserve(SequencerSelection->KeySelection.Num());

	for (const FKeyHandle KeyHandle : SequencerSelection->KeySelection)
	{
		if (KeyHandle != FKeyHandle::Invalid())
		{
			if (const TViewModelPtr<FChannelModel> KeyModel = SequencerSelection->KeySelection.GetModelForKey(KeyHandle))
			{
				FFrameNumber KeyFrameNumber;
				KeyModel->GetChannel()->GetKeyTime(KeyHandle, KeyFrameNumber);

				OutElements.Add(FStaggerKeyFrameElement(KeyModel, KeyHandle, KeyFrameNumber));
			}
		}
	}

	return MoveTemp(OutElements);
}

FFrameNumber FAvaStaggerTool::CalculateLocalCurveOffset(const float InCurveTime, const TRange<FFrameNumber>& InRange) const
{
	const FRichCurve* const RichCurve = Settings->ToolOptions.Curve.GetRichCurve();
	if (!RichCurve)
	{
		return FFrameNumber();
	}

	float MinTime = 0.f;
	float MaxTime = 0.f;
	RichCurve->GetTimeRange(MinTime, MaxTime);

	float MinValue = 0.f;
	float MaxValue = 0.f;
	RichCurve->GetValueRange(MinValue, MaxValue);

	const FFrameNumber RangeSize = InRange.Size<FFrameNumber>();

	float AdjustedCurveTime = InCurveTime + Settings->ToolOptions.CurveOffset;
	if (AdjustedCurveTime > 1.f)
	{
		AdjustedCurveTime -= 1.f;
	}
	else if (AdjustedCurveTime < -1.f)
	{
		AdjustedCurveTime += 1.f;
	}

	// Map the 0 - 1 curve time to the min/max of the of the range
	// InCurveTime should be between 0 and 1
	// MinTime should typically be 0, but can be anything the user decides
	// MaxTime should typically be 1, but can be anything the user decides
	const float LocalMappedCurveTime = UKismetMathLibrary::MapRangeClamped(AdjustedCurveTime
		, 0.f, 1.f
		, MinTime, MaxTime);

	const float EvalValue = RichCurve->Eval(LocalMappedCurveTime);

	// Normalize the value and map to range since the value could be anything set by the user
	// (at least until we have a custom graph widget like the Ease Curve Tool to handle this)
	const float LocalFrameOffset = UKismetMathLibrary::MapRangeClamped(EvalValue
		, MinValue, MaxValue
		, 0.f, RangeSize.Value);

	return FMath::RoundToInt32(LocalFrameOffset);
}

FFrameNumber FAvaStaggerTool::FindNextStaggerLocation(const FStaggerLayerBarElement& InElement
	, const int32 InElementIndex
	, const FFrameNumber InFirstFrame
	, const FFrameNumber InCurrentFrame) const
{
	const FRichCurve* const RichCurve = Settings->ToolOptions.Curve.GetRichCurve();
	const FFrameNumber ElementSize = InElement.LayerBarModel->ComputeRange().Size<FFrameNumber>();
	const int32 OriginalElementCount = OriginalLayerBarElements.Num();
	const TRange<FFrameNumber> Range = GetOperationRange(Settings->ToolOptions.Range);
	const FFrameNumber RangeSize = Range.Size<FFrameNumber>();
	const FFrameNumber Interval = GetInterval(RangeSize, OriginalElementCount, ElementSize);

	if (Settings->ToolOptions.bUseCurve)
	{
		if (!RichCurve)
		{
			return InFirstFrame;
		}

		const FFrameNumber FullFrameSpan = CalculateLayerBarFrameSpan(OriginalLayerBarElements);
		const FFrameNumber ElementFrameSpan = CalculateLayerBarFrameSpan(OriginalLayerBarElements, InElementIndex + 1);
		const float ElementStartPercentOfRange = static_cast<float>(ElementFrameSpan.Value) / static_cast<float>(FullFrameSpan.Value);

		if (Settings->ToolOptions.Distribution == EAvaSequencerStaggerDistribution::Increment
			|| Settings->ToolOptions.Distribution == EAvaSequencerStaggerDistribution::Decrement)
		{
			const FFrameNumber LocalCurveOffset = CalculateLocalCurveOffset(ElementStartPercentOfRange, TRange<FFrameNumber>(0, FullFrameSpan));
			return InFirstFrame + LocalCurveOffset + Interval;
		}

		const float CurveStepTime = 1.f / OriginalElementCount;
		const float CurveTime = CurveStepTime * InElementIndex;

		const FFrameNumber LocalCurveOffset = CalculateLocalCurveOffset(CurveTime, Range);
		return InFirstFrame + LocalCurveOffset + Interval;
	}

	if (Settings->ToolOptions.Distribution == EAvaSequencerStaggerDistribution::Random)
	{
		return InFirstFrame + Interval;
	}

	const FFrameNumber LayerBarOperationOffset = GetLayerBarOperationOffset(InElement.LayerBarModel);
	return InCurrentFrame + LayerBarOperationOffset + Interval;
}

FFrameNumber FAvaStaggerTool::FindNextStaggerLocation(const FStaggerKeyFrameElement& InElement
	, const int32 InElementIndex
	, const FFrameNumber InFirstFrame
	, const FFrameNumber InCurrentFrame) const
{
	const FRichCurve* const RichCurve = Settings->ToolOptions.Curve.GetRichCurve();
	const int32 OriginalElementCount = OriginalLayerBarElements.Num();
	const TRange<FFrameNumber> Range = GetOperationRange(Settings->ToolOptions.Range);
	const FFrameNumber RangeSize = Range.Size<FFrameNumber>();
	const FFrameNumber Interval = GetInterval(RangeSize, OriginalElementCount, FFrameNumber());

	if (Settings->ToolOptions.bUseCurve)
	{
		if (!RichCurve)
		{
			return InFirstFrame;
		}

		const float CurveStepTime = 1.f / OriginalElementCount;
		const FFrameNumber NextStaggerFrameNumber = CalculateLocalCurveOffset(CurveStepTime * InElementIndex, Range);

		return InFirstFrame + NextStaggerFrameNumber + Interval;
	}

	if (Settings->ToolOptions.Distribution == EAvaSequencerStaggerDistribution::Random)
	{
		return InFirstFrame + Interval;
	}

	return InCurrentFrame + Interval;
}

void FAvaStaggerTool::Stagger()
{
	if (IsLayerBarSelection())
	{
		// Reset layer bar offsets that were last applied
		for (FStaggerLayerBarElement& Element : OriginalLayerBarElements)
		{
			Element.LayerBarModel->Offset(-Element.LastOffset);
			Element.LastOffset = 0;
		}

		StaggerLayers(OriginalLayerBarElements);
	}
	else if (IsKeyFrameSelection())
	{
		// Reset key frames to their last location
		for (FStaggerKeyFrameElement& Element : OriginalKeyFrameElements)
		{
			SetKeyFrameElementTime(Element, Element.OriginalFrame);
		}

		StaggerKeyFrames(OriginalKeyFrameElements);
	}
}

bool FAvaStaggerTool::IsAutoAppying() const
{
	return Settings->bAutoApply;
}

void FAvaStaggerTool::StaggerLayers(const TArrayView<FStaggerLayerBarElement>& InOriginalElements)
{
	const int32 OriginalElementCount = InOriginalElements.Num();
	if (OriginalElementCount <= 1)
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("StaggerLayers", "Stagger Layers"));

	const TRange<FFrameNumber> Range = GetOperationRange(Settings->ToolOptions.Range);
	const FFrameNumber FirstStaggerPoint = FindFirstStaggerPoint(InOriginalElements, Range);

	FFrameNumber NextStaggerPoint = FirstStaggerPoint;
	int32 CurrentElementNum = 0;
	int32 CurrentGroupNum = 0;

	for (FStaggerLayerBarElement& Element : InOriginalElements)
	{
		Element.LastOffset = NextStaggerPoint - Element.OriginalFrame;
		Element.LayerBarModel->Offset(Element.LastOffset);

		++CurrentGroupNum;

		// Advance stagger point if the count has been reached for the current group
		if (CurrentGroupNum == Settings->ToolOptions.Grouping)
		{
			NextStaggerPoint = FindNextStaggerLocation(Element, CurrentElementNum, FirstStaggerPoint, NextStaggerPoint);

			CurrentGroupNum = 0;
		}

		++CurrentElementNum;
	}
}

void FAvaStaggerTool::StaggerKeyFrames(const TArrayView<FStaggerKeyFrameElement>& InOriginalElements)
{
	const int32 OriginalElementCount = InOriginalElements.Num();
	if (OriginalElementCount <= 1)
	{
		return;
	}

	// Stagger all elements
	FScopedTransaction Transaction(LOCTEXT("StaggerKeyFrames", "Stagger Key Frames"));

	const TRange<FFrameNumber> Range = GetOperationRange(Settings->ToolOptions.Range);
	const FFrameNumber FirstStaggerPoint = FindFirstStaggerPoint(InOriginalElements, Range);

	FFrameNumber NextStaggerPoint = FirstStaggerPoint;
	int32 CurrentElementNum = 0;
	int32 CurrentGroupNum = 0;

	for (FStaggerKeyFrameElement& Element : InOriginalElements)
	{
		SetKeyFrameElementTime(Element, NextStaggerPoint);

		++CurrentElementNum;
		++CurrentGroupNum;

		// Advanced stagger point if the count has been reached for the current group
		if (CurrentGroupNum == Settings->ToolOptions.Grouping)
		{
			NextStaggerPoint = FindNextStaggerLocation(Element, CurrentElementNum, FirstStaggerPoint, NextStaggerPoint);

			CurrentGroupNum = 0;
		}
	}
}

void FAvaStaggerTool::AlignToPlayhead()
{
	const TSharedRef<ISequencer> Sequencer = Owner.GetSequencer();
	const FFrameNumber PlayheadFrameNumber = Sequencer->GetGlobalTime().Time.FrameNumber;

	if (IsLayerBarSelection())
	{
		const TArray<TViewModelPtr<FLayerBarModel>> LayerBarModels = GatherAllSelectedLayerBars();

		for (const TViewModelPtr<FLayerBarModel>& LayerBarModel : LayerBarModels)
		{
			const TRange<FFrameNumber> Range = LayerBarModel->ComputeRange();
			const FFrameNumber Offset = PlayheadFrameNumber - Range.GetLowerBoundValue();
			LayerBarModel->Offset(Offset);
		}
	}
	else if (IsKeyFrameSelection())
	{
		const TSharedPtr<FSequencerSelection> SequencerSelection = GetSequencerSelection();
		if (!SequencerSelection.IsValid())
		{
			return;
		}

		for (const FKeyHandle KeyHandle : SequencerSelection->KeySelection)
		{
			if (KeyHandle != FKeyHandle::Invalid())
			{
				if (const TViewModelPtr<FChannelModel> KeyModel = SequencerSelection->KeySelection.GetModelForKey(KeyHandle))
				{
					const FStaggerKeyFrameElement Element(KeyModel, KeyHandle);
					SetKeyFrameElementTime(Element, PlayheadFrameNumber);
				}
			}
		}
	}
}

void FAvaStaggerTool::SetKeyFrameElementTime(const FStaggerKeyFrameElement& InElement, const FFrameNumber InKeyTime)
{
	if (!InElement.KeyChannelModel.IsValid())
	{
		return;
	}

	UMovieSceneSection* const Section = InElement.KeyChannelModel->GetSection();
	if (!IsValid(Section))
	{
		return;
	}

	if (Section->TryModify())
	{
		InElement.KeyChannelModel->GetKeyArea()->SetKeyTime(InElement.KeyHandle, InKeyTime);
		Section->ExpandToFrame(InElement.OriginalFrame);
	}
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerceptionTrack.h"

#include "Common/ProviderLock.h"
#include "IGameplayProvider.h"
#include "IRewindDebugger.h"
#include "PerceptionDetails.h"
#include "PerceptionTraceNames.h"
#include "PerceptionTraceTimeline.h"
#include "RewindDebuggerTypes.h"
#include "SPerceptionDetailsView.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "UObject/Object.h"
#include "Widgets/SCompoundWidget.h"

#define LOCTEXT_NAMESPACE "PerceptionTrack"

namespace UE::VersePerception::Editor
{

namespace PerceptionTrackLocals
{
	/** Name of the detector track creator and its track type. */
	const FName DetectionsTrackName("VersePerceptionDetections");

	/** Name of the receiver track creator and its track type. */
	const FName DeliveriesTrackName("VersePerceptionDeliveries");

	/** Name of the awareness track creator and its track type. */
	const FName AwarenessTrackName("VersePerceptionAwareness");

	/** Hover distance, in pixels, within which a point counts as hovered. */
	constexpr float HoverTolerancePixels = 5.f;

	/** The perception provider of the Rewind Debugger's session, or null. */
	const FPerceptionTraceProvider* GetPerceptionProvider()
	{
		const IRewindDebugger* Debugger = IRewindDebugger::Instance();
		const TraceServices::IAnalysisSession* Session = Debugger != nullptr ? Debugger->GetAnalysisSession() : nullptr;
		return Session != nullptr ? Session->ReadProvider<FPerceptionTraceProvider>(FPerceptionTraceProvider::ProviderName) : nullptr;
	}

	/** The gameplay provider of the Rewind Debugger's session, or null. */
	const IGameplayProvider* GetGameplayProvider()
	{
		const IRewindDebugger* Debugger = IRewindDebugger::Instance();
		const TraceServices::IAnalysisSession* Session = Debugger != nullptr ? Debugger->GetAnalysisSession() : nullptr;
		return FindGameplayProvider(Session);
	}

	/** Traced name of ObjectId with its outer's, or its id when the trace has no name for it. */
	FString GetObjectName(uint64 ObjectId)
	{
		const IGameplayProvider* GameplayProvider = GetGameplayProvider();
		TOptional<TraceServices::FProviderReadScopeLock> ReadScope;
		if (GameplayProvider != nullptr)
		{
			ReadScope.Emplace(*GameplayProvider);
		}
		return GetTracedObjectName(GameplayProvider, ObjectId);
	}

	/** Traced path of ObjectId, or empty. */
	FString GetObjectPathName(uint64 ObjectId)
	{
		if (const IGameplayProvider* GameplayProvider = GetGameplayProvider())
		{
			TraceServices::FProviderReadScopeLock ReadScope(*GameplayProvider);
			if (const FObjectInfo* Info = GameplayProvider->FindObjectInfo(ObjectId); Info != nullptr && Info->PathName != nullptr)
			{
				return Info->PathName;
			}
		}
		return FString();
	}

	/** Id of ObjectId's outer, which for a component is its entity; 0 when unknown. */
	uint64 GetOuterId(uint64 ObjectId)
	{
		if (const IGameplayProvider* GameplayProvider = GetGameplayProvider())
		{
			TraceServices::FProviderReadScopeLock ReadScope(*GameplayProvider);
			if (const FObjectInfo* Info = GameplayProvider->FindObjectInfo(ObjectId))
			{
				return Info->GetOuterUObjectId();
			}
		}
		return 0;
	}

	/** The perception provider's change serial, or unset without a provider. */
	TOptional<uint32> GetChangeSerial()
	{
		const FPerceptionTraceProvider* Provider = GetPerceptionProvider();
		if (Provider == nullptr)
		{
			return {};
		}
		TraceServices::FProviderReadScopeLock ReadScope(*Provider);
		return Provider->GetChangeSerial();
	}

	/** Recorded label of ObjectId, else its traced name, else its id. */
	FString GetParticipantLabel(uint64 ObjectId)
	{
		if (const FPerceptionTraceProvider* Provider = GetPerceptionProvider())
		{
			TraceServices::FProviderReadScopeLock ReadScope(*Provider);
			if (const FString* Label = Provider->FindLabel(ObjectId))
			{
				return *Label;
			}
		}
		return GetObjectName(ObjectId);
	}

	/** Recorded label of the component, else its traced name with its entity's. */
	FText GetComponentDisplayName(uint64 ComponentId)
	{
		return FText::FromString(GetParticipantLabel(ComponentId));
	}

	/** The component's display name over its traced path. */
	FText GetComponentToolTip(uint64 ComponentId)
	{
		const FString PathName = GetObjectPathName(ComponentId);
		const FText DisplayName = GetComponentDisplayName(ComponentId);
		return PathName.IsEmpty() ? DisplayName : FText::Format(LOCTEXT("ComponentToolTip", "{0}\n{1}"), DisplayName, FText::FromString(PathName));
	}

	/** Copies a timeline row into the event data a timeline view draws. */
	void CopyRow(const FTimelineRow& Row, SEventTimelineView::FTimelineEventData& OutData)
	{
		OutData.EventPoints.Reset(Row.Points.Num());
		for (const FTimelinePoint& Point : Row.Points)
		{
			OutData.EventPoints.Add({ Point.Time, Point.Type, Point.Description, Point.Color });
		}
		OutData.EventWindows.Reset(Row.Windows.Num());
		for (const FTimelineWindow& Window : Row.Windows)
		{
			OutData.EventWindows.Add({ Window.StartTime, Window.EndTime, Window.Type, Window.Description, Window.Color });
		}
	}

	/** Step tooltip shared by the detector and emitter tracks. */
	FText GetTransitionStepTooltip(RewindDebugger::EStepMode StepMode)
	{
		return StepMode == RewindDebugger::EStepMode::Forward
			? LOCTEXT("StepForwardTooltip", "Step to the next perception transition")
			: LOCTEXT("StepBackwardTooltip", "Step to the previous perception transition");
	}

	/** Nearest transition on the detector, optionally only one emitter's. */
	TOptional<double> FindStepTime(uint64 DetectorId, TOptional<uint64> EmitterId, RewindDebugger::EStepMode StepMode, double Time)
	{
		const FPerceptionTraceProvider* Provider = GetPerceptionProvider();
		if (Provider == nullptr)
		{
			return {};
		}
		TraceServices::FProviderReadScopeLock ReadScope(*Provider);
		return Provider->FindAdjacentTransitionTime(DetectorId, EmitterId, Time, StepMode == RewindDebugger::EStepMode::Forward);
	}

	/** A timeline view whose tooltip describes the points and windows under the cursor. */
	class SPerceptionTimelineView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SPerceptionTimelineView) {}
			/** Visible recording time range. */
			SLATE_ATTRIBUTE(TRange<double>, ViewRange)
			/** Points and windows to draw. */
			SLATE_ARGUMENT(TSharedPtr<SEventTimelineView::FTimelineEventData>, EventData)
		SLATE_END_ARGS()

		/** Builds the wrapped SEventTimelineView. */
		void Construct(const FArguments& InArgs)
		{
			ViewRange = InArgs._ViewRange;
			EventData = InArgs._EventData;
			ChildSlot
			[
				SNew(SEventTimelineView)
				.ViewRange(ViewRange)
				.EventData(EventData)
			];
			SetToolTipText(MakeAttributeSP(this, &SPerceptionTimelineView::GetHoverText));
		}

		//~ Begin SWidget Interface
		virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			const TRange<double> Range = ViewRange.Get();
			const double Width = MyGeometry.GetLocalSize().X;
			if (Width > 0.0 && Range.HasLowerBound() && Range.HasUpperBound())
			{
				const double SecondsPerPixel = (Range.GetUpperBoundValue() - Range.GetLowerBoundValue()) / Width;
				HoveredTime = Range.GetLowerBoundValue() + MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).X * SecondsPerPixel;
				HoverTolerance = HoverTolerancePixels * SecondsPerPixel;
			}
			return FReply::Unhandled();
		}

		virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override
		{
			SCompoundWidget::OnMouseLeave(MouseEvent);
			HoveredTime.Reset();
		}
		//~ End SWidget Interface

	private:
		/** Type and description of everything under the cursor. */
		FText GetHoverText() const
		{
			if (!HoveredTime.IsSet() || !EventData.IsValid())
			{
				return FText::GetEmpty();
			}

			const double Time = HoveredTime.GetValue();
			FTextBuilder Builder;
			for (const SEventTimelineView::FTimelineEventData::FEventPoint& Point : EventData->EventPoints)
			{
				if (FMath::Abs(Point.Time - Time) <= HoverTolerance)
				{
					Builder.AppendLine(Point.Type);
					Builder.AppendLine(Point.Description);
				}
			}
			for (const SEventTimelineView::FTimelineEventData::FEventWindow& Window : EventData->EventWindows)
			{
				if (Window.TimeStart - HoverTolerance <= Time && Time <= Window.TimeEnd + HoverTolerance)
				{
					Builder.AppendLine(Window.Type);
					Builder.AppendLine(Window.Description);
				}
			}
			return Builder.ToText();
		}

		/** Visible recording time range. */
		TAttribute<TRange<double>> ViewRange;

		/** Points and windows drawn by the wrapped view. */
		TSharedPtr<SEventTimelineView::FTimelineEventData> EventData;

		/** Recording time under the cursor, while hovered. */
		TOptional<double> HoveredTime;

		/** Recording time span of HoverTolerancePixels at the current zoom. */
		double HoverTolerance = 0.0;
	};

	/** Details builder for a detector, narrowed to one emitter when EmitterId is set. */
	FDetailsBuilder MakeDetectorDetailsBuilder(uint64 DetectorId, TOptional<uint64> EmitterId)
	{
		return [DetectorId, EmitterId](const FPerceptionTraceProvider& Provider, double ScrubTime, FObjectNameResolver ResolveName)
		{
			FDetectorDetails Details;
			BuildDetectorDetails(Provider, DetectorId, EmitterId, ScrubTime, ResolveName, Details);
			return MakeDetectorContent(Details, ScrubTime);
		};
	}

	/** Details builder for what a receiver was offered, narrowed by Filter. */
	FDetailsBuilder MakeReceiverDetailsBuilder(uint64 ReceiverId, const FReceiverDetailsFilter& Filter)
	{
		return [ReceiverId, Filter](const FPerceptionTraceProvider& Provider, double ScrubTime, FObjectNameResolver ResolveName)
		{
			FReceiverDetails Details;
			BuildReceiverDetails(Provider, ReceiverId, Filter, ScrubTime, ResolveName, Details);
			return MakeReceiverContent(Details, ScrubTime);
		};
	}

	/** Details builder for a receiver's awareness, narrowed to one detected entity when DetectedEntityId is set. */
	FDetailsBuilder MakeAwarenessDetailsBuilder(uint64 ReceiverId, TOptional<uint64> DetectedEntityId)
	{
		return [ReceiverId, DetectedEntityId](const FPerceptionTraceProvider& Provider, double ScrubTime, FObjectNameResolver ResolveName)
		{
			FAwarenessDetails Details;
			BuildAwarenessDetails(Provider, ReceiverId, DetectedEntityId, ScrubTime, ResolveName, Details);
			return MakeAwarenessContent(Details, ScrubTime);
		};
	}
}

FPerceptionEmitterTrack::FPerceptionEmitterTrack(uint64 InDetectorId, uint64 InEmitterId)
	: DetectorId(InDetectorId)
	, EmitterId(InEmitterId)
	, EventData(MakeShared<SEventTimelineView::FTimelineEventData>())
	, Icon(FSlateIcon("EditorStyle", "Sequencer.Tracks.Event", "Sequencer.Tracks.Event"))
	, DisplayName(PerceptionTrackLocals::GetComponentDisplayName(InEmitterId))
	, ToolTip(PerceptionTrackLocals::GetComponentToolTip(InEmitterId))
{
}

bool FPerceptionEmitterTrack::UpdateInternal()
{
	using namespace PerceptionTrackLocals;

	const IRewindDebugger* Debugger = IRewindDebugger::Instance();
	const FPerceptionTraceProvider* Provider = GetPerceptionProvider();
	if (Debugger == nullptr || Provider == nullptr)
	{
		return false;
	}

	const TOptional<uint32> ChangeSerial = GetChangeSerial();
	if (ChangeSerial != NameSerial)
	{
		NameSerial = ChangeSerial;
		DisplayName = GetComponentDisplayName(EmitterId);
		ToolTip = GetComponentToolTip(EmitterId);
	}

	const TRange<double>& ViewRange = Debugger->GetCurrentViewRange();
	FTimelineRow Row;
	{
		TraceServices::FProviderReadScopeLock ReadScope(*Provider);
		BuildEmitterTimeline(*Provider, DetectorId, EmitterId, ViewRange.GetLowerBoundValue(), ViewRange.GetUpperBoundValue(), Debugger->GetRecordingDuration(),
			[](uint64 ObjectId) { return GetParticipantLabel(ObjectId); }, Row);
	}
	CopyRow(Row, *EventData);
	return false;
}

TSharedPtr<SWidget> FPerceptionEmitterTrack::GetTimelineViewInternal()
{
	return SNew(PerceptionTrackLocals::SPerceptionTimelineView)
		.ViewRange_Lambda([]() { return IRewindDebugger::Instance()->GetCurrentViewRange(); })
		.EventData(EventData);
}

TSharedPtr<SWidget> FPerceptionEmitterTrack::GetDetailsViewInternal()
{
	return SNew(SPerceptionDetailsView, PerceptionTrackLocals::MakeDetectorDetailsBuilder(DetectorId, EmitterId));
}

FText FPerceptionEmitterTrack::GetStepCommandTooltipInternal(RewindDebugger::EStepMode StepMode) const
{
	return PerceptionTrackLocals::GetTransitionStepTooltip(StepMode);
}

TOptional<double> FPerceptionEmitterTrack::GetStepFrameTimeInternal(RewindDebugger::EStepMode StepMode, const FScrubTimeInformation& ScrubTime) const
{
	return PerceptionTrackLocals::FindStepTime(DetectorId, EmitterId, StepMode, ScrubTime.ElapsedTime);
}

bool FPerceptionEmitterTrack::HandleDoubleClickInternal()
{
	IRewindDebugger* Debugger = IRewindDebugger::Instance();
	const uint64 EntityId = PerceptionTrackLocals::GetOuterId(EmitterId);
	if (Debugger == nullptr || EntityId == 0)
	{
		return false;
	}

	if (!Debugger->IsObjectCurrentlyDebugged(EntityId))
	{
		Debugger->SetObjectToDebug(RewindDebugger::FObjectId(EntityId));
	}
	Debugger->SelectTrack(RewindDebugger::FObjectId(EntityId));
	return true;
}

FPerceptionDetectorTrack::FPerceptionDetectorTrack(uint64 InDetectorId)
	: DetectorId(InDetectorId)
	, Icon(FSlateIcon("EditorStyle", "Sequencer.Tracks.Event", "Sequencer.Tracks.Event"))
	, DisplayName(GetSenseDisplayName({}))
{
}

FName FPerceptionDetectorTrack::GetNameInternal() const
{
	return PerceptionTrackLocals::DetectionsTrackName;
}

bool FPerceptionDetectorTrack::UpdateInternal()
{
	using namespace PerceptionTrackLocals;

	const FPerceptionTraceProvider* Provider = GetPerceptionProvider();
	if (Provider == nullptr)
	{
		return false;
	}

	TArray<uint64> Emitters;
	TOptional<ESense> Sense;
	uint32 ChangeSerial = 0;
	{
		TraceServices::FProviderReadScopeLock ReadScope(*Provider);
		const TConstArrayView<uint64> EmitterView = Provider->GetEmitters(DetectorId);
		Emitters = TArray<uint64>(EmitterView.GetData(), EmitterView.Num());
		if (const FDetectorRecord* Detector = Provider->FindDetector(DetectorId))
		{
			Sense = Detector->Sense;
		}
		ChangeSerial = Provider->GetChangeSerial();
	}
	if (NameSerial != TOptional<uint32>(ChangeSerial))
	{
		NameSerial = ChangeSerial;
		DisplayName = FText::Format(LOCTEXT("DetectorTrackName", "{0} \u2014 {1}"), GetSenseDisplayName(Sense), GetComponentDisplayName(DetectorId));
	}

	bool bChanged = Children.Num() != Emitters.Num();
	Children.SetNum(Emitters.Num());
	for (int32 Index = 0; Index < Emitters.Num(); ++Index)
	{
		const FPerceptionEmitterTrack* Existing = static_cast<const FPerceptionEmitterTrack*>(Children[Index].Get());
		if (Existing == nullptr || Existing->GetEmitterId() != Emitters[Index])
		{
			Children[Index] = MakeShared<FPerceptionEmitterTrack>(DetectorId, Emitters[Index]);
			bChanged = true;
		}
		bChanged |= Children[Index]->Update();
	}
	return bChanged;
}

TSharedPtr<SWidget> FPerceptionDetectorTrack::GetDetailsViewInternal()
{
	return SNew(SPerceptionDetailsView, PerceptionTrackLocals::MakeDetectorDetailsBuilder(DetectorId, TOptional<uint64>()));
}

FText FPerceptionDetectorTrack::GetStepCommandTooltipInternal(RewindDebugger::EStepMode StepMode) const
{
	return PerceptionTrackLocals::GetTransitionStepTooltip(StepMode);
}

TOptional<double> FPerceptionDetectorTrack::GetStepFrameTimeInternal(RewindDebugger::EStepMode StepMode, const FScrubTimeInformation& ScrubTime) const
{
	return PerceptionTrackLocals::FindStepTime(DetectorId, {}, StepMode, ScrubTime.ElapsedTime);
}

TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> FPerceptionDetectorTrack::GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const
{
	return Children;
}

FPerceptionDeliverySenseTrack::FPerceptionDeliverySenseTrack(uint64 InReceiverId, uint64 InEmitterId, TOptional<ESense> InSense)
	: ReceiverId(InReceiverId)
	, EmitterId(InEmitterId)
	, Sense(InSense)
	, EventData(MakeShared<SEventTimelineView::FTimelineEventData>())
	, Icon(FSlateIcon("EditorStyle", "Sequencer.Tracks.Event", "Sequencer.Tracks.Event"))
	, DisplayName(GetSenseDisplayName(InSense))
{
}

bool FPerceptionDeliverySenseTrack::UpdateInternal()
{
	using namespace PerceptionTrackLocals;

	const IRewindDebugger* Debugger = IRewindDebugger::Instance();
	const FPerceptionTraceProvider* Provider = GetPerceptionProvider();
	if (Debugger == nullptr || Provider == nullptr)
	{
		return false;
	}

	const TOptional<uint32> ChangeSerial = GetChangeSerial();
	if (ChangeSerial != NameSerial)
	{
		NameSerial = ChangeSerial;
		FTextBuilder Builder;
		Builder.AppendLineFormat(LOCTEXT("SenseRowToolTip", "{0} deliveries about {1}, from:"), GetSenseDisplayName(Sense), GetComponentDisplayName(EmitterId));
		TraceServices::FProviderReadScopeLock ReadScope(*Provider);
		for (const TPair<uint64, uint64>& Source : GetReceiverSources(*Provider, ReceiverId))
		{
			const FDetectorRecord* Detector = Provider->FindDetector(Source.Key);
			if (Source.Value == EmitterId && Detector != nullptr && Detector->Sense == Sense)
			{
				Builder.AppendLine(GetComponentDisplayName(Source.Key));
			}
		}
		ToolTip = Builder.ToText();
	}

	const TRange<double>& ViewRange = Debugger->GetCurrentViewRange();
	FTimelineRow Row;
	{
		TraceServices::FProviderReadScopeLock ReadScope(*Provider);
		BuildReceiverSenseTimeline(*Provider, ReceiverId, EmitterId, Sense, ViewRange.GetLowerBoundValue(), ViewRange.GetUpperBoundValue(), Debugger->GetRecordingDuration(),
			[](uint64 ObjectId) { return GetParticipantLabel(ObjectId); }, Row);
	}
	CopyRow(Row, *EventData);
	return false;
}

TSharedPtr<SWidget> FPerceptionDeliverySenseTrack::GetDetailsViewInternal()
{
	FReceiverDetailsFilter Filter;
	Filter.EmitterId = EmitterId;
	Filter.bFilterSense = true;
	Filter.Sense = Sense;
	return SNew(SPerceptionDetailsView, PerceptionTrackLocals::MakeReceiverDetailsBuilder(ReceiverId, Filter));
}

TSharedPtr<SWidget> FPerceptionDeliverySenseTrack::GetTimelineViewInternal()
{
	return SNew(PerceptionTrackLocals::SPerceptionTimelineView)
		.ViewRange_Lambda([]() { return IRewindDebugger::Instance()->GetCurrentViewRange(); })
		.EventData(EventData);
}

FPerceptionDeliveryTargetTrack::FPerceptionDeliveryTargetTrack(uint64 InReceiverId, uint64 InEmitterId)
	: ReceiverId(InReceiverId)
	, EmitterId(InEmitterId)
	, Icon(FSlateIcon("EditorStyle", "Sequencer.Tracks.Event", "Sequencer.Tracks.Event"))
	, DisplayName(PerceptionTrackLocals::GetComponentDisplayName(InEmitterId))
	, ToolTip(PerceptionTrackLocals::GetComponentToolTip(InEmitterId))
{
}

void FPerceptionDeliveryTargetTrack::SetSenses(TConstArrayView<TOptional<ESense>> InSenses)
{
	Senses = TArray<TOptional<ESense>>(InSenses.GetData(), InSenses.Num());
}

bool FPerceptionDeliveryTargetTrack::UpdateInternal()
{
	using namespace PerceptionTrackLocals;

	const TOptional<uint32> ChangeSerial = GetChangeSerial();
	if (ChangeSerial != NameSerial)
	{
		NameSerial = ChangeSerial;
		DisplayName = GetComponentDisplayName(EmitterId);
		ToolTip = GetComponentToolTip(EmitterId);
	}

	bool bChanged = Children.Num() != Senses.Num();
	Children.SetNum(Senses.Num());
	for (int32 Index = 0; Index < Senses.Num(); ++Index)
	{
		const FPerceptionDeliverySenseTrack* Existing = static_cast<const FPerceptionDeliverySenseTrack*>(Children[Index].Get());
		if (Existing == nullptr || Existing->GetSense() != Senses[Index])
		{
			Children[Index] = MakeShared<FPerceptionDeliverySenseTrack>(ReceiverId, EmitterId, Senses[Index]);
			bChanged = true;
		}
		bChanged |= Children[Index]->Update();
	}
	return bChanged;
}

TSharedPtr<SWidget> FPerceptionDeliveryTargetTrack::GetDetailsViewInternal()
{
	FReceiverDetailsFilter Filter;
	Filter.EmitterId = EmitterId;
	return SNew(SPerceptionDetailsView, PerceptionTrackLocals::MakeReceiverDetailsBuilder(ReceiverId, Filter));
}

TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> FPerceptionDeliveryTargetTrack::GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const
{
	return Children;
}

FPerceptionReceiverTrack::FPerceptionReceiverTrack(uint64 InReceiverId)
	: ReceiverId(InReceiverId)
	, Icon(FSlateIcon("EditorStyle", "Sequencer.Tracks.Event", "Sequencer.Tracks.Event"))
{
}

FName FPerceptionReceiverTrack::GetNameInternal() const
{
	return PerceptionTrackLocals::DeliveriesTrackName;
}

TSharedPtr<SWidget> FPerceptionReceiverTrack::GetDetailsViewInternal()
{
	return SNew(SPerceptionDetailsView, PerceptionTrackLocals::MakeReceiverDetailsBuilder(ReceiverId, FReceiverDetailsFilter()));
}

FText FPerceptionReceiverTrack::GetDisplayNameInternal() const
{
	return LOCTEXT("ReceiverTrackName", "Perception deliveries");
}

bool FPerceptionReceiverTrack::UpdateInternal()
{
	using namespace PerceptionTrackLocals;

	const FPerceptionTraceProvider* Provider = GetPerceptionProvider();
	if (Provider == nullptr)
	{
		return false;
	}

	TArray<FDeliveryTarget> Targets;
	uint32 ChangeSerial = 0;
	{
		TraceServices::FProviderReadScopeLock ReadScope(*Provider);
		Targets = GetReceiverTargets(*Provider, ReceiverId);
		ChangeSerial = Provider->GetChangeSerial();
	}

	if (SortSerial != TOptional<uint32>(ChangeSerial))
	{
		SortSerial = ChangeSerial;
		TargetLabels.Reset();
		for (const FDeliveryTarget& Target : Targets)
		{
			TargetLabels.Add(Target.EmitterId, GetComponentDisplayName(Target.EmitterId).ToString());
		}
	}
	Targets.Sort([this](const FDeliveryTarget& Lhs, const FDeliveryTarget& Rhs)
	{
		const FString* LhsLabel = TargetLabels.Find(Lhs.EmitterId);
		const FString* RhsLabel = TargetLabels.Find(Rhs.EmitterId);
		if (LhsLabel != nullptr && RhsLabel != nullptr && *LhsLabel != *RhsLabel)
		{
			return *LhsLabel < *RhsLabel;
		}
		return Lhs.EmitterId < Rhs.EmitterId;
	});

	bool bChanged = Children.Num() != Targets.Num();
	Children.SetNum(Targets.Num());
	for (int32 Index = 0; Index < Targets.Num(); ++Index)
	{
		FPerceptionDeliveryTargetTrack* Existing = static_cast<FPerceptionDeliveryTargetTrack*>(Children[Index].Get());
		if (Existing == nullptr || Existing->GetEmitterId() != Targets[Index].EmitterId)
		{
			Children[Index] = MakeShared<FPerceptionDeliveryTargetTrack>(ReceiverId, Targets[Index].EmitterId);
			Existing = static_cast<FPerceptionDeliveryTargetTrack*>(Children[Index].Get());
			bChanged = true;
		}
		Existing->SetSenses(Targets[Index].Senses);
		bChanged |= Children[Index]->Update();
	}
	return bChanged;
}

TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> FPerceptionReceiverTrack::GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const
{
	return Children;
}

FPerceptionAwarenessEntityTrack::FPerceptionAwarenessEntityTrack(uint64 InReceiverId, uint64 InDetectedEntityId)
	: ReceiverId(InReceiverId)
	, DetectedEntityId(InDetectedEntityId)
	, EventData(MakeShared<SEventTimelineView::FTimelineEventData>())
	, Icon(FSlateIcon("EditorStyle", "Sequencer.Tracks.Event", "Sequencer.Tracks.Event"))
	, DisplayName(PerceptionTrackLocals::GetComponentDisplayName(InDetectedEntityId))
	, ToolTip(PerceptionTrackLocals::GetComponentToolTip(InDetectedEntityId))
{
}

bool FPerceptionAwarenessEntityTrack::UpdateInternal()
{
	using namespace PerceptionTrackLocals;

	const IRewindDebugger* Debugger = IRewindDebugger::Instance();
	const FPerceptionTraceProvider* Provider = GetPerceptionProvider();
	if (Debugger == nullptr || Provider == nullptr)
	{
		return false;
	}

	const TOptional<uint32> ChangeSerial = GetChangeSerial();
	if (ChangeSerial != NameSerial)
	{
		NameSerial = ChangeSerial;
		DisplayName = GetComponentDisplayName(DetectedEntityId);
		ToolTip = GetComponentToolTip(DetectedEntityId);
	}

	const TRange<double>& ViewRange = Debugger->GetCurrentViewRange();
	FTimelineRow Row;
	{
		TraceServices::FProviderReadScopeLock ReadScope(*Provider);
		BuildAwarenessTimeline(*Provider, ReceiverId, DetectedEntityId, ViewRange.GetLowerBoundValue(), ViewRange.GetUpperBoundValue(), Debugger->GetRecordingDuration(), Row);
	}
	CopyRow(Row, *EventData);
	return false;
}

TSharedPtr<SWidget> FPerceptionAwarenessEntityTrack::GetTimelineViewInternal()
{
	return SNew(PerceptionTrackLocals::SPerceptionTimelineView)
		.ViewRange_Lambda([]() { return IRewindDebugger::Instance()->GetCurrentViewRange(); })
		.EventData(EventData);
}

TSharedPtr<SWidget> FPerceptionAwarenessEntityTrack::GetDetailsViewInternal()
{
	return SNew(SPerceptionDetailsView, PerceptionTrackLocals::MakeAwarenessDetailsBuilder(ReceiverId, DetectedEntityId));
}

FPerceptionAwarenessTrack::FPerceptionAwarenessTrack(uint64 InReceiverId)
	: ReceiverId(InReceiverId)
	, Icon(FSlateIcon("EditorStyle", "Sequencer.Tracks.Event", "Sequencer.Tracks.Event"))
{
}

FName FPerceptionAwarenessTrack::GetNameInternal() const
{
	return PerceptionTrackLocals::AwarenessTrackName;
}

FText FPerceptionAwarenessTrack::GetDisplayNameInternal() const
{
	return LOCTEXT("AwarenessTrackName", "Awareness");
}

TSharedPtr<SWidget> FPerceptionAwarenessTrack::GetDetailsViewInternal()
{
	return SNew(SPerceptionDetailsView, PerceptionTrackLocals::MakeAwarenessDetailsBuilder(ReceiverId, TOptional<uint64>()));
}

bool FPerceptionAwarenessTrack::UpdateInternal()
{
	using namespace PerceptionTrackLocals;

	const FPerceptionTraceProvider* Provider = GetPerceptionProvider();
	if (Provider == nullptr)
	{
		return false;
	}

	TArray<uint64> Entities;
	uint32 ChangeSerial = 0;
	{
		TraceServices::FProviderReadScopeLock ReadScope(*Provider);
		const TConstArrayView<uint64> EntityView = Provider->GetAwarenessEntities(ReceiverId);
		Entities = TArray<uint64>(EntityView.GetData(), EntityView.Num());
		ChangeSerial = Provider->GetChangeSerial();
	}

	if (SortSerial != TOptional<uint32>(ChangeSerial))
	{
		SortSerial = ChangeSerial;
		EntityLabels.Reset();
		for (const uint64 EntityId : Entities)
		{
			EntityLabels.Add(EntityId, GetParticipantLabel(EntityId));
		}
	}
	Entities.Sort([this](uint64 Lhs, uint64 Rhs)
	{
		const FString* LhsLabel = EntityLabels.Find(Lhs);
		const FString* RhsLabel = EntityLabels.Find(Rhs);
		if (LhsLabel != nullptr && RhsLabel != nullptr && *LhsLabel != *RhsLabel)
		{
			return *LhsLabel < *RhsLabel;
		}
		return Lhs < Rhs;
	});

	bool bChanged = Children.Num() != Entities.Num();
	Children.SetNum(Entities.Num());
	for (int32 Index = 0; Index < Entities.Num(); ++Index)
	{
		const FPerceptionAwarenessEntityTrack* Existing = static_cast<const FPerceptionAwarenessEntityTrack*>(Children[Index].Get());
		if (Existing == nullptr || Existing->GetDetectedEntityId() != Entities[Index])
		{
			Children[Index] = MakeShared<FPerceptionAwarenessEntityTrack>(ReceiverId, Entities[Index]);
			bChanged = true;
		}
		bChanged |= Children[Index]->Update();
	}
	return bChanged;
}

TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> FPerceptionAwarenessTrack::GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const
{
	return Children;
}

FName FPerceptionDetectorTrackCreator::GetTargetTypeNameInternal() const
{
	return UObject::StaticClass()->GetFName();
}

FName FPerceptionDetectorTrackCreator::GetNameInternal() const
{
	return PerceptionTrackLocals::DetectionsTrackName;
}

void FPerceptionDetectorTrackCreator::GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const
{
	Types.Add({ PerceptionTrackLocals::DetectionsTrackName, LOCTEXT("DetectionsTrackType", "Perception Detections") });
}

TSharedPtr<RewindDebugger::FRewindDebuggerTrack> FPerceptionDetectorTrackCreator::CreateTrackInternal(const RewindDebugger::FObjectId& InObjectId) const
{
	return MakeShared<FPerceptionDetectorTrack>(InObjectId.GetMainId());
}

bool FPerceptionDetectorTrackCreator::HasDebugInfoInternal(const RewindDebugger::FObjectId& InObjectId) const
{
	const FPerceptionTraceProvider* Provider = PerceptionTrackLocals::GetPerceptionProvider();
	if (Provider == nullptr)
	{
		return false;
	}
	TraceServices::FProviderReadScopeLock ReadScope(*Provider);
	return Provider->HasDetectorData(InObjectId.GetMainId());
}

FName FPerceptionReceiverTrackCreator::GetTargetTypeNameInternal() const
{
	return UObject::StaticClass()->GetFName();
}

FName FPerceptionReceiverTrackCreator::GetNameInternal() const
{
	return PerceptionTrackLocals::DeliveriesTrackName;
}

void FPerceptionReceiverTrackCreator::GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const
{
	Types.Add({ PerceptionTrackLocals::DeliveriesTrackName, LOCTEXT("DeliveriesTrackType", "Perception Deliveries") });
}

TSharedPtr<RewindDebugger::FRewindDebuggerTrack> FPerceptionReceiverTrackCreator::CreateTrackInternal(const RewindDebugger::FObjectId& InObjectId) const
{
	return MakeShared<FPerceptionReceiverTrack>(InObjectId.GetMainId());
}

bool FPerceptionReceiverTrackCreator::HasDebugInfoInternal(const RewindDebugger::FObjectId& InObjectId) const
{
	const FPerceptionTraceProvider* Provider = PerceptionTrackLocals::GetPerceptionProvider();
	if (Provider == nullptr)
	{
		return false;
	}
	TraceServices::FProviderReadScopeLock ReadScope(*Provider);
	return Provider->HasReceiverData(InObjectId.GetMainId());
}

FName FPerceptionAwarenessTrackCreator::GetTargetTypeNameInternal() const
{
	return UObject::StaticClass()->GetFName();
}

FName FPerceptionAwarenessTrackCreator::GetNameInternal() const
{
	return PerceptionTrackLocals::AwarenessTrackName;
}

void FPerceptionAwarenessTrackCreator::GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const
{
	Types.Add({ PerceptionTrackLocals::AwarenessTrackName, LOCTEXT("AwarenessTrackType", "Perception Awareness") });
}

TSharedPtr<RewindDebugger::FRewindDebuggerTrack> FPerceptionAwarenessTrackCreator::CreateTrackInternal(const RewindDebugger::FObjectId& InObjectId) const
{
	return MakeShared<FPerceptionAwarenessTrack>(InObjectId.GetMainId());
}

bool FPerceptionAwarenessTrackCreator::HasDebugInfoInternal(const RewindDebugger::FObjectId& InObjectId) const
{
	const FPerceptionTraceProvider* Provider = PerceptionTrackLocals::GetPerceptionProvider();
	if (Provider == nullptr)
	{
		return false;
	}
	TraceServices::FProviderReadScopeLock ReadScope(*Provider);
	return Provider->HasAwarenessData(InObjectId.GetMainId());
}

} // namespace UE::VersePerception::Editor

#undef LOCTEXT_NAMESPACE

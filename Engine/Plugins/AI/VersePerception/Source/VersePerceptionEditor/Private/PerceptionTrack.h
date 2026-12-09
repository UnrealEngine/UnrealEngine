// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IRewindDebuggerTrackCreator.h"
#include "PerceptionTraceProvider.h"
#include "RewindDebuggerTrack.h"
#include "SEventTimelineView.h"
#include "Textures/SlateIcon.h"

namespace UE::VersePerception::Editor
{
	/** One emitter's detections on one detector. */
	class FPerceptionEmitterTrack : public RewindDebugger::FRewindDebuggerTrack
	{
	public:
		/** Track for EmitterId under InDetectorId. */
		FPerceptionEmitterTrack(uint64 InDetectorId, uint64 InEmitterId);

		/** Emitter the row shows. */
		uint64 GetEmitterId() const { return EmitterId; }

	private:
		//~ Begin FRewindDebuggerTrack Interface
		virtual bool UpdateInternal() override;
		virtual TSharedPtr<SWidget> GetTimelineViewInternal() override;
		virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
		virtual FSlateIcon GetIconInternal() override { return Icon; }
		virtual FName GetNameInternal() const override { return "VersePerceptionEmitter"; }
		virtual FText GetDisplayNameInternal() const override { return DisplayName; }
		virtual FText GetToolTipTextInternal() const override { return ToolTip; }
		virtual uint64 GetObjectIdInternal() const override { return DetectorId; }
		virtual FText GetStepCommandTooltipInternal(RewindDebugger::EStepMode StepMode) const override;
		virtual TOptional<double> GetStepFrameTimeInternal(RewindDebugger::EStepMode StepMode, const FScrubTimeInformation& ScrubTime) const override;
		virtual bool HandleDoubleClickInternal() override;
		//~ End FRewindDebuggerTrack Interface

		/** Detector component the row belongs to. */
		uint64 DetectorId = 0;

		/** Emitter component the row shows. */
		uint64 EmitterId = 0;

		/** Points and windows drawn by the timeline view. */
		TSharedRef<SEventTimelineView::FTimelineEventData> EventData;

		/** Row icon. */
		FSlateIcon Icon;

		/** Emitter label. */
		FText DisplayName;

		/** Emitter label and path name. */
		FText ToolTip;

		/** Provider change serial DisplayName and ToolTip were resolved at. */
		TOptional<uint32> NameSerial;
	};

	/** A detector's detections, one child row per emitter. */
	class FPerceptionDetectorTrack : public RewindDebugger::FRewindDebuggerTrack
	{
	public:
		/** Track for detector InDetectorId. */
		explicit FPerceptionDetectorTrack(uint64 InDetectorId);

	private:
		//~ Begin FRewindDebuggerTrack Interface
		virtual bool UpdateInternal() override;
		virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
		virtual FSlateIcon GetIconInternal() override { return Icon; }
		virtual FName GetNameInternal() const override;
		virtual FText GetDisplayNameInternal() const override { return DisplayName; }
		virtual uint64 GetObjectIdInternal() const override { return DetectorId; }
		virtual FText GetStepCommandTooltipInternal(RewindDebugger::EStepMode StepMode) const override;
		virtual TOptional<double> GetStepFrameTimeInternal(RewindDebugger::EStepMode StepMode, const FScrubTimeInformation& ScrubTime) const override;
		virtual TConstArrayView<TSharedPtr<FRewindDebuggerTrack>> GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const override;
		//~ End FRewindDebuggerTrack Interface

		/** Detector component the track shows. */
		uint64 DetectorId = 0;

		/** One row per emitter, in first-seen order. */
		TArray<TSharedPtr<FRewindDebuggerTrack>> Children;

		/** Row icon. */
		FSlateIcon Icon;

		/** Sense name and detector label. */
		FText DisplayName;

		/** Provider change serial DisplayName was resolved at. */
		TOptional<uint32> NameSerial;
	};

	/** What every detector of one sense delivered to one receiver about one emitter. */
	class FPerceptionDeliverySenseTrack : public RewindDebugger::FRewindDebuggerTrack
	{
	public:
		/** Track for InSense's deliveries to InReceiverId about InEmitterId. */
		FPerceptionDeliverySenseTrack(uint64 InReceiverId, uint64 InEmitterId, TOptional<ESense> InSense);

		/** Sense the row shows. */
		TOptional<ESense> GetSense() const { return Sense; }

	private:
		//~ Begin FRewindDebuggerTrack Interface
		virtual bool UpdateInternal() override;
		virtual TSharedPtr<SWidget> GetTimelineViewInternal() override;
		virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
		virtual FSlateIcon GetIconInternal() override { return Icon; }
		virtual FName GetNameInternal() const override { return "VersePerceptionDeliverySense"; }
		virtual FText GetDisplayNameInternal() const override { return DisplayName; }
		virtual FText GetToolTipTextInternal() const override { return ToolTip; }
		virtual uint64 GetObjectIdInternal() const override { return ReceiverId; }
		//~ End FRewindDebuggerTrack Interface

		/** Entity the deliveries were offered to. */
		uint64 ReceiverId = 0;

		/** Emitter component the deliveries are about. */
		uint64 EmitterId = 0;

		/** Sense of the detectors the row merges. */
		TOptional<ESense> Sense;

		/** Points and windows drawn by the timeline view. */
		TSharedRef<SEventTimelineView::FTimelineEventData> EventData;

		/** Row icon. */
		FSlateIcon Icon;

		/** Sense name. */
		FText DisplayName;

		/** Emitter label and the labels of the detectors the row merges. */
		FText ToolTip;

		/** Provider change serial ToolTip was resolved at. */
		TOptional<uint32> NameSerial;
	};

	/** Deliveries a receiver was offered about one emitter, one child row per sense. */
	class FPerceptionDeliveryTargetTrack : public RewindDebugger::FRewindDebuggerTrack
	{
	public:
		/** Track for deliveries to InReceiverId about InEmitterId. */
		FPerceptionDeliveryTargetTrack(uint64 InReceiverId, uint64 InEmitterId);

		/** Emitter the deliveries are about. */
		uint64 GetEmitterId() const { return EmitterId; }

		/** Sets the senses that get a child row, in display order. */
		void SetSenses(TConstArrayView<TOptional<ESense>> InSenses);

	private:
		//~ Begin FRewindDebuggerTrack Interface
		virtual bool UpdateInternal() override;
		virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
		virtual FSlateIcon GetIconInternal() override { return Icon; }
		virtual FName GetNameInternal() const override { return "VersePerceptionDeliveryTarget"; }
		virtual FText GetDisplayNameInternal() const override { return DisplayName; }
		virtual FText GetToolTipTextInternal() const override { return ToolTip; }
		virtual uint64 GetObjectIdInternal() const override { return ReceiverId; }
		virtual TConstArrayView<TSharedPtr<FRewindDebuggerTrack>> GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const override;
		//~ End FRewindDebuggerTrack Interface

		/** Entity the deliveries were offered to. */
		uint64 ReceiverId = 0;

		/** Emitter component the deliveries are about. */
		uint64 EmitterId = 0;

		/** Senses that get a child row. */
		TArray<TOptional<ESense>> Senses;

		/** One row per entry in Senses. */
		TArray<TSharedPtr<FRewindDebuggerTrack>> Children;

		/** Row icon. */
		FSlateIcon Icon;

		/** Emitter label. */
		FText DisplayName;

		/** Emitter label and path name. */
		FText ToolTip;

		/** Provider change serial DisplayName and ToolTip were resolved at. */
		TOptional<uint32> NameSerial;
	};

	/** Deliveries a receiver was offered, one child row per emitter they were about. */
	class FPerceptionReceiverTrack : public RewindDebugger::FRewindDebuggerTrack
	{
	public:
		/** Track for receiver InReceiverId. */
		explicit FPerceptionReceiverTrack(uint64 InReceiverId);

	private:
		//~ Begin FRewindDebuggerTrack Interface
		virtual bool UpdateInternal() override;
		virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
		virtual FSlateIcon GetIconInternal() override { return Icon; }
		virtual FName GetNameInternal() const override;
		virtual FText GetDisplayNameInternal() const override;
		virtual uint64 GetObjectIdInternal() const override { return ReceiverId; }
		virtual TConstArrayView<TSharedPtr<FRewindDebuggerTrack>> GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const override;
		//~ End FRewindDebuggerTrack Interface

		/** Entity the track shows. */
		uint64 ReceiverId = 0;

		/** One row per emitter, sorted by label. */
		TArray<TSharedPtr<FRewindDebuggerTrack>> Children;

		/** Label of each emitter in Children, by id. */
		TMap<uint64, FString> TargetLabels;

		/** Provider change serial TargetLabels were resolved at. */
		TOptional<uint32> SortSerial;

		/** Row icon. */
		FSlateIcon Icon;
	};

	/** What a receiver's awareness component recorded about one detected entity. */
	class FPerceptionAwarenessEntityTrack : public RewindDebugger::FRewindDebuggerTrack
	{
	public:
		/** Track for InReceiverId's awareness of InDetectedEntityId. */
		FPerceptionAwarenessEntityTrack(uint64 InReceiverId, uint64 InDetectedEntityId);

		/** Entity the row shows. */
		uint64 GetDetectedEntityId() const { return DetectedEntityId; }

	private:
		//~ Begin FRewindDebuggerTrack Interface
		virtual bool UpdateInternal() override;
		virtual TSharedPtr<SWidget> GetTimelineViewInternal() override;
		virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
		virtual FSlateIcon GetIconInternal() override { return Icon; }
		virtual FName GetNameInternal() const override { return "VersePerceptionAwarenessEntity"; }
		virtual FText GetDisplayNameInternal() const override { return DisplayName; }
		virtual FText GetToolTipTextInternal() const override { return ToolTip; }
		virtual uint64 GetObjectIdInternal() const override { return ReceiverId; }
		//~ End FRewindDebuggerTrack Interface

		/** Entity carrying the awareness component. */
		uint64 ReceiverId = 0;

		/** Entity the records attribute to. */
		uint64 DetectedEntityId = 0;

		/** Points and windows drawn by the timeline view. */
		TSharedRef<SEventTimelineView::FTimelineEventData> EventData;

		/** Row icon. */
		FSlateIcon Icon;

		/** Detected entity label. */
		FText DisplayName;

		/** Detected entity label and path name. */
		FText ToolTip;

		/** Provider change serial DisplayName and ToolTip were resolved at. */
		TOptional<uint32> NameSerial;
	};

	/** What a receiver's awareness component knew, one child row per detected entity. */
	class FPerceptionAwarenessTrack : public RewindDebugger::FRewindDebuggerTrack
	{
	public:
		/** Track for the awareness component of InReceiverId. */
		explicit FPerceptionAwarenessTrack(uint64 InReceiverId);

	private:
		//~ Begin FRewindDebuggerTrack Interface
		virtual bool UpdateInternal() override;
		virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
		virtual FSlateIcon GetIconInternal() override { return Icon; }
		virtual FName GetNameInternal() const override;
		virtual FText GetDisplayNameInternal() const override;
		virtual uint64 GetObjectIdInternal() const override { return ReceiverId; }
		virtual TConstArrayView<TSharedPtr<FRewindDebuggerTrack>> GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const override;
		//~ End FRewindDebuggerTrack Interface

		/** Entity the track shows. */
		uint64 ReceiverId = 0;

		/** One row per detected entity, sorted by label. */
		TArray<TSharedPtr<FRewindDebuggerTrack>> Children;

		/** Label of each detected entity in Children, by id. */
		TMap<uint64, FString> EntityLabels;

		/** Provider change serial EntityLabels were resolved at. */
		TOptional<uint32> SortSerial;

		/** Row icon. */
		FSlateIcon Icon;
	};

	/** Creates an FPerceptionDetectorTrack for objects the trace recorded as detectors. */
	class FPerceptionDetectorTrackCreator : public RewindDebugger::IRewindDebuggerTrackCreator
	{
	private:
		//~ Begin IRewindDebuggerTrackCreator Interface
		virtual FName GetTargetTypeNameInternal() const override;
		virtual FName GetNameInternal() const override;
		virtual void GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const override;
		virtual TSharedPtr<RewindDebugger::FRewindDebuggerTrack> CreateTrackInternal(const RewindDebugger::FObjectId& InObjectId) const override;
		virtual bool HasDebugInfoInternal(const RewindDebugger::FObjectId& InObjectId) const override;
		//~ End IRewindDebuggerTrackCreator Interface
	};

	/** Creates an FPerceptionReceiverTrack for objects the trace recorded as receivers. */
	class FPerceptionReceiverTrackCreator : public RewindDebugger::IRewindDebuggerTrackCreator
	{
	private:
		//~ Begin IRewindDebuggerTrackCreator Interface
		virtual FName GetTargetTypeNameInternal() const override;
		virtual FName GetNameInternal() const override;
		virtual void GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const override;
		virtual TSharedPtr<RewindDebugger::FRewindDebuggerTrack> CreateTrackInternal(const RewindDebugger::FObjectId& InObjectId) const override;
		virtual bool HasDebugInfoInternal(const RewindDebugger::FObjectId& InObjectId) const override;
		//~ End IRewindDebuggerTrackCreator Interface
	};

	/** Creates an FPerceptionAwarenessTrack for objects the trace recorded awareness events for. */
	class FPerceptionAwarenessTrackCreator : public RewindDebugger::IRewindDebuggerTrackCreator
	{
	private:
		//~ Begin IRewindDebuggerTrackCreator Interface
		virtual FName GetTargetTypeNameInternal() const override;
		virtual FName GetNameInternal() const override;
		virtual void GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const override;
		virtual TSharedPtr<RewindDebugger::FRewindDebuggerTrack> CreateTrackInternal(const RewindDebugger::FObjectId& InObjectId) const override;
		virtual bool HasDebugInfoInternal(const RewindDebugger::FObjectId& InObjectId) const override;
		//~ End IRewindDebuggerTrackCreator Interface
	};
}

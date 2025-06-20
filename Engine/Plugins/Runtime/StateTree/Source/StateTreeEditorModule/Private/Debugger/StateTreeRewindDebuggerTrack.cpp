// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeRewindDebuggerTrack.h"
#include "Debugger/SCompactTreeDebuggerView.h"
#include "Debugger/SStateTreeFrameEventsView.h"
#include "Debugger/StateTreeDebugger.h"
#include "Debugger/StateTreeTraceProvider.h"
#include "Editor.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Styling/SlateIconFinder.h"
#include "Subsystems/AssetEditorSubsystem.h"

#define LOCTEXT_NAMESPACE "StateTreeRewindDebuggerTrack"

namespace UE::StateTreeDebugger
{

static const FLazyName StateTreeInstancesName("StateTreeInstances");

//----------------------------------------------------------------------//
// FRewindDebuggerTrackCreator
//----------------------------------------------------------------------//
void FRewindDebuggerTrackCreator::GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const
{
	Types.Add({ StateTreeInstancesName, LOCTEXT("StateTree", "StateTreeInstance") });
}

TSharedPtr<RewindDebugger::FRewindDebuggerTrack> FRewindDebuggerTrackCreator::CreateTrackInternal(const RewindDebugger::FObjectId& InObjectId) const
{
	return MakeShared<FRewindDebuggerTrack>(InObjectId);
}

bool FRewindDebuggerTrackCreator::HasDebugInfoInternal(const RewindDebugger::FObjectId& InObjectId) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FStateTreeRewindDebuggerTrack::HasDebugInfoInternal);

	if (!InObjectId.IsChildElement())
	{
		return false;
	}

	if (const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance())
	{
		if (const TraceServices::IAnalysisSession* Session = RewindDebugger->GetAnalysisSession())
		{
			if (const IStateTreeTraceProvider* StateTreeTraceProvider = Session->ReadProvider<IStateTreeTraceProvider>(FStateTreeTraceProvider::ProviderName))
			{
				return StateTreeTraceProvider->GetInstanceDescriptor(FStateTreeInstanceDebugId(InObjectId.GetChildElementId())).IsValid();
			}
		}
	}

	return false;
}

bool FRewindDebuggerTrackCreator::IsChildElementSupportedInternal() const
{
	return true;
}

bool FRewindDebuggerTrackCreator::IsCreatingPrimaryChildTrackInternal() const
{
	return true;
}

FName FRewindDebuggerTrackCreator::GetTargetTypeNameInternal() const
{
	// Statetree instance can be executed by multiple systems so 
	// we want to process all objects tracks but we early out in 
	// FRewindDebuggerTrackCreator::HasDebugInfoInternal if not a child element
	static const FName AssociatedObjectName("Object");
	return AssociatedObjectName;
}

//----------------------------------------------------------------------//
// FRewindDebuggerTrack
//----------------------------------------------------------------------//
FRewindDebuggerTrack::FRewindDebuggerTrack(const RewindDebugger::FObjectId& InObjectId)
	: EventCollection(FStateTreeInstanceDebugId(InObjectId.GetChildElementId()))
	, InstanceTrackHelper(new FInstanceTrackHelper(EventCollection.InstanceId, IRewindDebugger::Instance()->GetCurrentViewRange()))
	, Icon(FSlateIconFinder::FindIconForClass(UStateTree::StaticClass()))
	, ObjectId(InObjectId)
{
	if (const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance())
	{
		if (const TraceServices::IAnalysisSession* Session = RewindDebugger->GetAnalysisSession())
		{
			if (const IStateTreeTraceProvider* StateTreeTraceProvider = Session->ReadProvider<IStateTreeTraceProvider>(FStateTreeTraceProvider::ProviderName))
			{
				Descriptor = StateTreeTraceProvider->GetInstanceDescriptor(EventCollection.InstanceId);
			}
		}
	}

	check(Descriptor.IsValid());
	SAssignNew(CompactTreeView, UE::StateTree::SCompactTreeDebuggerView, Descriptor->StateTree.Get())
		.ActiveStates_Lambda([WeakTrackHelper = InstanceTrackHelper->AsWeak()]
			{
				if (const TSharedPtr<FInstanceTrackHelper> TrackHelper = WeakTrackHelper.Pin())
				{
					return TrackHelper->GetActiveStates();
				}
				return FStateTreeTraceActiveStates{};
			});

	SAssignNew(EventsView, UE::StateTreeDebugger::SFrameEventsView, Descriptor->StateTree.Get());
}

FText FRewindDebuggerTrack::GetDisplayNameInternal() const
{
	if (Descriptor.IsValid())
	{
		return FText::FromString(FString::Printf(TEXT("%s StateTree (%s)")
			, *Descriptor->Name
			, *GetNameSafe(Descriptor->StateTree.Get())));
	}

	return LOCTEXT("StateTreeRewindDebuggerTrackName", "StateTreeInstance");
}

FSlateIcon FRewindDebuggerTrack::GetIconInternal()
{
	return Icon;
}

FName FRewindDebuggerTrack::GetNameInternal() const
{
	if (Descriptor.IsValid())
	{
		return *Descriptor->Name;
	}

	return "StateTreeDebuggerTrack";
}

uint64 FRewindDebuggerTrack::GetObjectIdInternal() const
{
	return ObjectId.GetMainId();
}

uint64 FRewindDebuggerTrack::GetChildElementIdInternal() const
{
	return ObjectId.GetChildElementId();
}

FInstanceEventCollection* FRewindDebuggerTrack::GetOrCreateEventCollection(const FStateTreeInstanceDebugId InstanceId)
{
	ensureMsgf(EventCollection.IsValid(), TEXT("Event collection is expected to be initialized"));
	if (EventCollection.InstanceId == InstanceId)
	{
		return &EventCollection;
	}

	return nullptr;
}

bool FRewindDebuggerTrack::UpdateInternal()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FStateTreeRewindDebuggerTrack::UpdateInternal);

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (const TraceServices::IAnalysisSession* Session = RewindDebugger->GetAnalysisSession())
	{
		const UStateTree* StateTree = Descriptor->StateTree.Get();

		ReadTrace(*Session
			, RewindDebugger->CurrentTraceTime()
			, /*ITraceReader*/this
			, FTraceFilter(InstanceTrackHelper.Get().GetInstanceId())
			, LastTraceReadTime);

		if (!FMath::IsNearlyEqual(LastUpdateScrubTime, RewindDebugger->GetScrubTime()))
		{
			const double InstanceLastActiveTime = Descriptor->IsInstanceActive() ? RewindDebugger->GetRecordingDuration() : Descriptor->Lifetime.GetUpperBoundValue();
			const double ScrubTime = RewindDebugger->GetScrubTime();
			LastUpdateScrubTime = ScrubTime;

			FStateTreeTraceActiveStates ActiveStates;
			const bool bTimelineDataChanged = InstanceTrackHelper.Get().RebuildEventData(StateTree
				, EventCollection
				, InstanceLastActiveTime
				, ScrubTime
				, &ActiveStates);

			const bool bActivateStatesChanged = ActiveStates != InstanceTrackHelper.Get().GetActiveStates();
			if (bActivateStatesChanged)
			{
				InstanceTrackHelper.Get().SetActiveStates(ActiveStates);
			}

			if (bTimelineDataChanged
				|| bActivateStatesChanged)
			{
				CompactTreeView->Refresh();

				FScrubState ScrubState({EventCollection});
				ScrubState.SetScrubTime(ScrubTime);
				ScrubState.SetEventCollectionIndex(0);
				EventsView->RequestRefresh(ScrubState);
				return true;
			}
		}
	}

	return false;
}

TSharedPtr<SWidget> FRewindDebuggerTrack::GetTimelineViewInternal()
{
	return InstanceTrackHelper.Get().CreateTimelineView();
}

TSharedPtr<SWidget> FRewindDebuggerTrack::GetDetailsViewInternal()
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Fill)
		[
			CompactTreeView.ToSharedRef()
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			EventsView.ToSharedRef()
		];
}

bool FRewindDebuggerTrack::HandleDoubleClickInternal()
{
	if (Descriptor.IsValid())
	{
		if (const UStateTree* StateTreeAsset = Descriptor->StateTree.Get())
		{
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(StateTreeAsset->GetPathName());
			return true;
		}
	}

	return false;
}


} // namespace UE::StateTreeDebugger
#undef LOCTEXT_NAMESPACE
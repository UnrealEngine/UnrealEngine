// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeRewindDebuggerTrack.h"

#include "Debugger/StateTreeDebugger.h"
#include "Debugger/StateTreeTraceProvider.h"
#include "Editor.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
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

FName FRewindDebuggerTrackCreator::GetTargetTypeNameInternal() const
{
	static const FName AssociatedObjectName("MassStateTreeSubsystem");
	return AssociatedObjectName;
}

//----------------------------------------------------------------------//
// FRewindDebuggerTrack
//----------------------------------------------------------------------//
FRewindDebuggerTrack::FRewindDebuggerTrack(const RewindDebugger::FObjectId& InObjectId)
	: EventCollection(FStateTreeInstanceDebugId(InObjectId.GetChildElementId()))
	, InstanceTrackHelper(new FInstanceTrackHelper(EventCollection.InstanceId, IRewindDebugger::Instance()->GetCurrentViewRange()))
	, ObjectId(InObjectId)
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);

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
}

FText FRewindDebuggerTrack::GetDisplayNameInternal() const
{
	if (Descriptor.IsValid())
	{
		return FText::FromString(Descriptor->Name);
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
		const double TraceTime = RewindDebugger->CurrentTraceTime();
		const UStateTree* StateTree = Descriptor->StateTree.Get();

		ReadTrace(*Session, TraceTime, /*ITraceReader*/this, FTraceFilter(InstanceTrackHelper.Get().GetInstanceId()), LastTraceReadTime);

		return InstanceTrackHelper.Get().RebuildEventData(StateTree
			, EventCollection
			, Descriptor->Lifetime
			, TraceTime
			, /*Active*/true);
	}

	return false;
}

TSharedPtr<SWidget> FRewindDebuggerTrack::GetTimelineViewInternal()
{
	return InstanceTrackHelper.Get().CreateTimelineView();
}

TSharedPtr<SWidget> FRewindDebuggerTrack::GetDetailsViewInternal()
{
	return DetailsView;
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
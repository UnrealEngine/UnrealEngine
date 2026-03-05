// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectTraceAnalysis.h"

#include "Containers/StringConv.h"
#include "HAL/LowLevelMemTracker.h"

// TraceServices
#include "Common/ProviderLock.h"
#include "Common/Utils.h"
#include "Model/ObjectProviderPrivate.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Definitions.h"
#include "TraceServices/Model/Strings.h"
#include "TraceServices/Model/ObjectProvider.h"

namespace TraceServices
{

FObjectAnalyzer::FObjectAnalyzer(IAnalysisSession& InSession, IEditableObjectProvider& InEditableObjectProvider)
	: Session(InSession)
	, EditableProvider(InEditableObjectProvider)
{
}

void FObjectAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	auto& Builder = Context.InterfaceBuilder;

	Builder.RouteEvent(RouteId_BeginSnapshot, "CoreUObject", "BeginSnapshot");
	Builder.RouteEvent(RouteId_EndSnapshot,   "CoreUObject", "EndSnapshot");
	Builder.RouteEvent(RouteId_ObjectSpec,    "CoreUObject", "ObjectSpec");
	Builder.RouteEvent(RouteId_ObjectRef,     "CoreUObject", "ObjectRef");
}

void FObjectAnalyzer::OnAnalysisEnd()
{
}

static const TCHAR* ReadString(const UE::Trace::IAnalyzer::FEventData& EventData, const IDefinitionProvider* DefinitionProvider, const ANSICHAR* FieldName)
{
	const int32 FieldIndex = EventData.GetTypeInfo().GetFieldIndex(FieldName);
	if (FieldIndex >= 0)
	{
		UE::Trace::FEventRef32 StringRef = EventData.GetReferenceValue<uint32>(FieldIndex);
		const FStringDefinition* StringDef = DefinitionProvider->Get<FStringDefinition>(StringRef);
		if (StringDef)
		{
			return StringDef->Display;
		}
	}
	return nullptr;
}

bool FObjectAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/ObjectAnalyzer"));

	const auto& EventData = Context.EventData;

	switch (RouteId)
	{

	case RouteId_BeginSnapshot:
	{
		if (CurrentSnapshot)
		{
			UE_LOG(LogTraceServices, Warning, TEXT("[UObj] Ignoring duplicate BeginSnapshot event."));
			break;
		}

		const uint32 ThreadId = Context.ThreadInfo.GetId();
		const uint64 Cycle = EventData.GetValue<uint64>("Cycle");
		const double Time = Context.EventTime.AsSeconds(Cycle);

		UE_LOG(LogTraceServices, Log, TEXT("[UObj] Tid=%u BeginSnapshot Time=%f"), ThreadId, Time);

		if (Time < SnapshotLastTime)
		{
			UE_LOG(LogTraceServices, Warning, TEXT("[UObj] Invalid timestamp for BeginSnapshot event (%f < %f; delta = %f)!"), Time, SnapshotLastTime, SnapshotLastTime - Time);
		}
		SnapshotLastTime = Time;

		{
			FProviderEditScopeLock _(EditableProvider);
			CurrentSnapshot = EditableProvider.BeginSnapshot(Time);
		}
		check(CurrentSnapshot);
		break;
	}

	case RouteId_EndSnapshot:
	{
		if (!CurrentSnapshot)
		{
			UE_LOG(LogTraceServices, Warning, TEXT("[UObj] Ignoring EndSnapshot event received without a matching BeginSnapshot event."));
			break;
		}

		const uint32 ThreadId = Context.ThreadInfo.GetId();
		const uint64 Cycle = EventData.GetValue<uint64>("Cycle");
		const double Time = Context.EventTime.AsSeconds(Cycle);

		UE_LOG(LogTraceServices, Log, TEXT("[UObj] Tid=%u EndSnapshot Time=%f (Duration=%f)"), ThreadId, Time, Time - SnapshotLastTime);

		if (Time < SnapshotLastTime)
		{
			UE_LOG(LogTraceServices, Warning, TEXT("[UObj] Invalid timestamp for EndSnapshot event (%f < %f; delta = %f)!"), Time, SnapshotLastTime, SnapshotLastTime - Time);
		}
		SnapshotLastTime = Time;

		{
			FProviderEditScopeLock _(EditableProvider);
			IObjectEditableSnapshot* Snapshot = EditableProvider.EndSnapshot(Time);
			if (Snapshot != nullptr)
			{
				check(Snapshot == CurrentSnapshot);
				UE_LOG(LogTraceServices, Log, TEXT("[UObj] Completed snapshot (%u objects, %u refs)."), Snapshot->GetNumObjects(), Snapshot->GetNumReferences());
				
				// debug
				//Snapshot->SaveAs(*FString::Printf(TEXT("D:/uobjects_%u.csv"), Snapshot->GetId()));
			}
			else
			{
				UE_LOG(LogTraceServices, Warning, TEXT("[UObj] Completed empty snapshot!"));
			}
		}
		CurrentSnapshot = nullptr;
		break;
	}

	case RouteId_ObjectSpec:
	{
		if (!CurrentSnapshot)
		{
			UE_LOG(LogTraceServices, Warning, TEXT("[UObj] Ignoring ObjectSpec event received outside a Begin-End Snapshot scope."));
			break;
		}

		const uint32 ThreadId = Context.ThreadInfo.GetId();

		uint32 Id = EventData.GetValue<uint32>("Id");
		uint32 ClassId = EventData.GetValue<uint32>("ClassId");
		uint32 OuterId = EventData.GetValue<uint32>("OuterId");
		uint32 PackageId = EventData.GetValue<uint32>("PackageId");
		uint32 Flags = EventData.GetValue<uint32>("Flags");

		int32 StructureSize = EventData.GetValue<int32>("StructureSize");
		uint64 SystemMemoryBytes = EventData.GetValue<uint64>("SystemMemoryBytes");
		uint64 VideoMemoryBytes = EventData.GetValue<uint64>("VideoMemoryBytes");

		//////////////////////////////////////////////////
		// Read Object's Name

		const TCHAR* PersistentName = nullptr;
#if 0
		const TraceServices::IDefinitionProvider* DefinitionProvider = TraceServices::ReadDefinitionProvider(Session);
		if (DefinitionProvider)
		{
			TraceServices::FProviderReadScopeLock DefinitionProviderReadLock(*DefinitionProvider);
			PersistentName = ReadString(EventData, DefinitionProvider, "Name");
		}
#endif
		if (!PersistentName)
		{
			FAnsiStringView NameAnsi;
			if (EventData.GetString("NameAnsi", NameAnsi) &&
				!NameAnsi.IsEmpty())
			{
				FAnalysisSessionEditScope _(Session);
				PersistentName = Session.StoreString(FString(NameAnsi));
			}
		}
		if (!PersistentName)
		{
			FWideStringView NameWide;
			if (EventData.GetString("NameWide", NameWide) &&
				!NameWide.IsEmpty())
			{
				FAnalysisSessionEditScope _(Session);
				PersistentName = Session.StoreString(NameWide);
			}
		}
		if (!PersistentName)
		{
			FAnalysisSessionEditScope _(Session);
			PersistentName = Session.StoreString(TEXTVIEW("<noname>"));
		}
		check(PersistentName != nullptr);

		const TCHAR* PersistentVersePath = nullptr;
		{
			FStringView VersePath;
			if (EventData.GetString("VersePath", VersePath) &&
				!VersePath.IsEmpty())
			{
				FAnalysisSessionEditScope _(Session);
				PersistentVersePath = Session.StoreString(VersePath);
			}
		}
		if (!PersistentVersePath)
		{
			FAnalysisSessionEditScope _(Session);
			PersistentVersePath = Session.StoreString(TEXTVIEW(""));
		}

		//////////////////////////////////////////////////

		FProviderEditScopeLock _(EditableProvider);
		FObjectInfo* Object = EditableProvider.AddObject(Id, ClassId, OuterId, PackageId, PersistentName, PersistentVersePath, Flags);
		if (Object)
		{
			Object->StructureSize = StructureSize;
			Object->SystemMemoryBytes = SystemMemoryBytes;
			Object->VideoMemoryBytes = VideoMemoryBytes;
		}
		else
		{
			UE_LOG(LogTraceServices, Error, TEXT("[UObj] Failed to add object with Id=%u (Name=\"%s\", VersePath=\"%s\")"), Id, PersistentName, PersistentVersePath);
		}
		break;
	}

	case RouteId_ObjectRef:
	{
		if (!CurrentSnapshot)
		{
			UE_LOG(LogTraceServices, Warning, TEXT("[UObj] Ignoring ObjectRef event received outside a Begin-End Snapshot scope."));
			break;
		}

		const uint32 ThreadId = Context.ThreadInfo.GetId();
		uint32 ReferencerId = EventData.GetValue<uint32>("ReferencerId");
		uint32 ObjectId = EventData.GetValue<uint32>("ObjectId");

		//UE_LOG(LogTraceServices, VeryVerbose, TEXT("[UObj] Tid=%u ObjectReference ReferencerSerial=%d ObjectSerial=%d"), ThreadId, ReferencerSerial, ObjectSerial);

		FProviderEditScopeLock _(EditableProvider);
		FObjectReferenceInfo* Reference = EditableProvider.AddObjectReference(ReferencerId, ObjectId);
		if (!Reference)
		{
			UE_LOG(LogTraceServices, Error, TEXT("[UObj] Failed to add reference (ReferencerId=%u, ObjectId=%u)"), ReferencerId, ObjectId);
		}
		break;
	}

	} // switch (RouteId)

	return true;
}

} // namespace TraceServices

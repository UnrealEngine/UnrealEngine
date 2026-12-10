// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SRenderTraceMaterialProxyView.h"
#include "IRenderTraceProvider.h"
#include "RenderTraceMaterialCacheRows.h"

namespace UE
{
namespace RenderTraceInsights
{

namespace MaterialProxyViewPrivate
{

const FName InvalidatedType(TEXT("Invalidated"));
const FName EvaluatedType(TEXT("Evaluated"));

// Describes what an evaluation did to one of the proxy's buffers.
static FString DescribeBufferTransition(const IRenderTraceProvider& Provider, uint32 PreviousID, uint32 NewID)
{
	if (NewID == INVALID_EVENT_ID && PreviousID == INVALID_EVENT_ID)
	{
		return TEXT("none");
	}

	if (NewID == PreviousID)
	{
		return FString::Printf(TEXT("updated in place: %s"), *RenderTraceFormat::UniformBuffer(Provider, NewID));
	}

	if (PreviousID == INVALID_EVENT_ID)
	{
		return FString::Printf(TEXT("new: %s"), *RenderTraceFormat::UniformBuffer(Provider, NewID));
	}

	return FString::Printf(TEXT("replaced %s with %s"), *RenderTraceFormat::UniformBuffer(Provider, PreviousID), *RenderTraceFormat::UniformBuffer(Provider, NewID));
}

// Short form of DescribeBufferTransition, for the Summary column.
static const TCHAR* GetShortTransition(uint32 PreviousID, uint32 NewID)
{
	if (NewID == INVALID_EVENT_ID)
	{
		return PreviousID == INVALID_EVENT_ID ? TEXT("no buffer") : TEXT("buffer dropped");
	}
	if (NewID == PreviousID)
	{
		return TEXT("in place");
	}
	return PreviousID == INVALID_EVENT_ID ? TEXT("new buffer") : TEXT("replaced buffer");
}

} //namespace MaterialProxyViewPrivate

void SRenderTraceMaterialProxyView::Construct(const FArguments& InArgs)
{
	ConstructView(InArgs._OnNavigate);
}

ERenderTraceObjectKind SRenderTraceMaterialProxyView::GetObjectKind() const
{
	return ERenderTraceObjectKind::MaterialProxy;
}

FString SRenderTraceMaterialProxyView::GetObjectTypeName() const
{
	return TEXT("Material proxy");
}

TArray<FRenderTraceColumn> SRenderTraceMaterialProxyView::GetListColumns() const
{
	return
	{
		{ TEXT("ID"), 70.0f },
		{ TEXT("Address"), 140.0f },
		{ TEXT("#"), 60.0f },
		{ TEXT("Name"), 0.0f },
		{ TEXT("Created"), 130.0f },
		{ TEXT("Destroyed"), 130.0f },
		{ TEXT("Lifetime"), 110.0f },
		{ TEXT("Recreations"), 80.0f },
		{ TEXT("Final serial"), 80.0f },
	};
}

TArray<FRenderTraceEventType> SRenderTraceMaterialProxyView::GetEventTypes() const
{
	using namespace MaterialProxyViewPrivate;
	return
	{
		{ MaterialCacheRows::CreatedType, TEXT("Created"), true },
		{ InvalidatedType, TEXT("Invalidated (recreate)"), true },
		{ EvaluatedType, TEXT("Evaluated"), true },
		{ MaterialCacheRows::NaniteBinRegisteredType, TEXT("Nanite bin registered"), false },
		{ MaterialCacheRows::NaniteBinUnregisteredType, TEXT("Nanite bin unregistered"), false },
		{ MaterialCacheRows::MeshDrawCommandsCachedType, TEXT("Mesh draw commands cached"), false },
		{ MaterialCacheRows::MeshDrawCommandsRemovedType, TEXT("Mesh draw commands removed"), false },
		{ MaterialCacheRows::StaleBinFoundType, TEXT("Stale Nanite bin found"), true },
		{ MaterialCacheRows::StaleBinMarkedType, TEXT("Primitive marked for bin rebuild"), false },
		{ MaterialCacheRows::DestroyedType, TEXT("Destroyed"), true },
	};
}

TArray<FRenderTraceTableDesc> SRenderTraceMaterialProxyView::GetTables() const
{
	FRenderTraceTableDesc Buffers;
	Buffers.Title = TEXT("Uniform buffers");
	Buffers.Columns =
	{
		{ TEXT("Uniform buffer"), 200.0f, true },
		{ TEXT("Buffer"), 60.0f },
		{ TEXT("Feature level"), 80.0f },
		{ TEXT("Assigned"), 110.0f },
		{ TEXT("Assigned serial"), 90.0f },
		{ TEXT("Released"), 110.0f },
		{ TEXT("Release serial"), 90.0f },
		{ TEXT("How"), 220.0f, true },
		{ TEXT("Destroyed"), 0.0f },
	};

	return { Buffers, MaterialCacheRows::GetConsumerTableDesc(true) };
}

void SRenderTraceMaterialProxyView::ReadObjectRows(const FRenderTraceReadContext& Context, TArray<FRenderTraceObjectRow>& OutRows) const
{
	const IRenderTraceProvider& Provider = Context.Provider;
	const int32 NumProxies = Provider.GetNumMaterialProxies();
	OutRows.Reserve(NumProxies);

	for (int32 ProxyIndex = 0; ProxyIndex < NumProxies; ++ProxyIndex)
	{
		const uint32 ID = static_cast<uint32>(ProxyIndex);
		const FMaterialProxyInstance& Proxy = Provider.GetMaterialProxy(ID);
		const FString Name = Proxy.Name ? Proxy.Name : TEXT("unknown");

		FRenderTraceObjectRow& Row = OutRows.AddDefaulted_GetRef();
		Row.ID = ID;
		Row.Address = Proxy.Address;
		Row.Name = Name;
		Row.Cells =
		{
			FString::Printf(TEXT("%u"), ID),
			RenderTraceFormat::Address(Proxy.Address),
			FString::Printf(TEXT("%u/%d"), Proxy.AddressInstanceIndex + 1, Provider.GetMaterialProxiesAtAddress(Proxy.Address).Num()),
			Name,
			RenderTraceFormat::CreateTime(Proxy.CreateTime, Proxy.bCreateObserved),
			RenderTraceFormat::DestroyTime(Proxy.DestroyTime, Proxy.bDestroyed, Proxy.bDestroyObserved),
			RenderTraceFormat::Lifetime(Proxy.CreateTime, Proxy.DestroyTime, Proxy.bDestroyed, Proxy.bCreateObserved, Proxy.bDestroyObserved),
			FString::Printf(TEXT("%u"), Proxy.NumRecreations),
			Proxy.LastSerialNumber != INDEX_NONE ? FString::Printf(TEXT("%d"), Proxy.LastSerialNumber) : FString(),
		};
	}
}

void SRenderTraceMaterialProxyView::ReadObjectDetails(const FRenderTraceReadContext& Context, uint32 ID, FRenderTraceObjectDetails& OutDetails) const
{
	if (ID >= static_cast<uint32>(Context.Provider.GetNumMaterialProxies()))
	{
		return;
	}

	const TArray<MaterialCacheRows::FConsumerInterval> ConsumerIntervals = MaterialCacheRows::PairConsumers(Context.Provider, Context.Provider.GetMaterialProxy(ID).EventIDs);
	ReadSummary(Context, ID, ConsumerIntervals, OutDetails.Summary);
	ReadEvents(Context, ID, OutDetails.Events);
	ReadBufferTable(Context, ID, OutDetails.Tables.AddDefaulted_GetRef());
	MaterialCacheRows::BuildConsumerTable(Context, ConsumerIntervals, true, OutDetails.Tables.AddDefaulted_GetRef());
}

void SRenderTraceMaterialProxyView::ReadSummary(const FRenderTraceReadContext& Context, uint32 ID, TConstArrayView<MaterialCacheRows::FConsumerInterval> ConsumerIntervals,
	TArray<FRenderTraceSection>& OutSummary) const
{
	using namespace MaterialCacheRows;

	const IRenderTraceProvider& Provider = Context.Provider;
	const FMaterialProxyInstance& Proxy = Provider.GetMaterialProxy(ID);

	FRenderTraceSection& Identity = OutSummary.AddDefaulted_GetRef();
	Identity.Title = TEXT("Identity");
	AddField(Identity, TEXT("Trace ID"), FString::Printf(TEXT("%u"), ID));
	AddField(Identity, TEXT("Address"), RenderTraceFormat::Address(Proxy.Address));
	AddField(Identity, TEXT("Instance"), FString::Printf(TEXT("%u of %d at this address"), Proxy.AddressInstanceIndex + 1, Provider.GetMaterialProxiesAtAddress(Proxy.Address).Num()));
	AddField(Identity, TEXT("Name"), Proxy.Name ? Proxy.Name : TEXT("unknown"));

	FRenderTraceSection& Lifetime = OutSummary.AddDefaulted_GetRef();
	Lifetime.Title = TEXT("Lifetime");
	AddField(Lifetime, TEXT("Created"), RenderTraceFormat::CreateTime(Proxy.CreateTime, Proxy.bCreateObserved), LinkToTime(Proxy.CreateTime, Proxy.bCreateObserved));
	AddField(Lifetime, TEXT("Destroyed"), RenderTraceFormat::DestroyTime(Proxy.DestroyTime, Proxy.bDestroyed, Proxy.bDestroyObserved), LinkToTime(Proxy.DestroyTime, Proxy.bDestroyed));
	if (Proxy.bDestroyed)
	{
		AddField(Lifetime, TEXT("Duration"), RenderTraceFormat::Lifetime(Proxy.CreateTime, Proxy.DestroyTime, Proxy.bDestroyed, Proxy.bCreateObserved, Proxy.bDestroyObserved));
	}

	// The last evaluation for each feature level gives the state the proxy ended up in, unless an invalidation released its buffers after it.
	TMap<uint8, uint32> LastEvaluations;
	uint32 LastInvalidationEventID = INVALID_EVENT_ID;
	int32 NumEvaluations = 0;
	TSet<uint64> UpdateIDs;
	for (const uint32 EventID : Proxy.EventIDs)
	{
		const FMaterialCacheEvent& Event = Provider.GetMaterialCacheEvent(EventID);
		if (Event.Type == EMaterialCacheEventType::ExpressionsEvaluated)
		{
			LastEvaluations.Add(Event.FeatureLevel, EventID);
			++NumEvaluations;
		}
		else if (Event.Type == EMaterialCacheEventType::CacheInvalidated)
		{
			LastInvalidationEventID = EventID;
			if (Event.UpdateID != 0)
			{
				UpdateIDs.Add(Event.UpdateID);
			}
		}
	}

	for (const TPair<uint8, uint32>& LastEvaluation : LastEvaluations)
	{
		const FMaterialCacheEvent& Event = Provider.GetMaterialCacheEvent(LastEvaluation.Value);
		FRenderTraceSection& FinalState = OutSummary.AddDefaulted_GetRef();
		FinalState.Title = FString::Printf(TEXT("Final state (%s)"), *RenderTraceFormat::FeatureLevel(LastEvaluation.Key));
		AddField(FinalState, TEXT("Last evaluated"), RenderTraceFormat::Time(Event.Timestamp), LinkToTime(Event.Timestamp, true));

		// Event IDs are in trace order. An invalidation recreates the buffers of every feature level, so the ones below were released
		// and the proxy had no current buffers until its next evaluation, which never came.
		if (LastInvalidationEventID != INVALID_EVENT_ID && LastInvalidationEventID > LastEvaluation.Value)
		{
			const FMaterialCacheEvent& InvalidationEvent = Provider.GetMaterialCacheEvent(LastInvalidationEventID);
			AddField(FinalState, TEXT("Invalidated after"), FString::Printf(TEXT("%s, not evaluated again before the end of the trace"),
				*RenderTraceFormat::Time(InvalidationEvent.Timestamp)), FRenderTraceLink::ToEvent(LastInvalidationEventID));
			AddField(FinalState, TEXT("Note"), TEXT("The buffers below were released by that invalidation; they are the last evaluated ones, not current ones."));
		}
		AddField(FinalState, TEXT("Serial"), FString::Printf(TEXT("%d"), Event.SerialNumber));
		AddField(FinalState, TEXT("Main buffer"), RenderTraceFormat::UniformBuffer(Provider, Event.UniformBufferID), LinkToBuffer(Event.UniformBufferID));
		AddField(FinalState, TEXT("VS buffer"), RenderTraceFormat::UniformBuffer(Provider, Event.UniformBufferVSID), LinkToBuffer(Event.UniformBufferVSID));
		AddField(FinalState, TEXT("FMaterial"), RenderTraceFormat::Address(Event.MaterialAddress));
		AddField(FinalState, TEXT("Shader map"), RenderTraceFormat::Address(Event.ShaderMapAddress));
		AddField(FinalState, TEXT("Main layout"), RenderTraceFormat::Address(Event.LayoutAddress));
		AddField(FinalState, TEXT("VS layout"), RenderTraceFormat::Address(Event.LayoutVSAddress));
	}

	// Update contexts report the instances they recache with their render proxy, which is the only link from a proxy to its material instance.
	FRenderTraceSection& RecachedBy = OutSummary.AddDefaulted_GetRef();
	RecachedBy.Title = TEXT("Recached by update contexts");
	const int32 NumUpdates = Provider.GetNumMaterialUpdates();
	for (int32 UpdateIndex = 0; UpdateIndex < NumUpdates; ++UpdateIndex)
	{
		const FMaterialUpdateRecord& Update = Provider.GetMaterialUpdate(static_cast<uint32>(UpdateIndex));
		for (const FMaterialUpdateInstance& Instance : Update.RecachedInstances)
		{
			if (Instance.ProxyID == ID)
			{
				AddField(RecachedBy, FString::Printf(TEXT("Update %llu"), Update.UpdateID),
					FString::Printf(TEXT("%s at %s"), Instance.Name ? Instance.Name : TEXT("unknown"), *RenderTraceFormat::Time(Instance.Timestamp)),
					LinkToUpdate(Provider, Update.UpdateID));
			}
		}
	}
	if (RecachedBy.Fields.IsEmpty())
	{
		AddField(RecachedBy, TEXT("Updates"), TEXT("none"));
	}

	const FConsumerCounts Counts = CountConsumers(Context, ConsumerIntervals, TOptional<double>());
	FRenderTraceSection& Counters = OutSummary.AddDefaulted_GetRef();
	Counters.Title = TEXT("Counts");
	AddField(Counters, TEXT("Recreations"), FString::Printf(TEXT("%u"), Proxy.NumRecreations));
	AddField(Counters, TEXT("Evaluations"), FString::Printf(TEXT("%d"), NumEvaluations));
	AddField(Counters, TEXT("Material updates"), FString::Printf(TEXT("%d"), UpdateIDs.Num()));
	AddField(Counters, TEXT("Uniform buffers"), FString::Printf(TEXT("%d"), Proxy.UniformBufferIDs.Num()));
	AddField(Counters, TEXT("Consumers at end of trace"), FString::Printf(TEXT("%d"), Counts.NumOpenAtEnd));
}

void SRenderTraceMaterialProxyView::ReadEvents(const FRenderTraceReadContext& Context, uint32 ID, TArray<FRenderTraceEventRow>& OutEvents) const
{
	using namespace MaterialProxyViewPrivate;
	using namespace MaterialCacheRows;

	const IRenderTraceProvider& Provider = Context.Provider;
	const FMaterialProxyInstance& Proxy = Provider.GetMaterialProxy(ID);
	int32 PreviousSerialNumber = INDEX_NONE;

	for (const uint32 EventID : Proxy.EventIDs)
	{
		const FMaterialCacheEvent& Event = Provider.GetMaterialCacheEvent(EventID);
		FRenderTraceEventRow& Row = OutEvents.AddDefaulted_GetRef();
		InitEventRow(Context, EventID, Row);

		if (IsConsumerEvent(Event.Type))
		{
			FillConsumerEventRow(Context, Event, false, true, Row);
			continue;
		}

		if (IsStaleBinEvent(Event.Type))
		{
			FillStaleBinEventRow(Context, Event, false, true, Row);
			continue;
		}

		switch (Event.Type)
		{
		case EMaterialCacheEventType::MaterialProxyCreated:
			Row.Type = CreatedType;
			Row.Event = TEXT("Created");
			Row.Summary = Proxy.Name ? Proxy.Name : TEXT("unknown");
			break;

		case EMaterialCacheEventType::MaterialProxyDestroyed:
			Row.Type = DestroyedType;
			Row.Event = TEXT("Destroyed");
			break;

		case EMaterialCacheEventType::CacheInvalidated:
		{
			Row.Type = InvalidatedType;
			Row.Event = TEXT("Invalidated (recreate)");
			Row.Serial = RenderTraceFormat::SerialWithGap(Event.SerialNumber, PreviousSerialNumber);
			PreviousSerialNumber = Event.SerialNumber;
			Row.Summary = FString::Printf(TEXT("Released %d buffer(s)"), Event.ReleasedUniformBufferIDs.Num());

			// The update is already in its own column, so the related object is the released buffer when there's only one.
			if (Event.ReleasedUniformBufferIDs.Num() == 1)
			{
				Row.Related = RenderTraceFormat::UniformBuffer(Provider, Event.ReleasedUniformBufferIDs[0]);
				Row.RelatedLink = LinkToBuffer(Event.ReleasedUniformBufferIDs[0]);
			}

			for (const uint32 ReleasedID : Event.ReleasedUniformBufferIDs)
			{
				AddField(Row.Details, TEXT("Released buffer"), RenderTraceFormat::UniformBuffer(Provider, ReleasedID), LinkToBuffer(ReleasedID));
			}
			break;
		}

		case EMaterialCacheEventType::ExpressionsEvaluated:
		{
			Row.Type = EvaluatedType;
			Row.Event = TEXT("Evaluated");
			Row.Serial = RenderTraceFormat::SerialWithGap(Event.SerialNumber, PreviousSerialNumber);
			PreviousSerialNumber = Event.SerialNumber;
			Row.Related = RenderTraceFormat::UniformBuffer(Provider, Event.UniformBufferID);
			Row.RelatedLink = LinkToBuffer(Event.UniformBufferID);
			Row.Summary = FString::Printf(TEXT("%s, %s"), GetShortTransition(Event.PreviousUniformBufferID, Event.UniformBufferID), *RenderTraceFormat::FeatureLevel(Event.FeatureLevel));

			AddField(Row.Details, TEXT("Main buffer"), DescribeBufferTransition(Provider, Event.PreviousUniformBufferID, Event.UniformBufferID), LinkToBuffer(Event.UniformBufferID));
			if (Event.PreviousUniformBufferID != Event.UniformBufferID && Event.PreviousUniformBufferID != INVALID_EVENT_ID)
			{
				AddField(Row.Details, TEXT("Previous main buffer"), RenderTraceFormat::UniformBuffer(Provider, Event.PreviousUniformBufferID), LinkToBuffer(Event.PreviousUniformBufferID));
			}
			AddField(Row.Details, TEXT("VS buffer"), DescribeBufferTransition(Provider, Event.PreviousUniformBufferVSID, Event.UniformBufferVSID), LinkToBuffer(Event.UniformBufferVSID));
			if (Event.PreviousUniformBufferVSID != Event.UniformBufferVSID && Event.PreviousUniformBufferVSID != INVALID_EVENT_ID)
			{
				AddField(Row.Details, TEXT("Previous VS buffer"), RenderTraceFormat::UniformBuffer(Provider, Event.PreviousUniformBufferVSID), LinkToBuffer(Event.PreviousUniformBufferVSID));
			}
			AddField(Row.Details, TEXT("Feature level"), RenderTraceFormat::FeatureLevel(Event.FeatureLevel));
			AddField(Row.Details, TEXT("FMaterial"), RenderTraceFormat::Address(Event.MaterialAddress));
			AddField(Row.Details, TEXT("Shader map"), RenderTraceFormat::Address(Event.ShaderMapAddress));
			AddField(Row.Details, TEXT("Main layout"), RenderTraceFormat::Address(Event.LayoutAddress));
			AddField(Row.Details, TEXT("VS layout"), RenderTraceFormat::Address(Event.LayoutVSAddress));
			break;
		}

		default:
			// Buffer-only events aren't linked to proxies.
			Row.Type = NAME_None;
			Row.Event = TEXT("Unexpected event");
			break;
		}
	}
}

void SRenderTraceMaterialProxyView::ReadBufferTable(const FRenderTraceReadContext& Context, uint32 ID, FRenderTraceTable& OutTable) const
{
	const IRenderTraceProvider& Provider = Context.Provider;
	const FMaterialProxyInstance& Proxy = Provider.GetMaterialProxy(ID);

	// Keep the descriptions in a local: a range-for over GetTables()[0].Columns would iterate an already destroyed temporary.
	const TArray<FRenderTraceTableDesc> Tables = GetTables();
	for (const FRenderTraceColumn& Column : Tables[0].Columns)
	{
		OutTable.Columns.Add(Column.Label);
	}
	OutTable.Title = TEXT("Uniform buffers");

	for (const uint32 BufferID : Proxy.UniformBufferIDs)
	{
		const FUniformBufferInstance& Buffer = Provider.GetUniformBuffer(BufferID);

		FString Role;
		FString FeatureLevelText;
		FString AssignedTime;
		FString AssignedSerial;
		if (Buffer.AssignEventID != INVALID_EVENT_ID)
		{
			const FMaterialCacheEvent& AssignEvent = Provider.GetMaterialCacheEvent(Buffer.AssignEventID);
			Role = RenderTraceFormat::BufferRole(AssignEvent.UniformBufferVSID == BufferID);
			FeatureLevelText = RenderTraceFormat::FeatureLevel(AssignEvent.FeatureLevel);
			AssignedTime = RenderTraceFormat::Time(AssignEvent.Timestamp);
			AssignedSerial = FString::Printf(TEXT("%d"), AssignEvent.SerialNumber);
		}
		else
		{
			// Assigned before the trace started; the proxy's release is the first traced event for it.
			AssignedTime = TEXT("not traced");
		}

		FString ReleasedTime = TEXT("-");
		FString ReleaseSerial;
		FString How = TEXT("still current");
		if (Buffer.ReleaseEventID != INVALID_EVENT_ID)
		{
			const FMaterialCacheEvent& ReleaseEvent = Provider.GetMaterialCacheEvent(Buffer.ReleaseEventID);
			if (Buffer.AssignEventID == INVALID_EVENT_ID && ReleaseEvent.Type == EMaterialCacheEventType::UniformBufferReleased)
			{
				Role = RenderTraceFormat::BufferRole(ReleaseEvent.bIsVS);
				FeatureLevelText = RenderTraceFormat::FeatureLevel(ReleaseEvent.FeatureLevel);
			}
			ReleasedTime = RenderTraceFormat::Time(ReleaseEvent.Timestamp);
			ReleaseSerial = FString::Printf(TEXT("%d"), ReleaseEvent.SerialNumber);
			if (ReleaseEvent.Type == EMaterialCacheEventType::UniformBufferReleased)
			{
				How = ReleaseEvent.UpdateID != 0 ? FString::Printf(TEXT("invalidation, update %llu"), ReleaseEvent.UpdateID) : TEXT("invalidation");
			}
			else
			{
				How = TEXT("replaced during evaluation");
			}
		}

		FRenderTraceTableRow& Row = OutTable.Rows.AddDefaulted_GetRef();
		Row.Cells =
		{
			RenderTraceFormat::UniformBuffer(Provider, BufferID),
			Role,
			FeatureLevelText,
			AssignedTime,
			AssignedSerial,
			ReleasedTime,
			ReleaseSerial,
			How,
			RenderTraceFormat::DestroyTime(Buffer.DestroyTime, Buffer.bDestroyed, Buffer.bDestroyObserved),
		};
		Row.Link = MaterialCacheRows::LinkToBuffer(BufferID);
	}
}

} //namespace RenderTraceInsights
} //namespace UE

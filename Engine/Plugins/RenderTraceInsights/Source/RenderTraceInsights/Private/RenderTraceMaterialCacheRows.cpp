// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderTraceMaterialCacheRows.h"
#include "IRenderTraceProvider.h"

namespace UE
{
namespace RenderTraceInsights
{
namespace MaterialCacheRows
{

const FName CreatedType(TEXT("Created"));
const FName DestroyedType(TEXT("Destroyed"));
const FName NaniteBinRegisteredType(TEXT("NaniteBinRegistered"));
const FName NaniteBinUnregisteredType(TEXT("NaniteBinUnregistered"));
const FName MeshDrawCommandsCachedType(TEXT("MeshDrawCommandsCached"));
const FName MeshDrawCommandsRemovedType(TEXT("MeshDrawCommandsRemoved"));
const FName StaleBinFoundType(TEXT("StaleBinFound"));
const FName StaleBinMarkedType(TEXT("StaleBinMarked"));

namespace Private
{

void AddStaleBinScanField(const IRenderTraceProvider& Provider, uint32 ScanRecordID, TArray<FRenderTraceField>& OutDetails)
{
	const FNaniteStaleBinScanRecord& Scan = Provider.GetNaniteStaleBinScan(ScanRecordID);
	AddField(OutDetails, TEXT("Stale bin scan"), FString::Printf(TEXT("%s (released buffer serial %u)"), *RenderTraceFormat::Time(Scan.Timestamp), Scan.ReleasedSerialNumber),
		FRenderTraceLink::ToTime(Scan.Timestamp));
}

void AddPrimitiveFields(const IRenderTraceProvider& Provider, uint32 PrimitiveID, TArray<FRenderTraceField>& OutDetails)
{
	if (PrimitiveID == INVALID_EVENT_ID)
	{
		return;
	}

	const FPrimitiveSceneInfoRecord& Primitive = Provider.GetPrimitiveSceneInfo(PrimitiveID);
	AddField(OutDetails, TEXT("Scene info"), RenderTraceFormat::Address(Primitive.Address));
	AddField(OutDetails, TEXT("Scene proxy"), RenderTraceFormat::Address(Primitive.SceneProxyAddress));
	AddField(OutDetails, TEXT("PrimitiveId"), FString::Printf(TEXT("%u"), Primitive.PrimitiveComponentId));
	AddField(OutDetails, TEXT("Owner"), Primitive.OwnerName ? Primitive.OwnerName : TEXT("unknown"));
	AddField(OutDetails, TEXT("Resource"), Primitive.ResourceName ? Primitive.ResourceName : TEXT("unknown"));
	AddField(OutDetails, TEXT("In scene"), FString::Printf(TEXT("%s to %s"),
		*RenderTraceFormat::CreateTime(Primitive.AddTime, Primitive.bAddObserved),
		Primitive.bRemoved ? *RenderTraceFormat::Time(Primitive.RemoveTime) : TEXT("end of trace")));
}

// The proxy is part of the key because a primitive can cache commands for several proxies which had no buffer yet; without it, their
// registrations would share a key and could be paired with each other's releases.
struct FConsumerKey
{
	uint32 PrimitiveID;
	uint32 ProxyID;
	uint32 BufferID;
	int32 BinID;
	uint8 MeshPass;
	bool bIsNanite;

	bool operator==(const FConsumerKey& Other) const
	{
		return PrimitiveID == Other.PrimitiveID && ProxyID == Other.ProxyID && BufferID == Other.BufferID && BinID == Other.BinID
			&& MeshPass == Other.MeshPass && bIsNanite == Other.bIsNanite;
	}

	friend uint32 GetTypeHash(const FConsumerKey& Key)
	{
		uint32 Hash = HashCombineFast(GetTypeHash(Key.PrimitiveID), GetTypeHash(Key.ProxyID));
		Hash = HashCombineFast(Hash, GetTypeHash(Key.BufferID));
		Hash = HashCombineFast(Hash, GetTypeHash(Key.BinID));
		return HashCombineFast(Hash, GetTypeHash(static_cast<uint32>(Key.MeshPass) | (Key.bIsNanite ? 0x100u : 0u)));
	}
};

bool IsNaniteEvent(EMaterialCacheEventType Type)
{
	return Type == EMaterialCacheEventType::NaniteBinRegistered || Type == EMaterialCacheEventType::NaniteBinUnregistered;
}

bool IsConsumerRegistration(EMaterialCacheEventType Type)
{
	return Type == EMaterialCacheEventType::NaniteBinRegistered || Type == EMaterialCacheEventType::MeshDrawCommandsCached;
}

FConsumerKey GetConsumerKey(const FMaterialCacheEvent& Event)
{
	const bool bIsNanite = IsNaniteEvent(Event.Type);
	return FConsumerKey{ Event.PrimitiveID, Event.ProxyID, Event.UniformBufferID, bIsNanite ? Event.BinID : INDEX_NONE, bIsNanite ? Event.MeshPass : uint8(0), bIsNanite };
}

} //namespace Private

TArray<FConsumerInterval> PairConsumers(const IRenderTraceProvider& Provider, TConstArrayView<uint32> EventIDs)
{
	using namespace Private;

	TArray<FConsumerInterval> Intervals;
	TMap<FConsumerKey, TArray<int32, TInlineAllocator<1>>> OpenIntervals;

	for (const uint32 EventID : EventIDs)
	{
		const FMaterialCacheEvent& Event = Provider.GetMaterialCacheEvent(EventID);
		if (!IsConsumerEvent(Event.Type))
		{
			continue;
		}

		const FConsumerKey Key = GetConsumerKey(Event);
		if (IsConsumerRegistration(Event.Type))
		{
			OpenIntervals.FindOrAdd(Key).Add(Intervals.Num());
			Intervals.Add(FConsumerInterval{ EventID });
		}
		else if (TArray<int32, TInlineAllocator<1>>* Open = OpenIntervals.Find(Key); Open && !Open->IsEmpty())
		{
			Intervals[Open->Pop()].ReleaseEventID = EventID;
		}
	}

	return Intervals;
}

void InitEventRow(const FRenderTraceReadContext& Context, uint32 EventID, FRenderTraceEventRow& OutRow)
{
	const FMaterialCacheEvent& Event = Context.Provider.GetMaterialCacheEvent(EventID);
	OutRow.EventID = EventID;
	OutRow.Time = RenderTraceFormat::Time(Event.Timestamp);
	OutRow.Thread = Context.GetThreadName(Event.ThreadID);
	OutRow.CallstackID = Event.CallstackID;
	if (Event.UpdateID != 0)
	{
		OutRow.Update = FString::Printf(TEXT("%llu"), Event.UpdateID);
		OutRow.UpdateLink = LinkToUpdate(Context.Provider, Event.UpdateID);
	}
}

bool IsConsumerEvent(EMaterialCacheEventType Type)
{
	switch (Type)
	{
	case EMaterialCacheEventType::NaniteBinRegistered:
	case EMaterialCacheEventType::NaniteBinUnregistered:
	case EMaterialCacheEventType::MeshDrawCommandsCached:
	case EMaterialCacheEventType::MeshDrawCommandsRemoved:
		return true;
	default:
		return false;
	}
}

void FillConsumerEventRow(const FRenderTraceReadContext& Context, const FMaterialCacheEvent& Event, bool bShowProxy, bool bShowBuffer, FRenderTraceEventRow& OutRow)
{
	const IRenderTraceProvider& Provider = Context.Provider;

	// Primitives don't have a view yet, so they're shown as plain values.
	OutRow.Related = RenderTraceFormat::Primitive(Provider, Event.PrimitiveID);
	OutRow.Serial = RenderTraceFormat::CapturedSerial(Event.SerialNumber, Event.ProxySerialNumber);

	Private::AddPrimitiveFields(Provider, Event.PrimitiveID, OutRow.Details);

	if (bShowProxy)
	{
		AddField(OutRow.Details, TEXT("Material proxy"), RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID), LinkToProxy(Event.ProxyID));
	}

	if (bShowBuffer)
	{
		AddField(OutRow.Details, TEXT("Uniform buffer"), RenderTraceFormat::UniformBuffer(Provider, Event.UniformBufferID), LinkToBuffer(Event.UniformBufferID));
	}

	AddField(OutRow.Details, TEXT("Captured serial"), FString::Printf(TEXT("%d"), Event.SerialNumber));
	AddField(OutRow.Details, TEXT("Proxy serial"), Event.ProxySerialNumber != INDEX_NONE ? FString::Printf(TEXT("%d (last traced)"), Event.ProxySerialNumber) : TEXT("unknown"));

	switch (Event.Type)
	{
	case EMaterialCacheEventType::NaniteBinRegistered:
	case EMaterialCacheEventType::NaniteBinUnregistered:
	{
		const bool bRegistered = Event.Type == EMaterialCacheEventType::NaniteBinRegistered;
		OutRow.Type = bRegistered ? NaniteBinRegisteredType : NaniteBinUnregisteredType;
		OutRow.Event = bRegistered ? TEXT("Nanite bin registered") : TEXT("Nanite bin unregistered");
		OutRow.Summary = FString::Printf(TEXT("%s, bin %d, ref count %s %u"), *RenderTraceFormat::MeshPass(Event.MeshPass), Event.BinID, bRegistered ? TEXT("after") : TEXT("before"), Event.RefCount);

		AddField(OutRow.Details, TEXT("Mesh pass"), RenderTraceFormat::MeshPass(Event.MeshPass));
		AddField(OutRow.Details, TEXT("Bin ID"), FString::Printf(TEXT("%d"), Event.BinID));
		AddField(OutRow.Details, TEXT("Bin index"), FString::Printf(TEXT("%u"), Event.BinIndex));
		if (bRegistered)
		{
			AddField(OutRow.Details, TEXT("Material section"), FString::Printf(TEXT("%u"), Event.MaterialSectionIndex));
			AddField(OutRow.Details, TEXT("Pipeline"), RenderTraceFormat::PipelineKind(Event.PipelineKind));
		}
		AddField(OutRow.Details, bRegistered ? TEXT("Ref count after") : TEXT("Ref count before"), FString::Printf(TEXT("%u"), Event.RefCount));

		if (Event.StaleBinScanID != INVALID_EVENT_ID)
		{
			OutRow.Summary += TEXT(", stale bin rebuild");
			AddField(OutRow.Details, TEXT("Released by"), TEXT("Nanite bin rebuild of a primitive marked by the stale bin scan"));
			Private::AddStaleBinScanField(Provider, Event.StaleBinScanID, OutRow.Details);
		}
		break;
	}
	case EMaterialCacheEventType::MeshDrawCommandsCached:
	case EMaterialCacheEventType::MeshDrawCommandsRemoved:
	{
		const bool bCached = Event.Type == EMaterialCacheEventType::MeshDrawCommandsCached;
		OutRow.Type = bCached ? MeshDrawCommandsCachedType : MeshDrawCommandsRemovedType;
		OutRow.Event = bCached ? TEXT("Mesh draw commands cached") : TEXT("Mesh draw commands removed");
		OutRow.Summary = FString::Printf(TEXT("%u commands for the primitive (%s)"), Event.NumCommands, bCached ? TEXT("approximate") : TEXT("derived"));

		AddField(OutRow.Details, TEXT("Commands"), FString::Printf(TEXT("%u (whole primitive)"), Event.NumCommands));
		if (bCached)
		{
			AddField(OutRow.Details, TEXT("Static meshes"), FString::Printf(TEXT("%u"), Event.NumStaticMeshes));
			AddField(OutRow.Details, TEXT("Note"), TEXT("Approximate: the buffer was read from the proxy when the commands were cached, not from the commands."));
		}
		else
		{
			AddField(OutRow.Details, TEXT("Note"), TEXT("Derived: the removal is attributed to the materials recorded when the commands were cached."));
		}
		break;
	}
	default:
		checkNoEntry();
		break;
	}
}

bool IsStaleBinEvent(EMaterialCacheEventType Type)
{
	return Type == EMaterialCacheEventType::NaniteStaleBinFound || Type == EMaterialCacheEventType::NaniteStaleBinPrimitiveMarked;
}

void FillStaleBinEventRow(const FRenderTraceReadContext& Context, const FMaterialCacheEvent& Event, bool bShowProxy, bool bShowBuffer, FRenderTraceEventRow& OutRow)
{
	const IRenderTraceProvider& Provider = Context.Provider;

	if (Event.Type == EMaterialCacheEventType::NaniteStaleBinFound)
	{
		OutRow.Type = StaleBinFoundType;
		OutRow.Event = TEXT("Stale Nanite bin found");
		OutRow.Serial = RenderTraceFormat::CapturedSerial(Event.SerialNumber, Event.ProxySerialNumber);
		OutRow.Summary = FString::Printf(TEXT("%s, bin %d, ref count %u"), *RenderTraceFormat::MeshPass(Event.MeshPass), Event.BinID, Event.RefCount);
		if (bShowProxy)
		{
			OutRow.Related = RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID);
			OutRow.RelatedLink = LinkToProxy(Event.ProxyID);
		}
		else
		{
			OutRow.Related = RenderTraceFormat::UniformBuffer(Provider, Event.UniformBufferID);
			OutRow.RelatedLink = LinkToBuffer(Event.UniformBufferID);
		}

		Private::AddStaleBinScanField(Provider, Event.StaleBinScanID, OutRow.Details);
		AddField(OutRow.Details, TEXT("Material proxy"), RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID), LinkToProxy(Event.ProxyID));
		AddField(OutRow.Details, TEXT("Stale buffer"), RenderTraceFormat::UniformBuffer(Provider, Event.UniformBufferID), LinkToBuffer(Event.UniformBufferID));
		AddField(OutRow.Details, TEXT("Proxy's current buffer"), RenderTraceFormat::UniformBuffer(Provider, Event.CurrentUniformBufferID), LinkToBuffer(Event.CurrentUniformBufferID));
		AddField(OutRow.Details, TEXT("Mesh pass"), RenderTraceFormat::MeshPass(Event.MeshPass));
		AddField(OutRow.Details, TEXT("Bin ID"), FString::Printf(TEXT("%d"), Event.BinID));
		AddField(OutRow.Details, TEXT("Bin index"), FString::Printf(TEXT("%u"), Event.BinIndex));
		AddField(OutRow.Details, TEXT("Ref count"), FString::Printf(TEXT("%u"), Event.RefCount));
		AddField(OutRow.Details, TEXT("Captured serial"), FString::Printf(TEXT("%d"), Event.SerialNumber));
		AddField(OutRow.Details, TEXT("Proxy serial"), Event.ProxySerialNumber != INDEX_NONE ? FString::Printf(TEXT("%d (last traced)"), Event.ProxySerialNumber) : TEXT("unknown"));
		return;
	}

	OutRow.Type = StaleBinMarkedType;
	OutRow.Event = TEXT("Primitive marked for bin rebuild");
	OutRow.Related = RenderTraceFormat::Primitive(Provider, Event.PrimitiveID);
	OutRow.Summary = FString::Printf(TEXT("%s, bin %d"), *RenderTraceFormat::MeshPass(Event.MeshPass), Event.BinID);

	Private::AddStaleBinScanField(Provider, Event.StaleBinScanID, OutRow.Details);
	Private::AddPrimitiveFields(Provider, Event.PrimitiveID, OutRow.Details);
	AddField(OutRow.Details, TEXT("Mesh pass"), RenderTraceFormat::MeshPass(Event.MeshPass));
	AddField(OutRow.Details, TEXT("Bin ID"), FString::Printf(TEXT("%d"), Event.BinID));
	if (Event.ProxyID == INVALID_EVENT_ID && Event.UniformBufferID == INVALID_EVENT_ID)
	{
		AddField(OutRow.Details, TEXT("Note"), TEXT("No stale bin with this ID in this mesh pass: the scan matches stale bin IDs across mesh passes."));
		return;
	}
	if (bShowProxy)
	{
		AddField(OutRow.Details, TEXT("Material proxy"), RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID), LinkToProxy(Event.ProxyID));
	}
	if (bShowBuffer)
	{
		AddField(OutRow.Details, TEXT("Stale buffer"), RenderTraceFormat::UniformBuffer(Provider, Event.UniformBufferID), LinkToBuffer(Event.UniformBufferID));
	}
}

FRenderTraceTableDesc GetConsumerTableDesc(bool bShowBuffer)
{
	FRenderTraceTableDesc Desc;
	Desc.Title = TEXT("Consumers");
	Desc.Columns.Add({ TEXT("Kind"), 120.0f, true });
	Desc.Columns.Add({ TEXT("Owner"), 260.0f, true });
	Desc.Columns.Add({ TEXT("PrimitiveId"), 80.0f, true });
	Desc.Columns.Add({ TEXT("Scene info"), 140.0f, true });
	if (bShowBuffer)
	{
		Desc.Columns.Add({ TEXT("Uniform buffer"), 200.0f, true });
	}
	Desc.Columns.Add({ TEXT("Mesh pass"), 110.0f, true });
	Desc.Columns.Add({ TEXT("Bin ID"), 60.0f, true });
	Desc.Columns.Add({ TEXT("Bin index"), 60.0f, true });
	Desc.Columns.Add({ TEXT("Pipeline"), 70.0f, true });
	Desc.Columns.Add({ TEXT("Captured serial"), 90.0f });
	Desc.Columns.Add({ TEXT("Acquired"), 110.0f });
	Desc.Columns.Add({ TEXT("Released"), 0.0f });
	return Desc;
}

void BuildConsumerTable(const FRenderTraceReadContext& Context, TConstArrayView<FConsumerInterval> ConsumerIntervals, bool bShowBuffer, FRenderTraceTable& OutTable)
{
	const IRenderTraceProvider& Provider = Context.Provider;
	const FRenderTraceTableDesc Desc = GetConsumerTableDesc(bShowBuffer);
	OutTable.Title = Desc.Title;
	for (const FRenderTraceColumn& Column : Desc.Columns)
	{
		OutTable.Columns.Add(Column.Label);
	}

	for (const FConsumerInterval& Interval : ConsumerIntervals)
	{
		const FMaterialCacheEvent& Event = Provider.GetMaterialCacheEvent(Interval.RegisterEventID);
		const bool bIsNanite = Private::IsNaniteEvent(Event.Type);

		FString OwnerName = TEXT("unknown");
		FString PrimitiveId;
		FString SceneInfo;
		if (Event.PrimitiveID != INVALID_EVENT_ID)
		{
			const FPrimitiveSceneInfoRecord& Primitive = Provider.GetPrimitiveSceneInfo(Event.PrimitiveID);
			OwnerName = Primitive.OwnerName ? Primitive.OwnerName : TEXT("unknown");
			PrimitiveId = FString::Printf(TEXT("%u"), Primitive.PrimitiveComponentId);
			SceneInfo = RenderTraceFormat::Address(Primitive.Address);
		}

		FRenderTraceTableRow& Row = OutTable.Rows.AddDefaulted_GetRef();
		Row.Cells.Add(bIsNanite ? TEXT("Nanite bin") : TEXT("Mesh draw commands"));
		Row.Cells.Add(OwnerName);
		Row.Cells.Add(PrimitiveId);
		Row.Cells.Add(SceneInfo);
		if (bShowBuffer)
		{
			Row.Cells.Add(RenderTraceFormat::UniformBuffer(Provider, Event.UniformBufferID));
		}
		Row.Cells.Add(bIsNanite ? RenderTraceFormat::MeshPass(Event.MeshPass) : FString());
		Row.Cells.Add(bIsNanite ? FString::Printf(TEXT("%d"), Event.BinID) : FString());
		Row.Cells.Add(bIsNanite ? FString::Printf(TEXT("%u"), Event.BinIndex) : FString());
		Row.Cells.Add(bIsNanite ? RenderTraceFormat::PipelineKind(Event.PipelineKind) : FString());
		Row.Cells.Add(FString::Printf(TEXT("%d"), Event.SerialNumber));
		Row.Cells.Add(RenderTraceFormat::Time(Event.Timestamp));
		Row.Cells.Add(Interval.ReleaseEventID != INVALID_EVENT_ID ? RenderTraceFormat::Time(Provider.GetMaterialCacheEvent(Interval.ReleaseEventID).Timestamp) : TEXT("-"));

		Row.Link = bShowBuffer ? LinkToBuffer(Event.UniformBufferID) : LinkToProxy(Event.ProxyID);

		// Everything known about the consumer. The acquire and release times link to the events, which are in the event list of both
		// the buffer and the proxy views.
		const FMaterialCacheEvent* ReleaseEvent = Interval.ReleaseEventID != INVALID_EVENT_ID ? &Provider.GetMaterialCacheEvent(Interval.ReleaseEventID) : nullptr;
		TArray<FRenderTraceField>& Details = Row.Details;
		AddField(Details, TEXT("Kind"), Row.Cells[0]);
		if (Event.PrimitiveID != INVALID_EVENT_ID)
		{
			const FPrimitiveSceneInfoRecord& Primitive = Provider.GetPrimitiveSceneInfo(Event.PrimitiveID);
			AddField(Details, TEXT("Owner"), OwnerName);
			AddField(Details, TEXT("Resource"), Primitive.ResourceName ? Primitive.ResourceName : TEXT("unknown"));
			AddField(Details, TEXT("PrimitiveId"), PrimitiveId);
			AddField(Details, TEXT("Scene info"), SceneInfo);
			AddField(Details, TEXT("Scene proxy"), RenderTraceFormat::Address(Primitive.SceneProxyAddress));
			AddField(Details, TEXT("Scene"), RenderTraceFormat::Address(Primitive.SceneAddress));
			AddField(Details, TEXT("Nanite"), Primitive.bIsNanite ? TEXT("yes") : TEXT("no"));
			AddField(Details, TEXT("In scene"), FString::Printf(TEXT("%s to %s"),
				*RenderTraceFormat::CreateTime(Primitive.AddTime, Primitive.bAddObserved),
				Primitive.bRemoved ? *RenderTraceFormat::Time(Primitive.RemoveTime) : TEXT("end of trace")));
		}
		AddField(Details, TEXT("Material proxy"), RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID), LinkToProxy(Event.ProxyID));
		AddField(Details, TEXT("Uniform buffer"), RenderTraceFormat::UniformBuffer(Provider, Event.UniformBufferID), LinkToBuffer(Event.UniformBufferID));

		if (bIsNanite)
		{
			AddField(Details, TEXT("Mesh pass"), RenderTraceFormat::MeshPass(Event.MeshPass));
			AddField(Details, TEXT("Bin ID"), FString::Printf(TEXT("%d"), Event.BinID));
			AddField(Details, TEXT("Bin index"), FString::Printf(TEXT("%u"), Event.BinIndex));
			AddField(Details, TEXT("Material section"), FString::Printf(TEXT("%u"), Event.MaterialSectionIndex));
			AddField(Details, TEXT("Pipeline"), RenderTraceFormat::PipelineKind(Event.PipelineKind));
		}
		else
		{
			AddField(Details, TEXT("Commands"), FString::Printf(TEXT("%u (whole primitive)"), Event.NumCommands));
			AddField(Details, TEXT("Static meshes"), FString::Printf(TEXT("%u"), Event.NumStaticMeshes));
		}

		AddField(Details, TEXT("Captured serial"), FString::Printf(TEXT("%d"), Event.SerialNumber));

		AddField(Details, TEXT("Acquired"), RenderTraceFormat::Time(Event.Timestamp), FRenderTraceLink::ToEvent(Interval.RegisterEventID));
		AddField(Details, TEXT("Acquired on"), Context.GetThreadName(Event.ThreadID));
		AddField(Details, TEXT("Proxy serial at acquire"), Event.ProxySerialNumber != INDEX_NONE ? FString::Printf(TEXT("%d (last traced)"), Event.ProxySerialNumber) : TEXT("unknown"));
		if (bIsNanite)
		{
			AddField(Details, TEXT("Ref count after acquire"), FString::Printf(TEXT("%u"), Event.RefCount));
		}

		if (ReleaseEvent)
		{
			AddField(Details, TEXT("Released"), RenderTraceFormat::Time(ReleaseEvent->Timestamp), FRenderTraceLink::ToEvent(Interval.ReleaseEventID));
			AddField(Details, TEXT("Released on"), Context.GetThreadName(ReleaseEvent->ThreadID));
			AddField(Details, TEXT("Held for"), RenderTraceFormat::Duration(ReleaseEvent->Timestamp - Event.Timestamp));
			AddField(Details, TEXT("Proxy serial at release"), ReleaseEvent->ProxySerialNumber != INDEX_NONE ? FString::Printf(TEXT("%d (last traced)"), ReleaseEvent->ProxySerialNumber) : TEXT("unknown"));
			if (bIsNanite)
			{
				AddField(Details, TEXT("Ref count before release"), FString::Printf(TEXT("%u"), ReleaseEvent->RefCount));
			}
			if (ReleaseEvent->StaleBinScanID != INVALID_EVENT_ID)
			{
				AddField(Details, TEXT("Released by"), TEXT("Nanite bin rebuild of a primitive marked by the stale bin scan"));
				Private::AddStaleBinScanField(Provider, ReleaseEvent->StaleBinScanID, Details);
			}
		}
		else
		{
			AddField(Details, TEXT("Released"), TEXT("not released before the end of the trace"));
		}
	}
}

FConsumerCounts CountConsumers(const FRenderTraceReadContext& Context, TConstArrayView<FConsumerInterval> ConsumerIntervals, TOptional<double> Time)
{
	const IRenderTraceProvider& Provider = Context.Provider;
	FConsumerCounts Counts;
	for (const FConsumerInterval& Interval : ConsumerIntervals)
	{
		const FMaterialCacheEvent& Event = Provider.GetMaterialCacheEvent(Interval.RegisterEventID);
		if (Private::IsNaniteEvent(Event.Type))
		{
			++Counts.NumNaniteRegistrations;
		}
		else
		{
			++Counts.NumMeshDrawCommandCaches;
		}

		const bool bReleased = Interval.ReleaseEventID != INVALID_EVENT_ID;
		if (!bReleased)
		{
			++Counts.NumOpenAtEnd;
		}

		if (Time.IsSet() && Event.Timestamp <= Time.GetValue() && (!bReleased || Provider.GetMaterialCacheEvent(Interval.ReleaseEventID).Timestamp > Time.GetValue()))
		{
			++Counts.NumOpenAtTime;
		}
	}
	return Counts;
}

FRenderTraceLink LinkToBuffer(uint32 ID)
{
	return FRenderTraceLink::ToObject(ERenderTraceObjectKind::UniformBuffer, ID);
}

FRenderTraceLink LinkToProxy(uint32 ID)
{
	return FRenderTraceLink::ToObject(ERenderTraceObjectKind::MaterialProxy, ID);
}

FRenderTraceLink LinkToUpdate(const IRenderTraceProvider& Provider, uint64 UpdateID)
{
	return UpdateID != 0 ? FRenderTraceLink::ToObject(ERenderTraceObjectKind::MaterialUpdate, Provider.FindMaterialUpdate(UpdateID)) : FRenderTraceLink();
}

FRenderTraceLink LinkToTime(double Time, bool bValid)
{
	return bValid ? FRenderTraceLink::ToTime(Time) : FRenderTraceLink();
}

} //namespace MaterialCacheRows
} //namespace RenderTraceInsights
} //namespace UE

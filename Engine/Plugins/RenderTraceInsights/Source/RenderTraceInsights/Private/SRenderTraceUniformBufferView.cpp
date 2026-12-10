// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SRenderTraceUniformBufferView.h"
#include "IRenderTraceProvider.h"
#include "RenderTraceMaterialCacheRows.h"

namespace UE
{
namespace RenderTraceInsights
{

namespace UniformBufferViewPrivate
{

const FName AssignedType(TEXT("AssignedToProxy"));
const FName UpdatedInPlaceType(TEXT("UpdatedInPlace"));
const FName ReplacedType(TEXT("ReplacedByEvaluation"));
const FName ReleasedType(TEXT("Released"));

// The role this buffer plays in an evaluation, and the buffers before and after it in that role.
struct FEvaluationRole
{
	bool bIsVS = false;
	uint32 NewID = INVALID_EVENT_ID;
	uint32 PreviousID = INVALID_EVENT_ID;
};

static FEvaluationRole GetEvaluationRole(const FMaterialCacheEvent& Event, uint32 BufferID)
{
	FEvaluationRole Role;
	Role.bIsVS = Event.UniformBufferID != BufferID && Event.PreviousUniformBufferID != BufferID;
	Role.NewID = Role.bIsVS ? Event.UniformBufferVSID : Event.UniformBufferID;
	Role.PreviousID = Role.bIsVS ? Event.PreviousUniformBufferVSID : Event.PreviousUniformBufferID;
	return Role;
}

static void AddEvaluationDetails(const FMaterialCacheEvent& Event, bool bIsVS, TArray<FRenderTraceField>& OutFields)
{
	AddField(OutFields, TEXT("Buffer"), RenderTraceFormat::BufferRole(bIsVS));
	AddField(OutFields, TEXT("Feature level"), RenderTraceFormat::FeatureLevel(Event.FeatureLevel));
	AddField(OutFields, TEXT("FMaterial"), RenderTraceFormat::Address(Event.MaterialAddress));
	AddField(OutFields, TEXT("Shader map"), RenderTraceFormat::Address(Event.ShaderMapAddress));
	AddField(OutFields, TEXT("Layout"), RenderTraceFormat::Address(bIsVS ? Event.LayoutVSAddress : Event.LayoutAddress));
}

} //namespace UniformBufferViewPrivate

void SRenderTraceUniformBufferView::Construct(const FArguments& InArgs)
{
	ConstructView(InArgs._OnNavigate);
}

ERenderTraceObjectKind SRenderTraceUniformBufferView::GetObjectKind() const
{
	return ERenderTraceObjectKind::UniformBuffer;
}

FString SRenderTraceUniformBufferView::GetObjectTypeName() const
{
	return TEXT("Uniform buffer");
}

TArray<FRenderTraceColumn> SRenderTraceUniformBufferView::GetListColumns() const
{
	return
	{
		{ TEXT("ID"), 70.0f },
		{ TEXT("Address"), 140.0f },
		{ TEXT("#"), 60.0f },
		{ TEXT("Owner"), 0.0f },
		{ TEXT("Created"), 130.0f },
		{ TEXT("Destroyed"), 130.0f },
		{ TEXT("Lifetime"), 110.0f },
	};
}

TArray<FRenderTraceEventType> SRenderTraceUniformBufferView::GetEventTypes() const
{
	using namespace UniformBufferViewPrivate;
	return
	{
		{ MaterialCacheRows::CreatedType, TEXT("Created"), true },
		{ AssignedType, TEXT("Assigned to proxy"), true },
		{ UpdatedInPlaceType, TEXT("Updated in place"), false },
		{ ReplacedType, TEXT("Replaced by evaluation"), true },
		{ ReleasedType, TEXT("Released"), true },
		{ MaterialCacheRows::NaniteBinRegisteredType, TEXT("Nanite bin registered"), true },
		{ MaterialCacheRows::NaniteBinUnregisteredType, TEXT("Nanite bin unregistered"), true },
		{ MaterialCacheRows::MeshDrawCommandsCachedType, TEXT("Mesh draw commands cached"), true },
		{ MaterialCacheRows::MeshDrawCommandsRemovedType, TEXT("Mesh draw commands removed"), true },
		{ MaterialCacheRows::StaleBinFoundType, TEXT("Stale Nanite bin found"), true },
		{ MaterialCacheRows::StaleBinMarkedType, TEXT("Primitive marked for bin rebuild"), true },
		{ MaterialCacheRows::DestroyedType, TEXT("Destroyed"), true },
	};
}

TArray<FRenderTraceTableDesc> SRenderTraceUniformBufferView::GetTables() const
{
	return { MaterialCacheRows::GetConsumerTableDesc(false) };
}

void SRenderTraceUniformBufferView::ReadObjectRows(const FRenderTraceReadContext& Context, TArray<FRenderTraceObjectRow>& OutRows) const
{
	const IRenderTraceProvider& Provider = Context.Provider;
	const int32 NumBuffers = Provider.GetNumUniformBuffers();
	OutRows.Reserve(NumBuffers);

	for (int32 BufferIndex = 0; BufferIndex < NumBuffers; ++BufferIndex)
	{
		const uint32 ID = static_cast<uint32>(BufferIndex);
		const FUniformBufferInstance& Buffer = Provider.GetUniformBuffer(ID);
		const FString Owner = Buffer.OwnerProxyID != INVALID_EVENT_ID ? RenderTraceFormat::MaterialProxy(Provider, Buffer.OwnerProxyID) : FString();

		FRenderTraceObjectRow& Row = OutRows.AddDefaulted_GetRef();
		Row.ID = ID;
		Row.Address = Buffer.Address;
		Row.Name = Owner;
		Row.Cells =
		{
			FString::Printf(TEXT("%u"), ID),
			RenderTraceFormat::Address(Buffer.Address),
			FString::Printf(TEXT("%u/%d"), Buffer.AddressInstanceIndex + 1, Provider.GetUniformBuffersAtAddress(Buffer.Address).Num()),
			Owner,
			RenderTraceFormat::CreateTime(Buffer.CreateTime, Buffer.bCreateObserved),
			RenderTraceFormat::DestroyTime(Buffer.DestroyTime, Buffer.bDestroyed, Buffer.bDestroyObserved),
			RenderTraceFormat::Lifetime(Buffer.CreateTime, Buffer.DestroyTime, Buffer.bDestroyed, Buffer.bCreateObserved, Buffer.bDestroyObserved),
		};
	}
}

void SRenderTraceUniformBufferView::ReadObjectDetails(const FRenderTraceReadContext& Context, uint32 ID, FRenderTraceObjectDetails& OutDetails) const
{
	if (ID >= static_cast<uint32>(Context.Provider.GetNumUniformBuffers()))
	{
		return;
	}

	const TArray<MaterialCacheRows::FConsumerInterval> ConsumerIntervals = MaterialCacheRows::PairConsumers(Context.Provider, Context.Provider.GetUniformBuffer(ID).EventIDs);
	ReadSummary(Context, ID, ConsumerIntervals, OutDetails.Summary);
	ReadEvents(Context, ID, OutDetails.Events);
	MaterialCacheRows::BuildConsumerTable(Context, ConsumerIntervals, false, OutDetails.Tables.AddDefaulted_GetRef());
}

void SRenderTraceUniformBufferView::ReadSummary(const FRenderTraceReadContext& Context, uint32 ID, TConstArrayView<MaterialCacheRows::FConsumerInterval> ConsumerIntervals,
	TArray<FRenderTraceSection>& OutSummary) const
{
	using namespace UniformBufferViewPrivate;
	using namespace MaterialCacheRows;

	const IRenderTraceProvider& Provider = Context.Provider;
	const FUniformBufferInstance& Buffer = Provider.GetUniformBuffer(ID);

	FRenderTraceSection& Identity = OutSummary.AddDefaulted_GetRef();
	Identity.Title = TEXT("Identity");
	AddField(Identity, TEXT("Trace ID"), FString::Printf(TEXT("%u"), ID));
	AddField(Identity, TEXT("Address"), RenderTraceFormat::Address(Buffer.Address));
	AddField(Identity, TEXT("Instance"), FString::Printf(TEXT("%u of %d at this address"), Buffer.AddressInstanceIndex + 1, Provider.GetUniformBuffersAtAddress(Buffer.Address).Num()));

	FRenderTraceSection& Lifetime = OutSummary.AddDefaulted_GetRef();
	Lifetime.Title = TEXT("Lifetime");
	AddField(Lifetime, TEXT("Created"), RenderTraceFormat::CreateTime(Buffer.CreateTime, Buffer.bCreateObserved), LinkToTime(Buffer.CreateTime, Buffer.bCreateObserved));
	AddField(Lifetime, TEXT("Destroyed"), RenderTraceFormat::DestroyTime(Buffer.DestroyTime, Buffer.bDestroyed, Buffer.bDestroyObserved), LinkToTime(Buffer.DestroyTime, Buffer.bDestroyed));
	if (Buffer.bDestroyed)
	{
		AddField(Lifetime, TEXT("Duration"), RenderTraceFormat::Lifetime(Buffer.CreateTime, Buffer.DestroyTime, Buffer.bDestroyed, Buffer.bCreateObserved, Buffer.bDestroyObserved));
	}

	FRenderTraceSection& Owner = OutSummary.AddDefaulted_GetRef();
	Owner.Title = TEXT("Owner");
	AddField(Owner, TEXT("Material proxy"), RenderTraceFormat::MaterialProxy(Provider, Buffer.OwnerProxyID), LinkToProxy(Buffer.OwnerProxyID));
	if (Buffer.AssignEventID != INVALID_EVENT_ID)
	{
		const FMaterialCacheEvent& AssignEvent = Provider.GetMaterialCacheEvent(Buffer.AssignEventID);
		const FEvaluationRole Role = GetEvaluationRole(AssignEvent, ID);
		AddField(Owner, TEXT("Assigned"), RenderTraceFormat::Time(AssignEvent.Timestamp), LinkToTime(AssignEvent.Timestamp, true));
		AddField(Owner, TEXT("Serial at assignment"), FString::Printf(TEXT("%d"), AssignEvent.SerialNumber));
		AddEvaluationDetails(AssignEvent, Role.bIsVS, Owner.Fields);
	}
	else
	{
		AddField(Owner, TEXT("Assigned"), TEXT("not traced"));
	}

	FRenderTraceSection& Release = OutSummary.AddDefaulted_GetRef();
	Release.Title = TEXT("Release");
	if (Buffer.ReleaseEventID != INVALID_EVENT_ID)
	{
		const FMaterialCacheEvent& ReleaseEvent = Provider.GetMaterialCacheEvent(Buffer.ReleaseEventID);
		AddField(Release, TEXT("Released"), RenderTraceFormat::Time(ReleaseEvent.Timestamp), LinkToTime(ReleaseEvent.Timestamp, true));
		AddField(Release, TEXT("Serial"), FString::Printf(TEXT("%d"), ReleaseEvent.SerialNumber));
		if (ReleaseEvent.Type == EMaterialCacheEventType::UniformBufferReleased)
		{
			AddField(Release, TEXT("How"), TEXT("Invalidation (recreate)"));
			AddField(Release, TEXT("Update"), ReleaseEvent.UpdateID != 0 ? FString::Printf(TEXT("%llu"), ReleaseEvent.UpdateID) : TEXT("none"), LinkToUpdate(Provider, ReleaseEvent.UpdateID));
			const uint32 UpdateRecordID = ReleaseEvent.UpdateID != 0 ? Provider.FindMaterialUpdate(ReleaseEvent.UpdateID) : INVALID_EVENT_ID;
			if (UpdateRecordID != INVALID_EVENT_ID)
			{
				AddField(Release, TEXT("Update kind"), RenderTraceFormat::MaterialUpdateKind(Provider.GetMaterialUpdate(UpdateRecordID)));
			}
		}
		else
		{
			const FEvaluationRole Role = GetEvaluationRole(ReleaseEvent, ID);
			AddField(Release, TEXT("How"), TEXT("Replaced during evaluation"));
			AddField(Release, TEXT("Replaced by"), Role.NewID != INVALID_EVENT_ID ? RenderTraceFormat::UniformBuffer(Provider, Role.NewID) : TEXT("none (VS buffer dropped)"), LinkToBuffer(Role.NewID));
		}
	}
	else
	{
		AddField(Release, TEXT("Released"), TEXT("not released by its owner"));
	}

	const FConsumerCounts Counts = CountConsumers(Context, ConsumerIntervals, Buffer.bDestroyed ? TOptional<double>(Buffer.DestroyTime) : TOptional<double>());
	FRenderTraceSection& Consumers = OutSummary.AddDefaulted_GetRef();
	Consumers.Title = TEXT("Consumers");
	AddField(Consumers, TEXT("Nanite bin registrations"), FString::Printf(TEXT("%d"), Counts.NumNaniteRegistrations));
	AddField(Consumers, TEXT("Mesh draw command caches"), FString::Printf(TEXT("%d"), Counts.NumMeshDrawCommandCaches));
	if (Buffer.bDestroyed)
	{
		AddField(Consumers, TEXT("Registered at destruction"), FString::Printf(TEXT("%d"), Counts.NumOpenAtTime));
	}
	AddField(Consumers, TEXT("Registered at end of trace"), FString::Printf(TEXT("%d"), Counts.NumOpenAtEnd));
}

void SRenderTraceUniformBufferView::ReadEvents(const FRenderTraceReadContext& Context, uint32 ID, TArray<FRenderTraceEventRow>& OutEvents) const
{
	using namespace UniformBufferViewPrivate;
	using namespace MaterialCacheRows;

	const IRenderTraceProvider& Provider = Context.Provider;
	const FUniformBufferInstance& Buffer = Provider.GetUniformBuffer(ID);
	int32 PreviousSerialNumber = INDEX_NONE;

	for (const uint32 EventID : Buffer.EventIDs)
	{
		const FMaterialCacheEvent& Event = Provider.GetMaterialCacheEvent(EventID);
		FRenderTraceEventRow& Row = OutEvents.AddDefaulted_GetRef();
		InitEventRow(Context, EventID, Row);

		if (IsConsumerEvent(Event.Type))
		{
			FillConsumerEventRow(Context, Event, true, false, Row);
			continue;
		}

		if (IsStaleBinEvent(Event.Type))
		{
			FillStaleBinEventRow(Context, Event, true, false, Row);
			continue;
		}

		switch (Event.Type)
		{
		case EMaterialCacheEventType::UniformBufferCreated:
			Row.Type = CreatedType;
			Row.Event = TEXT("Created");
			break;

		case EMaterialCacheEventType::UniformBufferDestroyed:
			Row.Type = DestroyedType;
			Row.Event = TEXT("Destroyed");
			break;

		case EMaterialCacheEventType::ExpressionsEvaluated:
		{
			const FEvaluationRole Role = GetEvaluationRole(Event, ID);
			Row.Serial = RenderTraceFormat::SerialWithGap(Event.SerialNumber, PreviousSerialNumber);
			PreviousSerialNumber = Event.SerialNumber;

			if (Role.NewID == ID && Role.PreviousID == ID)
			{
				Row.Type = UpdatedInPlaceType;
				Row.Event = TEXT("Updated in place");
				Row.Related = RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID);
				Row.RelatedLink = LinkToProxy(Event.ProxyID);
				Row.Summary = FString::Printf(TEXT("%s buffer, %s"), *RenderTraceFormat::BufferRole(Role.bIsVS), *RenderTraceFormat::FeatureLevel(Event.FeatureLevel));
			}
			else if (Role.NewID == ID)
			{
				Row.Type = AssignedType;
				Row.Event = TEXT("Assigned to proxy");
				Row.Related = RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID);
				Row.RelatedLink = LinkToProxy(Event.ProxyID);
				Row.Summary = FString::Printf(TEXT("%s buffer, %s"), *RenderTraceFormat::BufferRole(Role.bIsVS), *RenderTraceFormat::FeatureLevel(Event.FeatureLevel));
				AddField(Row.Details, TEXT("Previous buffer"), RenderTraceFormat::UniformBuffer(Provider, Role.PreviousID), LinkToBuffer(Role.PreviousID));
			}
			else
			{
				Row.Type = ReplacedType;
				Row.Event = TEXT("Replaced by evaluation");
				Row.Related = Role.NewID != INVALID_EVENT_ID ? RenderTraceFormat::UniformBuffer(Provider, Role.NewID) : TEXT("none (VS buffer dropped)");
				Row.RelatedLink = LinkToBuffer(Role.NewID);
				Row.Summary = FString::Printf(TEXT("%s buffer, %s"), *RenderTraceFormat::BufferRole(Role.bIsVS), *RenderTraceFormat::FeatureLevel(Event.FeatureLevel));
				AddField(Row.Details, TEXT("Material proxy"), RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID), LinkToProxy(Event.ProxyID));
			}

			AddEvaluationDetails(Event, Role.bIsVS, Row.Details);
			break;
		}

		case EMaterialCacheEventType::UniformBufferReleased:
		{
			Row.Type = ReleasedType;
			Row.Event = TEXT("Released (invalidation)");
			Row.Serial = RenderTraceFormat::SerialWithGap(Event.SerialNumber, PreviousSerialNumber);
			PreviousSerialNumber = Event.SerialNumber;
			Row.Related = RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID);
			Row.RelatedLink = LinkToProxy(Event.ProxyID);
			Row.Summary = FString::Printf(TEXT("%s buffer, %s"), *RenderTraceFormat::BufferRole(Event.bIsVS), *RenderTraceFormat::FeatureLevel(Event.FeatureLevel));

			AddField(Row.Details, TEXT("Buffer"), RenderTraceFormat::BufferRole(Event.bIsVS));
			AddField(Row.Details, TEXT("Feature level"), RenderTraceFormat::FeatureLevel(Event.FeatureLevel));
			AddField(Row.Details, TEXT("Invalidation"), Event.InvalidationEventID != INVALID_EVENT_ID
				? RenderTraceFormat::Time(Provider.GetMaterialCacheEvent(Event.InvalidationEventID).Timestamp)
				: TEXT("not traced"));
			break;
		}

		default:
			// Proxy-only events aren't linked to buffers.
			Row.Type = NAME_None;
			Row.Event = TEXT("Unexpected event");
			break;
		}
	}
}

} //namespace RenderTraceInsights
} //namespace UE

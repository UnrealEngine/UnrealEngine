// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SRenderTraceMaterialUpdateView.h"
#include "IRenderTraceProvider.h"
#include "RenderTraceMaterialCacheRows.h"

namespace UE
{
namespace RenderTraceInsights
{

namespace MaterialUpdateViewPrivate
{

const FName BeginType(TEXT("Begin"));
const FName EndType(TEXT("End"));
const FName MaterialType(TEXT("Material"));
const FName ComponentType(TEXT("ComponentDirtied"));
const FName StaticMeshComponentType(TEXT("StaticMeshComponentSelected"));
const FName InstanceType(TEXT("InstanceRecached"));
const FName SceneUpdateEnqueuedType(TEXT("SceneUpdateEnqueued"));
const FName SceneUpdateExecutedType(TEXT("SceneUpdateExecuted"));
const FName ShaderMapsAppliedType(TEXT("ShaderMapsApplied"));
const FName StaticMeshesQueuedType(TEXT("StaticMeshesQueued"));
const FName InvalidatedType(TEXT("ProxyInvalidated"));
const FName ReleasedType(TEXT("BufferReleased"));

// Must match the order of the tables returned by GetTables().
enum ETable : int32
{
	MaterialsTable,
	DirtiedComponentsTable,
	SelectedComponentsTable,
	RecachedInstancesTable,
	SceneUpdatesTable,
	InvalidationsTable,
	NumTables
};

// The rows of this view come from several arrays in the update record, so their IDs combine the source array with the index in it.
enum class ERowSource : uint32
{
	Begin,
	Material,
	Component,
	ShaderMapsApplied,
	Invalidation,
	Release,
	End,
	StaticMeshComponent,
	Instance,
	SceneUpdateEnqueued,
	SceneUpdateExecuted,
	StaticMeshesQueued
};

static uint32 MakeRowID(ERowSource Source, int32 Index)
{
	return (static_cast<uint32>(Source) << 28) | static_cast<uint32>(Index);
}

static FString NameOrUnknown(const TCHAR* Name)
{
	return Name ? FString(Name) : FString(TEXT("unknown"));
}

static bool IsUpdateContext(const FMaterialUpdateRecord& Update)
{
	return Update.bBeginObserved && Update.Source == EMaterialUpdateSource::UpdateContext;
}

static bool RecreatesRenderState(const FMaterialUpdateRecord& Update)
{
	return Update.RefreshMode == EMaterialUpdateRefreshMode::RecreateRenderStates || Update.RefreshMode == EMaterialUpdateRefreshMode::ReregisterComponents;
}

// Shared by the event details and the component tables' row details.
static void AddComponentFields(TArray<FRenderTraceField>& OutFields, const FMaterialUpdateComponent& Component)
{
	AddField(OutFields, TEXT("Name"), NameOrUnknown(Component.Name));
	AddField(OutFields, TEXT("PrimitiveId"), FString::Printf(TEXT("%u"), Component.PrimitiveComponentId));
	AddField(OutFields, TEXT("Scene proxy"), RenderTraceFormat::Address(Component.SceneProxyAddress));
	if (Component.PrimitiveSceneInfoAddress != 0)
	{
		AddField(OutFields, TEXT("Primitive scene info"), RenderTraceFormat::Address(Component.PrimitiveSceneInfoAddress));
	}
	AddField(OutFields, TEXT("Component"), RenderTraceFormat::Address(Component.ComponentInterfaceAddress));
	AddField(OutFields, TEXT("UObject"), Component.ComponentObjectAddress != 0 ? RenderTraceFormat::Address(Component.ComponentObjectAddress) : FString(TEXT("none (not a UObject)")));
	AddField(OutFields, TEXT("Used materials"), FString::Printf(TEXT("%d"), Component.UsedMaterials.Num()));
	for (const FMaterialUpdateUsedMaterial& UsedMaterial : Component.UsedMaterials)
	{
		AddField(OutFields, TEXT("Used material"), FString::Printf(TEXT("%s (%s)"), *NameOrUnknown(UsedMaterial.Name), *RenderTraceFormat::Address(UsedMaterial.MaterialInterfaceAddress)));
	}
}

static void AddInstanceFields(const IRenderTraceProvider& Provider, TArray<FRenderTraceField>& OutFields, const FMaterialUpdateInstance& Instance)
{
	using namespace MaterialCacheRows;

	AddField(OutFields, TEXT("Name"), NameOrUnknown(Instance.Name));
	AddField(OutFields, TEXT("Material instance"), RenderTraceFormat::Address(Instance.InstanceAddress));
	AddField(OutFields, TEXT("Parent"), RenderTraceFormat::Address(Instance.ParentAddress));
	AddField(OutFields, TEXT("Render proxy"), RenderTraceFormat::MaterialProxy(Provider, Instance.ProxyID), LinkToProxy(Instance.ProxyID));
	AddField(OutFields, TEXT("Static permutation"), Instance.bHasStaticPermutationResource ? TEXT("yes") : TEXT("no"));
}

// In a context which recreates render states, the first scene update is the teardown done by its global component context and the last
// one the recreation. Other contexts (and contexts whose end, and so refresh mode, wasn't traced) only have unrelated scene updates
// enqueued while they were active.
static FString GetScenePhase(const FMaterialUpdateRecord& Update, int32 Index, int32 NumSceneUpdates)
{
	if (!IsUpdateContext(Update) || !Update.bEndObserved || !RecreatesRenderState(Update))
	{
		return TEXT("Inside the update");
	}
	if (NumSceneUpdates == 1)
	{
		return TEXT("Teardown or rebuild");
	}
	if (Index == 0)
	{
		return TEXT("Teardown");
	}
	return Index == NumSceneUpdates - 1 ? FString(TEXT("Rebuild")) : FString(TEXT("Intermediate"));
}

// When the render thread finished its part of the update: applying the shader maps, queuing the static mesh update of the selected
// primitives, or executing the last scene update.
static bool GetRenderThreadTime(const FMaterialUpdateRecord& Update, double& OutTime)
{
	if (Update.bShaderMapsApplied)
	{
		OutTime = Update.ShaderMapsAppliedTime;
		return true;
	}
	if (Update.bStaticMeshesQueued)
	{
		OutTime = Update.StaticMeshesQueuedTime;
		return true;
	}
	if (!Update.SceneUpdates.IsEmpty() && Update.SceneUpdates.Last().bExecuted)
	{
		OutTime = Update.SceneUpdates.Last().ExecuteTime;
		return true;
	}
	return false;
}

static FString FormatLag(const FMaterialUpdateRecord& Update)
{
	double RenderThreadTime = 0.0;
	if (!Update.bBeginObserved || !GetRenderThreadTime(Update, RenderThreadTime))
	{
		return FString();
	}
	return RenderTraceFormat::Duration(RenderThreadTime - Update.BeginTime);
}

static int32 CountInvalidatedProxies(const IRenderTraceProvider& Provider, const FMaterialUpdateRecord& Update)
{
	TSet<uint32> ProxyIDs;
	for (const uint32 EventID : Update.InvalidationEventIDs)
	{
		ProxyIDs.Add(Provider.GetMaterialCacheEvent(EventID).ProxyID);
	}
	return ProxyIDs.Num();
}

static FString FormatReleasedBuffer(const IRenderTraceProvider& Provider, const FMaterialCacheEvent& ReleaseEvent)
{
	return FString::Printf(TEXT("%s (%s, %s)"), *RenderTraceFormat::UniformBuffer(Provider, ReleaseEvent.UniformBufferID),
		*RenderTraceFormat::BufferRole(ReleaseEvent.bIsVS), *RenderTraceFormat::FeatureLevel(ReleaseEvent.FeatureLevel));
}

// Hides the tables which don't apply to the kind of update, so that an empty visible table means there were no such rows.
static void SetTableVisibility(const FMaterialUpdateRecord& Update, TArray<FRenderTraceTable>& Tables)
{
	if (!Update.bBeginObserved || (IsUpdateContext(Update) && !Update.bEndObserved))
	{
		// Without a begin or end, what the update did is unknown, so only show what was traced.
		Tables[DirtiedComponentsTable].bVisible = !Update.Components.IsEmpty();
		Tables[SelectedComponentsTable].bVisible = !Update.StaticMeshComponents.IsEmpty();
		Tables[RecachedInstancesTable].bVisible = !Update.RecachedInstances.IsEmpty();
		Tables[SceneUpdatesTable].bVisible = !Update.SceneUpdates.IsEmpty();
		return;
	}

	// A table which doesn't apply to the kind of update is still shown when the update has rows for it, e.g. scene updates enqueued
	// inside a static draw lists context.
	const bool bUpdateContext = IsUpdateContext(Update);
	Tables[DirtiedComponentsTable].bVisible = !bUpdateContext || !Update.Components.IsEmpty();
	Tables[RecachedInstancesTable].bVisible = bUpdateContext || !Update.RecachedInstances.IsEmpty();
	Tables[SceneUpdatesTable].bVisible = (bUpdateContext && RecreatesRenderState(Update)) || !Update.SceneUpdates.IsEmpty();
	Tables[SelectedComponentsTable].bVisible = (bUpdateContext && Update.RefreshMode == EMaterialUpdateRefreshMode::StaticDrawLists)
		|| !Update.StaticMeshComponents.IsEmpty();
}

} //namespace MaterialUpdateViewPrivate

void SRenderTraceMaterialUpdateView::Construct(const FArguments& InArgs)
{
	ConstructView(InArgs._OnNavigate);
}

ERenderTraceObjectKind SRenderTraceMaterialUpdateView::GetObjectKind() const
{
	return ERenderTraceObjectKind::MaterialUpdate;
}

FString SRenderTraceMaterialUpdateView::GetObjectTypeName() const
{
	return TEXT("Material update");
}

bool SRenderTraceMaterialUpdateView::HasAddresses() const
{
	return false;
}

TArray<FRenderTraceColumn> SRenderTraceMaterialUpdateView::GetListColumns() const
{
	return
	{
		{ TEXT("ID"), 70.0f },
		{ TEXT("Update"), 70.0f },
		{ TEXT("Kind"), 240.0f },
		{ TEXT("Begin"), 130.0f },
		{ TEXT("Render thread"), 130.0f },
		{ TEXT("Lag"), 110.0f },
		{ TEXT("Materials"), 70.0f },
		{ TEXT("Components"), 80.0f },
		{ TEXT("Instances"), 70.0f },
		{ TEXT("Proxies"), 70.0f },
		{ TEXT("Buffers"), 0.0f },
	};
}

TArray<FRenderTraceEventType> SRenderTraceMaterialUpdateView::GetEventTypes() const
{
	using namespace MaterialUpdateViewPrivate;
	return
	{
		{ BeginType, TEXT("Begin"), true },
		{ EndType, TEXT("End"), true },
		{ MaterialType, TEXT("Material"), true },
		{ ComponentType, TEXT("Component dirtied"), false },
		{ StaticMeshComponentType, TEXT("Component selected"), false },
		{ InstanceType, TEXT("Instance recached"), true },
		{ SceneUpdateEnqueuedType, TEXT("Scene update enqueued"), true },
		{ SceneUpdateExecutedType, TEXT("Scene update executed"), true },
		{ ShaderMapsAppliedType, TEXT("Shader maps applied"), true },
		{ StaticMeshesQueuedType, TEXT("Static meshes queued"), true },
		{ InvalidatedType, TEXT("Proxy invalidated"), true },
		{ ReleasedType, TEXT("Buffer released"), true },
	};
}

TArray<FRenderTraceTableDesc> SRenderTraceMaterialUpdateView::GetTables() const
{
	using namespace MaterialUpdateViewPrivate;

	TArray<FRenderTraceTableDesc> Tables;
	Tables.SetNum(NumTables);

	Tables[MaterialsTable].Title = TEXT("Materials");
	Tables[MaterialsTable].Columns =
	{
		{ TEXT("Time"), 110.0f },
		{ TEXT("Name"), 0.0f, true },
		{ TEXT("Material interface"), 140.0f, true },
		{ TEXT("FMaterial"), 140.0f, true },
	};

	const TArray<FRenderTraceColumn> ComponentColumns =
	{
		{ TEXT("Time"), 110.0f },
		{ TEXT("Name"), 0.0f, true },
		{ TEXT("PrimitiveId"), 80.0f, true },
		{ TEXT("Scene proxy"), 140.0f, true },
		{ TEXT("Component"), 140.0f, true },
		{ TEXT("UObject"), 140.0f, true },
		{ TEXT("Used materials"), 90.0f },
	};

	Tables[DirtiedComponentsTable].Title = TEXT("Dirtied components");
	Tables[DirtiedComponentsTable].Columns = ComponentColumns;

	Tables[SelectedComponentsTable].Title = TEXT("Selected components");
	Tables[SelectedComponentsTable].Columns = ComponentColumns;
	Tables[SelectedComponentsTable].Columns.Insert({ TEXT("Primitive scene info"), 140.0f, true }, 4);

	Tables[RecachedInstancesTable].Title = TEXT("Recached instances");
	Tables[RecachedInstancesTable].Columns =
	{
		{ TEXT("Render proxy"), 240.0f, true },
		{ TEXT("Time"), 110.0f },
		{ TEXT("Name"), 0.0f, true },
		{ TEXT("Material instance"), 140.0f, true },
		{ TEXT("Parent"), 140.0f, true },
		{ TEXT("Static permutation"), 110.0f },
	};

	Tables[SceneUpdatesTable].Title = TEXT("Scene updates");
	Tables[SceneUpdatesTable].Columns =
	{
		{ TEXT("Phase"), 140.0f },
		{ TEXT("Scene update"), 90.0f },
		{ TEXT("Scenes"), 60.0f },
		{ TEXT("Enqueued"), 110.0f },
		{ TEXT("Executed"), 110.0f },
		{ TEXT("Lag"), 0.0f },
	};

	Tables[InvalidationsTable].Title = TEXT("Invalidations");
	Tables[InvalidationsTable].Columns =
	{
		{ TEXT("Material proxy"), 0.0f, true },
		{ TEXT("Time"), 110.0f },
		{ TEXT("Serial"), 60.0f },
		{ TEXT("Released buffers"), 360.0f, true },
		{ TEXT("Destroyed"), 130.0f },
	};

	return Tables;
}

void SRenderTraceMaterialUpdateView::ReadObjectRows(const FRenderTraceReadContext& Context, TArray<FRenderTraceObjectRow>& OutRows) const
{
	using namespace MaterialUpdateViewPrivate;

	const IRenderTraceProvider& Provider = Context.Provider;
	const int32 NumUpdates = Provider.GetNumMaterialUpdates();
	OutRows.Reserve(NumUpdates);

	for (int32 UpdateIndex = 0; UpdateIndex < NumUpdates; ++UpdateIndex)
	{
		const uint32 ID = static_cast<uint32>(UpdateIndex);
		const FMaterialUpdateRecord& Update = Provider.GetMaterialUpdate(ID);

		FRenderTraceObjectRow& Row = OutRows.AddDefaulted_GetRef();
		Row.ID = ID;
		Row.Address = Update.UpdateID;

		// Lets the name filter find the updates which touched a given material, instance or component.
		for (const FMaterialUpdateMaterial& Material : Update.Materials)
		{
			Row.Name += NameOrUnknown(Material.Name) + TEXT("\n");
		}
		for (const FMaterialUpdateInstance& Instance : Update.RecachedInstances)
		{
			Row.Name += NameOrUnknown(Instance.Name) + TEXT("\n");
		}
		for (const FMaterialUpdateComponent& Component : Update.Components)
		{
			Row.Name += NameOrUnknown(Component.Name) + TEXT("\n");
		}
		for (const FMaterialUpdateComponent& Component : Update.StaticMeshComponents)
		{
			Row.Name += NameOrUnknown(Component.Name) + TEXT("\n");
		}

		double RenderThreadTime = 0.0;
		const bool bHasRenderThreadTime = GetRenderThreadTime(Update, RenderThreadTime);

		// Recreating or reregistering refreshes every registered component, which isn't traced per component.
		const FString ComponentsText = IsUpdateContext(Update) && RecreatesRenderState(Update)
			? FString(TEXT("all"))
			: FString::Printf(TEXT("%d"), Update.Components.Num() + Update.StaticMeshComponents.Num());

		Row.Cells =
		{
			FString::Printf(TEXT("%u"), ID),
			FString::Printf(TEXT("%llu"), Update.UpdateID),
			RenderTraceFormat::MaterialUpdateKind(Update),
			RenderTraceFormat::CreateTime(Update.BeginTime, Update.bBeginObserved),
			bHasRenderThreadTime ? RenderTraceFormat::Time(RenderThreadTime) : FString(TEXT("not traced")),
			FormatLag(Update),
			FString::Printf(TEXT("%d"), Update.Materials.Num()),
			ComponentsText,
			FString::Printf(TEXT("%d"), Update.RecachedInstances.Num()),
			FString::Printf(TEXT("%d"), CountInvalidatedProxies(Provider, Update)),
			FString::Printf(TEXT("%d"), Update.ReleaseEventIDs.Num()),
		};
	}
}

void SRenderTraceMaterialUpdateView::ReadObjectDetails(const FRenderTraceReadContext& Context, uint32 ID, FRenderTraceObjectDetails& OutDetails) const
{
	if (ID >= static_cast<uint32>(Context.Provider.GetNumMaterialUpdates()))
	{
		return;
	}

	ReadSummary(Context, ID, OutDetails.Summary);
	ReadEvents(Context, ID, OutDetails.Events);
	ReadTables(Context, ID, OutDetails.Tables);
}

void SRenderTraceMaterialUpdateView::ReadSummary(const FRenderTraceReadContext& Context, uint32 ID, TArray<FRenderTraceSection>& OutSummary) const
{
	using namespace MaterialUpdateViewPrivate;
	using namespace MaterialCacheRows;

	const IRenderTraceProvider& Provider = Context.Provider;
	const FMaterialUpdateRecord& Update = Provider.GetMaterialUpdate(ID);
	const bool bUpdateContext = IsUpdateContext(Update);

	FRenderTraceSection& Identity = OutSummary.AddDefaulted_GetRef();
	Identity.Title = TEXT("Identity");
	AddField(Identity, TEXT("Trace ID"), FString::Printf(TEXT("%u"), ID));
	AddField(Identity, TEXT("Update ID"), FString::Printf(TEXT("%llu"), Update.UpdateID));
	AddField(Identity, TEXT("Source"), Update.bBeginObserved ? RenderTraceFormat::MaterialUpdateSource(Update.Source) : FString(TEXT("unknown (began before the trace)")));
	if (bUpdateContext)
	{
		AddField(Identity, TEXT("Options"), RenderTraceFormat::MaterialUpdateOptions(Update.Options));
		AddField(Identity, TEXT("Refresh"), Update.bEndObserved ? RenderTraceFormat::MaterialUpdateRefreshMode(Update.RefreshMode) : FString(TEXT("not traced (no end)")));
		if (Update.bEndObserved)
		{
			AddField(Identity, TEXT("Processed"), Update.bProcessed ? TEXT("yes") : TEXT("no (shader platform not active)"));
		}
	}

	FRenderTraceSection& GameThread = OutSummary.AddDefaulted_GetRef();
	GameThread.Title = TEXT("Game thread");
	AddField(GameThread, TEXT("Begin"), RenderTraceFormat::CreateTime(Update.BeginTime, Update.bBeginObserved), LinkToTime(Update.BeginTime, Update.bBeginObserved));
	if (bUpdateContext)
	{
		AddField(GameThread, TEXT("End"), Update.bEndObserved ? RenderTraceFormat::Time(Update.EndTime) : FString(TEXT("not traced")), LinkToTime(Update.EndTime, Update.bEndObserved));
		if (Update.bEndObserved)
		{
			AddField(GameThread, TEXT("Duration"), RenderTraceFormat::Duration(Update.EndTime - Update.BeginTime));
		}
	}
	if (Update.bBeginObserved)
	{
		AddField(GameThread, TEXT("Thread"), Context.GetThreadName(Update.BeginThreadID));
		AddField(GameThread, TEXT("Callstack"), Update.CallstackID != 0 ? TEXT("select the Begin event") : TEXT("not recorded"));
	}
	AddField(GameThread, TEXT("Materials"), FString::Printf(TEXT("%d"), Update.Materials.Num()));
	if (!bUpdateContext || !Update.Components.IsEmpty())
	{
		AddField(GameThread, TEXT("Dirtied components"), FString::Printf(TEXT("%d"), Update.Components.Num()));
	}
	if (bUpdateContext)
	{
		AddField(GameThread, TEXT("Recached instances"), FString::Printf(TEXT("%d"), Update.RecachedInstances.Num()));
	}
	if (!Update.StaticMeshComponents.IsEmpty() || Update.RefreshMode == EMaterialUpdateRefreshMode::StaticDrawLists)
	{
		AddField(GameThread, TEXT("Selected components"), FString::Printf(TEXT("%d"), Update.StaticMeshComponents.Num()));
	}

	FRenderTraceSection& RenderThread = OutSummary.AddDefaulted_GetRef();
	RenderThread.Title = TEXT("Render thread");
	if (Update.bShaderMapsApplied)
	{
		AddField(RenderThread, TEXT("Shader maps applied"), RenderTraceFormat::Time(Update.ShaderMapsAppliedTime), LinkToTime(Update.ShaderMapsAppliedTime, true));
		AddField(RenderThread, TEXT("Thread"), Context.GetThreadName(Update.ShaderMapsAppliedThreadID));
		if (Update.bBeginObserved)
		{
			AddField(RenderThread, TEXT("Lag after begin"), FormatLag(Update));
		}
		AddField(RenderThread, TEXT("Materials applied"), FString::Printf(TEXT("%u"), Update.NumAppliedMaterials));
		AddField(RenderThread, TEXT("Feature levels"), RenderTraceFormat::FeatureLevelMask(Update.FeatureLevelMask));
	}
	else if (!bUpdateContext)
	{
		AddField(RenderThread, TEXT("Shader maps applied"), TEXT("not traced"));
	}

	if (!Update.SceneUpdates.IsEmpty() || (bUpdateContext && RecreatesRenderState(Update)))
	{
		AddField(RenderThread, TEXT("Scene updates"), FString::Printf(TEXT("%d"), Update.SceneUpdates.Num()));
		for (int32 Index = 0; Index < Update.SceneUpdates.Num(); ++Index)
		{
			const FMaterialUpdateSceneUpdate& SceneUpdate = Update.SceneUpdates[Index];
			AddField(RenderThread, FString::Printf(TEXT("%s executed"), *GetScenePhase(Update, Index, Update.SceneUpdates.Num())),
				SceneUpdate.bExecuted ? RenderTraceFormat::Time(SceneUpdate.ExecuteTime) : FString(TEXT("not traced")), LinkToTime(SceneUpdate.ExecuteTime, SceneUpdate.bExecuted));
		}
	}

	if (Update.bStaticMeshesQueued)
	{
		AddField(RenderThread, TEXT("Static meshes queued"), RenderTraceFormat::Time(Update.StaticMeshesQueuedTime), LinkToTime(Update.StaticMeshesQueuedTime, true));
		AddField(RenderThread, TEXT("Primitives"), FString::Printf(TEXT("%u"), Update.NumStaticMeshPrimitives));
	}
	else if (Update.RefreshMode == EMaterialUpdateRefreshMode::StaticDrawLists)
	{
		AddField(RenderThread, TEXT("Static meshes queued"), TEXT("not traced"));
	}

	AddField(RenderThread, TEXT("Invalidated proxies"), FString::Printf(TEXT("%d"), CountInvalidatedProxies(Provider, Update)));
	AddField(RenderThread, TEXT("Released buffers"), FString::Printf(TEXT("%d"), Update.ReleaseEventIDs.Num()));
}

void SRenderTraceMaterialUpdateView::ReadEvents(const FRenderTraceReadContext& Context, uint32 ID, TArray<FRenderTraceEventRow>& OutEvents) const
{
	using namespace MaterialUpdateViewPrivate;
	using namespace MaterialCacheRows;

	const IRenderTraceProvider& Provider = Context.Provider;
	const FMaterialUpdateRecord& Update = Provider.GetMaterialUpdate(ID);

	// Rows are gathered from several arrays and then sorted by time.
	TArray<TPair<double, FRenderTraceEventRow>> TimedRows;

	auto AddUpdateRow = [&](ERowSource Source, int32 Index, FName Type, double Time, uint32 ThreadID, const TCHAR* EventName) -> FRenderTraceEventRow&
	{
		FRenderTraceEventRow Row;
		Row.EventID = MakeRowID(Source, Index);
		Row.Type = Type;
		Row.Time = RenderTraceFormat::Time(Time);
		Row.Thread = Context.GetThreadName(ThreadID);
		Row.Event = EventName;
		return TimedRows.Emplace_GetRef(Time, MoveTemp(Row)).Value;
	};

	if (Update.bBeginObserved)
	{
		FRenderTraceEventRow& Row = AddUpdateRow(ERowSource::Begin, 0, BeginType, Update.BeginTime, Update.BeginThreadID, TEXT("Begin"));
		Row.Summary = IsUpdateContext(Update)
			? RenderTraceFormat::MaterialUpdateOptions(Update.Options)
			: RenderTraceFormat::MaterialUpdateSource(Update.Source);
		Row.CallstackID = Update.CallstackID;
		AddField(Row.Details, TEXT("Source"), RenderTraceFormat::MaterialUpdateSource(Update.Source));
		if (IsUpdateContext(Update))
		{
			AddField(Row.Details, TEXT("Options"), RenderTraceFormat::MaterialUpdateOptions(Update.Options));
		}
	}

	if (Update.bEndObserved)
	{
		FRenderTraceEventRow& Row = AddUpdateRow(ERowSource::End, 0, EndType, Update.EndTime, Update.EndThreadID, TEXT("End"));
		Row.Summary = FString::Printf(TEXT("%s%s"), *RenderTraceFormat::MaterialUpdateRefreshMode(Update.RefreshMode), Update.bProcessed ? TEXT("") : TEXT(", not processed"));
		AddField(Row.Details, TEXT("Refresh"), RenderTraceFormat::MaterialUpdateRefreshMode(Update.RefreshMode));
		AddField(Row.Details, TEXT("Processed"), Update.bProcessed ? TEXT("yes") : TEXT("no (shader platform not active)"));
	}

	for (int32 MaterialIndex = 0; MaterialIndex < Update.Materials.Num(); ++MaterialIndex)
	{
		const FMaterialUpdateMaterial& Material = Update.Materials[MaterialIndex];
		FRenderTraceEventRow& Row = AddUpdateRow(ERowSource::Material, MaterialIndex, MaterialType, Material.Timestamp, Material.ThreadID, TEXT("Material"));
		Row.Related = NameOrUnknown(Material.Name);
		AddField(Row.Details, TEXT("Name"), NameOrUnknown(Material.Name));
		AddField(Row.Details, TEXT("Material interface"), RenderTraceFormat::Address(Material.MaterialInterfaceAddress));
		AddField(Row.Details, TEXT("FMaterial"), RenderTraceFormat::Address(Material.MaterialAddress));
	}

	for (int32 ComponentIndex = 0; ComponentIndex < Update.Components.Num(); ++ComponentIndex)
	{
		const FMaterialUpdateComponent& Component = Update.Components[ComponentIndex];
		FRenderTraceEventRow& Row = AddUpdateRow(ERowSource::Component, ComponentIndex, ComponentType, Component.Timestamp, Component.ThreadID, TEXT("Component dirtied"));
		Row.Related = NameOrUnknown(Component.Name);
		Row.Summary = FString::Printf(TEXT("PrimitiveId %u, %d used materials"), Component.PrimitiveComponentId, Component.UsedMaterials.Num());
		AddComponentFields(Row.Details, Component);
	}

	for (int32 ComponentIndex = 0; ComponentIndex < Update.StaticMeshComponents.Num(); ++ComponentIndex)
	{
		const FMaterialUpdateComponent& Component = Update.StaticMeshComponents[ComponentIndex];
		FRenderTraceEventRow& Row = AddUpdateRow(ERowSource::StaticMeshComponent, ComponentIndex, StaticMeshComponentType, Component.Timestamp, Component.ThreadID, TEXT("Component selected"));
		Row.Related = NameOrUnknown(Component.Name);
		Row.Summary = FString::Printf(TEXT("PrimitiveId %u, %d used materials"), Component.PrimitiveComponentId, Component.UsedMaterials.Num());
		AddComponentFields(Row.Details, Component);
	}

	for (int32 InstanceIndex = 0; InstanceIndex < Update.RecachedInstances.Num(); ++InstanceIndex)
	{
		const FMaterialUpdateInstance& Instance = Update.RecachedInstances[InstanceIndex];
		FRenderTraceEventRow& Row = AddUpdateRow(ERowSource::Instance, InstanceIndex, InstanceType, Instance.Timestamp, Instance.ThreadID, TEXT("Instance recached"));
		Row.Related = RenderTraceFormat::MaterialProxy(Provider, Instance.ProxyID);
		Row.RelatedLink = LinkToProxy(Instance.ProxyID);
		Row.Summary = NameOrUnknown(Instance.Name);
		AddInstanceFields(Provider, Row.Details, Instance);
	}

	for (int32 Index = 0; Index < Update.SceneUpdates.Num(); ++Index)
	{
		const FMaterialUpdateSceneUpdate& SceneUpdate = Update.SceneUpdates[Index];
		const FString Phase = GetScenePhase(Update, Index, Update.SceneUpdates.Num());

		FRenderTraceEventRow& Enqueued = AddUpdateRow(ERowSource::SceneUpdateEnqueued, Index, SceneUpdateEnqueuedType, SceneUpdate.EnqueueTime, SceneUpdate.EnqueueThreadID, TEXT("Scene update enqueued"));
		Enqueued.Summary = FString::Printf(TEXT("%s, scene update %llu, %u scene(s)"), *Phase, SceneUpdate.SceneUpdateID, SceneUpdate.NumScenes);

		if (SceneUpdate.bExecuted)
		{
			FRenderTraceEventRow& Executed = AddUpdateRow(ERowSource::SceneUpdateExecuted, Index, SceneUpdateExecutedType, SceneUpdate.ExecuteTime, SceneUpdate.ExecuteThreadID, TEXT("Scene update executed"));
			Executed.Summary = FString::Printf(TEXT("%s, scene update %llu"), *Phase, SceneUpdate.SceneUpdateID);
			AddField(Executed.Details, TEXT("Enqueued"), RenderTraceFormat::Time(SceneUpdate.EnqueueTime), FRenderTraceLink::ToEvent(MakeRowID(ERowSource::SceneUpdateEnqueued, Index)));
		}
	}

	if (Update.bShaderMapsApplied)
	{
		FRenderTraceEventRow& Row = AddUpdateRow(ERowSource::ShaderMapsApplied, 0, ShaderMapsAppliedType, Update.ShaderMapsAppliedTime, Update.ShaderMapsAppliedThreadID, TEXT("Shader maps applied"));
		Row.Summary = FString::Printf(TEXT("%u materials, %s"), Update.NumAppliedMaterials, *RenderTraceFormat::FeatureLevelMask(Update.FeatureLevelMask));
	}

	if (Update.bStaticMeshesQueued)
	{
		FRenderTraceEventRow& Row = AddUpdateRow(ERowSource::StaticMeshesQueued, 0, StaticMeshesQueuedType, Update.StaticMeshesQueuedTime, Update.StaticMeshesQueuedThreadID, TEXT("Static meshes queued"));
		Row.Summary = FString::Printf(TEXT("%u primitive(s)"), Update.NumStaticMeshPrimitives);
	}

	for (int32 InvalidationIndex = 0; InvalidationIndex < Update.InvalidationEventIDs.Num(); ++InvalidationIndex)
	{
		const uint32 EventID = Update.InvalidationEventIDs[InvalidationIndex];
		const FMaterialCacheEvent& Event = Provider.GetMaterialCacheEvent(EventID);

		FRenderTraceEventRow Row;
		InitEventRow(Context, EventID, Row);
		Row.EventID = MakeRowID(ERowSource::Invalidation, InvalidationIndex);
		Row.Type = InvalidatedType;
		Row.Event = TEXT("Proxy invalidated");
		Row.Serial = FString::Printf(TEXT("%d"), Event.SerialNumber);
		Row.Related = RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID);
		Row.RelatedLink = LinkToProxy(Event.ProxyID);
		Row.Summary = FString::Printf(TEXT("Released %d buffer(s)"), Event.ReleasedUniformBufferIDs.Num());
		for (const uint32 ReleasedID : Event.ReleasedUniformBufferIDs)
		{
			AddField(Row.Details, TEXT("Released buffer"), RenderTraceFormat::UniformBuffer(Provider, ReleasedID), LinkToBuffer(ReleasedID));
		}
		TimedRows.Emplace(Event.Timestamp, MoveTemp(Row));
	}

	for (int32 ReleaseIndex = 0; ReleaseIndex < Update.ReleaseEventIDs.Num(); ++ReleaseIndex)
	{
		const uint32 EventID = Update.ReleaseEventIDs[ReleaseIndex];
		const FMaterialCacheEvent& Event = Provider.GetMaterialCacheEvent(EventID);

		FRenderTraceEventRow Row;
		InitEventRow(Context, EventID, Row);
		Row.EventID = MakeRowID(ERowSource::Release, ReleaseIndex);
		Row.Type = ReleasedType;
		Row.Event = TEXT("Buffer released");
		Row.Serial = FString::Printf(TEXT("%d"), Event.SerialNumber);
		Row.Related = RenderTraceFormat::UniformBuffer(Provider, Event.UniformBufferID);
		Row.RelatedLink = LinkToBuffer(Event.UniformBufferID);
		Row.Summary = FString::Printf(TEXT("%s buffer, %s"), *RenderTraceFormat::BufferRole(Event.bIsVS), *RenderTraceFormat::FeatureLevel(Event.FeatureLevel));
		AddField(Row.Details, TEXT("Material proxy"), RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID), LinkToProxy(Event.ProxyID));
		AddField(Row.Details, TEXT("Buffer"), RenderTraceFormat::BufferRole(Event.bIsVS));
		AddField(Row.Details, TEXT("Feature level"), RenderTraceFormat::FeatureLevel(Event.FeatureLevel));
		TimedRows.Emplace(Event.Timestamp, MoveTemp(Row));
	}

	TimedRows.StableSort([](const TPair<double, FRenderTraceEventRow>& A, const TPair<double, FRenderTraceEventRow>& B)
	{
		return A.Key < B.Key;
	});

	OutEvents.Reserve(TimedRows.Num());
	for (TPair<double, FRenderTraceEventRow>& TimedRow : TimedRows)
	{
		OutEvents.Add(MoveTemp(TimedRow.Value));
	}
}

void SRenderTraceMaterialUpdateView::ReadTables(const FRenderTraceReadContext& Context, uint32 ID, TArray<FRenderTraceTable>& OutTables) const
{
	using namespace MaterialUpdateViewPrivate;
	using namespace MaterialCacheRows;

	const IRenderTraceProvider& Provider = Context.Provider;
	const FMaterialUpdateRecord& Update = Provider.GetMaterialUpdate(ID);

	for (const FRenderTraceTableDesc& Desc : GetTables())
	{
		FRenderTraceTable& Table = OutTables.AddDefaulted_GetRef();
		Table.Title = Desc.Title;
		for (const FRenderTraceColumn& Column : Desc.Columns)
		{
			Table.Columns.Add(Column.Label);
		}
	}
	SetTableVisibility(Update, OutTables);

	for (const FMaterialUpdateMaterial& Material : Update.Materials)
	{
		FRenderTraceTableRow& Row = OutTables[MaterialsTable].Rows.AddDefaulted_GetRef();
		Row.Cells =
		{
			RenderTraceFormat::Time(Material.Timestamp),
			NameOrUnknown(Material.Name),
			RenderTraceFormat::Address(Material.MaterialInterfaceAddress),
			RenderTraceFormat::Address(Material.MaterialAddress),
		};
	}

	auto AddComponentRow = [](FRenderTraceTable& Table, const FMaterialUpdateComponent& Component, bool bWithPrimitiveSceneInfo)
	{
		FRenderTraceTableRow& Row = Table.Rows.AddDefaulted_GetRef();
		Row.Cells =
		{
			RenderTraceFormat::Time(Component.Timestamp),
			NameOrUnknown(Component.Name),
			FString::Printf(TEXT("%u"), Component.PrimitiveComponentId),
			RenderTraceFormat::Address(Component.SceneProxyAddress),
			RenderTraceFormat::Address(Component.ComponentInterfaceAddress),
			Component.ComponentObjectAddress != 0 ? RenderTraceFormat::Address(Component.ComponentObjectAddress) : FString(TEXT("none")),
			FString::Printf(TEXT("%d"), Component.UsedMaterials.Num()),
		};
		if (bWithPrimitiveSceneInfo)
		{
			Row.Cells.Insert(RenderTraceFormat::Address(Component.PrimitiveSceneInfoAddress), 4);
		}

		AddField(Row.Details, TEXT("Time"), RenderTraceFormat::Time(Component.Timestamp));
		AddComponentFields(Row.Details, Component);
	};

	for (const FMaterialUpdateComponent& Component : Update.Components)
	{
		AddComponentRow(OutTables[DirtiedComponentsTable], Component, false);
	}

	for (const FMaterialUpdateComponent& Component : Update.StaticMeshComponents)
	{
		AddComponentRow(OutTables[SelectedComponentsTable], Component, true);
	}

	for (const FMaterialUpdateInstance& Instance : Update.RecachedInstances)
	{
		FRenderTraceTableRow& Row = OutTables[RecachedInstancesTable].Rows.AddDefaulted_GetRef();
		Row.Cells =
		{
			RenderTraceFormat::MaterialProxy(Provider, Instance.ProxyID),
			RenderTraceFormat::Time(Instance.Timestamp),
			NameOrUnknown(Instance.Name),
			RenderTraceFormat::Address(Instance.InstanceAddress),
			RenderTraceFormat::Address(Instance.ParentAddress),
			Instance.bHasStaticPermutationResource ? TEXT("yes") : TEXT("no"),
		};
		Row.Link = LinkToProxy(Instance.ProxyID);

		AddField(Row.Details, TEXT("Time"), RenderTraceFormat::Time(Instance.Timestamp));
		AddInstanceFields(Provider, Row.Details, Instance);
	}

	for (int32 Index = 0; Index < Update.SceneUpdates.Num(); ++Index)
	{
		const FMaterialUpdateSceneUpdate& SceneUpdate = Update.SceneUpdates[Index];
		FRenderTraceTableRow& Row = OutTables[SceneUpdatesTable].Rows.AddDefaulted_GetRef();
		Row.Cells =
		{
			GetScenePhase(Update, Index, Update.SceneUpdates.Num()),
			FString::Printf(TEXT("%llu"), SceneUpdate.SceneUpdateID),
			FString::Printf(TEXT("%u"), SceneUpdate.NumScenes),
			RenderTraceFormat::Time(SceneUpdate.EnqueueTime),
			SceneUpdate.bExecuted ? RenderTraceFormat::Time(SceneUpdate.ExecuteTime) : FString(TEXT("not traced")),
			SceneUpdate.bExecuted ? RenderTraceFormat::Duration(SceneUpdate.ExecuteTime - SceneUpdate.EnqueueTime) : FString(),
		};

		AddField(Row.Details, TEXT("Phase"), Row.Cells[0]);
		AddField(Row.Details, TEXT("Scene update"), Row.Cells[1]);
		AddField(Row.Details, TEXT("Scenes"), Row.Cells[2]);
		AddField(Row.Details, TEXT("Enqueued"), Row.Cells[3], LinkToTime(SceneUpdate.EnqueueTime, true));
		AddField(Row.Details, TEXT("Enqueue thread"), Context.GetThreadName(SceneUpdate.EnqueueThreadID));
		AddField(Row.Details, TEXT("Executed"), Row.Cells[4], LinkToTime(SceneUpdate.ExecuteTime, SceneUpdate.bExecuted));
		if (SceneUpdate.bExecuted)
		{
			AddField(Row.Details, TEXT("Execute thread"), Context.GetThreadName(SceneUpdate.ExecuteThreadID));
		}
	}

	// Releases always follow the invalidation which caused them, so they're listed with it.
	TMultiMap<uint32, uint32> ReleasesByInvalidation;
	for (const uint32 ReleaseEventID : Update.ReleaseEventIDs)
	{
		ReleasesByInvalidation.Add(Provider.GetMaterialCacheEvent(ReleaseEventID).InvalidationEventID, ReleaseEventID);
	}

	for (const uint32 EventID : Update.InvalidationEventIDs)
	{
		const FMaterialCacheEvent& Event = Provider.GetMaterialCacheEvent(EventID);

		TArray<uint32> ReleaseEventIDs;
		ReleasesByInvalidation.MultiFind(EventID, ReleaseEventIDs, true);

		TArray<FString> ReleasedTexts;
		TArray<FString> DestroyedTexts;
		FRenderTraceTableRow& Row = OutTables[InvalidationsTable].Rows.AddDefaulted_GetRef();
		AddField(Row.Details, TEXT("Material proxy"), RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID), LinkToProxy(Event.ProxyID));
		AddField(Row.Details, TEXT("Time"), RenderTraceFormat::Time(Event.Timestamp));
		AddField(Row.Details, TEXT("Serial"), FString::Printf(TEXT("%d"), Event.SerialNumber));

		for (const uint32 ReleaseEventID : ReleaseEventIDs)
		{
			const FMaterialCacheEvent& ReleaseEvent = Provider.GetMaterialCacheEvent(ReleaseEventID);
			ReleasedTexts.Add(FormatReleasedBuffer(Provider, ReleaseEvent));
			AddField(Row.Details, TEXT("Released buffer"), ReleasedTexts.Last(), LinkToBuffer(ReleaseEvent.UniformBufferID));

			if (ReleaseEvent.UniformBufferID != INVALID_EVENT_ID)
			{
				const FUniformBufferInstance& Buffer = Provider.GetUniformBuffer(ReleaseEvent.UniformBufferID);
				DestroyedTexts.Add(RenderTraceFormat::DestroyTime(Buffer.DestroyTime, Buffer.bDestroyed, Buffer.bDestroyObserved));
				AddField(Row.Details, TEXT("Destroyed"), DestroyedTexts.Last(), LinkToTime(Buffer.DestroyTime, Buffer.bDestroyed));
			}
			else
			{
				// Keeps the Destroyed cell aligned with the Released buffers cell.
				DestroyedTexts.Add(TEXT("-"));
			}
		}

		Row.Cells =
		{
			RenderTraceFormat::MaterialProxy(Provider, Event.ProxyID),
			RenderTraceFormat::Time(Event.Timestamp),
			FString::Printf(TEXT("%d"), Event.SerialNumber),
			ReleasedTexts.IsEmpty() ? FString(TEXT("none")) : FString::Join(ReleasedTexts, TEXT(", ")),
			FString::Join(DestroyedTexts, TEXT(", ")),
		};
		Row.Link = LinkToProxy(Event.ProxyID);
	}
}

} //namespace RenderTraceInsights
} //namespace UE

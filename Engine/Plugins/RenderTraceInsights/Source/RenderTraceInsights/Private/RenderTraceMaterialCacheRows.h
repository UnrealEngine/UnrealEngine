// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SRenderTraceObjectView.h"

namespace UE
{
namespace RenderTraceInsights
{

// Row building shared by the uniform buffer and material proxy views.
namespace MaterialCacheRows
{
	// Event type names used for filtering.
	extern const FName CreatedType;
	extern const FName DestroyedType;
	extern const FName NaniteBinRegisteredType;
	extern const FName NaniteBinUnregisteredType;
	extern const FName MeshDrawCommandsCachedType;
	extern const FName MeshDrawCommandsRemovedType;
	extern const FName StaleBinFoundType;
	extern const FName StaleBinMarkedType;

	// Fills in the columns every event has: time and thread.
	void InitEventRow(const FRenderTraceReadContext& Context, uint32 EventID, FRenderTraceEventRow& OutRow);

	bool IsConsumerEvent(EMaterialCacheEventType Type);

	// Nanite bin and mesh draw command events. The proxy and buffer are only listed when the view isn't already about them.
	void FillConsumerEventRow(const FRenderTraceReadContext& Context, const FMaterialCacheEvent& Event, bool bShowProxy, bool bShowBuffer, FRenderTraceEventRow& OutRow);

	bool IsStaleBinEvent(EMaterialCacheEventType Type);

	// Events of the editor's stale Nanite bin scan: stale bins found and primitives marked for a bin rebuild.
	void FillStaleBinEventRow(const FRenderTraceReadContext& Context, const FMaterialCacheEvent& Event, bool bShowProxy, bool bShowBuffer, FRenderTraceEventRow& OutRow);

	// A consumer registration and the matching release, if any.
	struct FConsumerInterval
	{
		uint32 RegisterEventID = INVALID_EVENT_ID;
		uint32 ReleaseEventID = INVALID_EVENT_ID;
	};

	// Pairs the consumer registrations in EventIDs, which must be in event order, with their releases. Other events are ignored.
	TArray<FConsumerInterval> PairConsumers(const IRenderTraceProvider& Provider, TConstArrayView<uint32> EventIDs);

	// One row per consumer registration, pairing each registration with its release. ConsumerIntervals come from PairConsumers, which
	// is expensive for objects with many events, so callers pair once and share the result with CountConsumers.
	FRenderTraceTableDesc GetConsumerTableDesc(bool bShowBuffer);
	void BuildConsumerTable(const FRenderTraceReadContext& Context, TConstArrayView<FConsumerInterval> ConsumerIntervals, bool bShowBuffer, FRenderTraceTable& OutTable);

	struct FConsumerCounts
	{
		int32 NumNaniteRegistrations = 0;
		int32 NumMeshDrawCommandCaches = 0;
		int32 NumOpenAtEnd = 0;

		// Registered before the given time and not released until after it.
		int32 NumOpenAtTime = 0;
	};

	FConsumerCounts CountConsumers(const FRenderTraceReadContext& Context, TConstArrayView<FConsumerInterval> ConsumerIntervals, TOptional<double> Time);

	FRenderTraceLink LinkToBuffer(uint32 ID);
	FRenderTraceLink LinkToProxy(uint32 ID);
	FRenderTraceLink LinkToUpdate(const IRenderTraceProvider& Provider, uint64 UpdateID);
	FRenderTraceLink LinkToTime(double Time, bool bValid);
}

} //namespace RenderTraceInsights
} //namespace UE

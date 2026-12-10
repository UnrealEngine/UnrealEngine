// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IRenderTraceProvider.h"

namespace UE
{
namespace RenderTraceInsights
{

// The kinds of objects which have their own view. Other objects are displayed as plain values.
enum class ERenderTraceObjectKind : uint8
{
	None,
	UniformBuffer,
	MaterialProxy,
	MaterialUpdate
};

// A navigation target: an object shown by one of the object views, a row in the event list of the current view, or a point in time
// on the timing view.
struct FRenderTraceLink
{
	static FRenderTraceLink ToObject(ERenderTraceObjectKind InKind, uint32 InID);
	static FRenderTraceLink ToEvent(uint32 InEventID);
	static FRenderTraceLink ToTime(double InTime);

	bool IsSet() const
	{
		return (Kind != ERenderTraceObjectKind::None && ID != INVALID_EVENT_ID) || (bIsEvent && ID != INVALID_EVENT_ID) || bIsTime;
	}

	ERenderTraceObjectKind Kind = ERenderTraceObjectKind::None;

	// The object ID, or the FRenderTraceEventRow::EventID for event links.
	uint32 ID = INVALID_EVENT_ID;

	double Time = 0.0;
	bool bIsEvent = false;
	bool bIsTime = false;
};

struct FRenderTraceField
{
	FString Label;
	FString Value;
	FRenderTraceLink Link;
};

struct FRenderTraceSection
{
	FString Title;
	TArray<FRenderTraceField> Fields;
};

// A row in the object list.
struct FRenderTraceObjectRow
{
	uint32 ID = INVALID_EVENT_ID;
	uint64 Address = 0;
	FString Name;
	TArray<FString> Cells;
};

// A row in the event list. The fixed columns are always present, everything else goes in the details.
struct FRenderTraceEventRow
{
	uint32 EventID = INVALID_EVENT_ID;
	FName Type;
	FString Time;
	FString Thread;
	FString Event;
	FString Serial;
	FString Update;
	FString Related;
	FString Summary;
	FRenderTraceLink RelatedLink;
	FRenderTraceLink UpdateLink;
	TArray<FRenderTraceField> Details;
	uint32 CallstackID = 0;
};

struct FRenderTraceTableRow
{
	TArray<FString> Cells;
	FRenderTraceLink Link;

	// Shown when the row is selected. If empty, the cells are shown instead, labeled with the column names.
	TArray<FRenderTraceField> Details;
};

struct FRenderTraceTable
{
	FString Title;
	TArray<FString> Columns;
	TArray<FRenderTraceTableRow> Rows;

	// Tables which don't apply to the selected object have their tab hidden. An empty visible table means the object has no such rows.
	bool bVisible = true;
};

struct FRenderTraceEventType
{
	FName Name;
	FString Label;
	bool bVisibleByDefault = true;
};

// Everything displayed for the selected object.
struct FRenderTraceObjectDetails
{
	TArray<FRenderTraceSection> Summary;
	TArray<FRenderTraceEventRow> Events;
	TArray<FRenderTraceTable> Tables;
};

// Formatting shared by the object views. Addresses are formatted the same way as in engine logs, so they can be searched for.
namespace RenderTraceFormat
{
	FString Address(uint64 InAddress);
	FString Time(double InTime);
	FString Duration(double InSeconds);
	FString FeatureLevel(uint8 InFeatureLevel);
	FString MeshPass(uint8 InMeshPass);
	FString PipelineKind(ENaniteShadingPipelineKind Kind);
	FString BufferRole(bool bIsVS);
	FString FeatureLevelMask(uint8 Mask);
	FString MaterialUpdateSource(EMaterialUpdateSource Source);
	FString MaterialUpdateRefreshMode(EMaterialUpdateRefreshMode RefreshMode);

	// FMaterialUpdateContext::EOptions flags, e.g. "RecreateRenderStates | SyncWithRenderingThread".
	FString MaterialUpdateOptions(uint32 Options);

	// What started the update and how it refreshed the primitives, e.g. "Update context, RecreateRenderStates".
	FString MaterialUpdateKind(const FMaterialUpdateRecord& Update);

	// Serial numbers of a consumer: the one it captured and the proxy's current one, e.g. "9 / 11".
	FString CapturedSerial(int32 CapturedSerialNumber, int32 ProxySerialNumber);

	// A serial number, followed by the size of the jump from the previous one when some increments weren't traced, e.g. "12 (+3)".
	FString SerialWithGap(int32 SerialNumber, int32 PreviousSerialNumber);

	FString UniformBuffer(const IRenderTraceProvider& Provider, uint32 ID);
	FString MaterialProxy(const IRenderTraceProvider& Provider, uint32 ID);
	FString Primitive(const IRenderTraceProvider& Provider, uint32 ID);

	FString CreateTime(double InTime, bool bObserved);
	FString DestroyTime(double InTime, bool bDestroyed, bool bObserved);
	FString Lifetime(double InCreateTime, double InDestroyTime, bool bDestroyed, bool bCreateObserved, bool bDestroyObserved);
}

// Helpers for building sections.
void AddField(FRenderTraceSection& Section, const FString& Label, const FString& Value, const FRenderTraceLink& Link = FRenderTraceLink());
void AddField(TArray<FRenderTraceField>& Fields, const FString& Label, const FString& Value, const FRenderTraceLink& Link = FRenderTraceLink());

} //namespace RenderTraceInsights
} //namespace UE

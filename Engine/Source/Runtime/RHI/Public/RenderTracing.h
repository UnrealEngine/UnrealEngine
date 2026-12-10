// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Trace/Trace.h"
#include "Containers/ArrayView.h"
#include "Containers/StringFwd.h"
#include "Misc/EnumClassFlags.h"

class FName;

#define UE_RENDER_TRACING_ENABLED UE_TRACE_ENABLED && !IS_PROGRAM && !UE_BUILD_SHIPPING

#if UE_RENDER_TRACING_ENABLED
	#define IF_RENDER_TRACING_ENABLED(Op) Op
#else
	#define IF_RENDER_TRACING_ENABLED(Op)
#endif

UE_TRACE_CHANNEL_EXTERN(RenderTraceChannel, RHI_API);

#if UE_RENDER_TRACING_ENABLED

#define RENDER_TRACE_EVENT_BEGIN(EventName, ...) UE_TRACE_EVENT_BEGIN(RenderTrace, EventName##Message, ##__VA_ARGS__) \
	UE_TRACE_EVENT_FIELD(uint64, Timestamp)

#define RENDER_TRACE_LOG(EventName) UE_TRACE_LOG(RenderTrace, EventName##Message, RenderTraceChannel) \
	<< EventName##Message.Timestamp(FPlatformTime::Cycles64())

#define RENDER_TRACE_VALUE(EventName, ValueName, Value) EventName##Message.ValueName(Value)
#define RENDER_TRACE_ARRAY_VALUE(EventName, ValueName, Value, ElemType) EventName##Message.ValueName(reinterpret_cast<const ElemType*>(Value.GetData()), Value.Num())

enum class ERenderTracingChannels : uint64
{
	None = 0,
	RDGPasses = 1 << 0,
	RHICmdLists = 1 << 1,
	RHITranslation = 1 << 2,
	RHISubmission = 1 << 3,
	MaterialCache = 1 << 4,

	Submission = RDGPasses | RHICmdLists | RHITranslation | RHISubmission,

	All = 0xffffffffffffffffull
};
ENUM_CLASS_FLAGS(ERenderTracingChannels);

namespace RenderTracing
{

extern RHI_API ERenderTracingChannels GRenderTracingChannels;

void Initialize();

inline bool IsEnabled(ERenderTracingChannels ChannelMask)
{
	return UE_TRACE_CHANNELEXPR_IS_ENABLED(RenderTraceChannel) && EnumHasAnyFlags(GRenderTracingChannels, ChannelMask);
}

// Pointers are reused after deallocation, so an ID is only valid between the creation and destruction events of the object it refers to.
inline uint64 ToTraceID(const void* Pointer)
{
	return reinterpret_cast<uintptr_t>(Pointer);
}

// The top 8 bits of an InternString() key identify how the remaining 56 bits were derived, so that keys produced by
// different methods can't collide with each other. Every prefix in use is listed below; add new ones here.
inline constexpr uint64 StringKeyBits = 56;
inline constexpr uint64 StringKeyPayloadMask = (1ull << StringKeyBits) - 1;
inline constexpr uint32 InvalidStringID = 0;

// Address of an immortal string.
inline constexpr uint64 StringKeyStaticAddress = 0x00ull << StringKeyBits;
// Hash of the string contents.
inline constexpr uint64 StringKeyContentHash = 0x01ull << StringKeyBits;
// UObject index and serial number.
inline constexpr uint64 StringKeyUObject = 0x02ull << StringKeyBits;
// FName display index and number.
inline constexpr uint64 StringKeyFName = 0x03ull << StringKeyBits;

RHI_API uint32 InternString(uint64 Key, const TCHAR* String, int32 Length = -1);
RHI_API uint32 InternString(uint64 Key, FStringView String);
RHI_API uint32 InternString(FStringView String);
RHI_API uint32 InternStaticString(const TCHAR* String);

// Returns the ID previously assigned to Key, or InvalidStringID. Lets callers skip building an expensive string when it's already interned.
RHI_API uint32 FindInternedString(uint64 Key);

// Only builds the name string the first time a name is seen.
RHI_API uint32 InternName(FName Name);

}

#endif

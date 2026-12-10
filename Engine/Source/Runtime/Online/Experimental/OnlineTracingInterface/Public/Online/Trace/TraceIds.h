// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Algo/AnyOf.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainersFwd.h"
#include "CoreTypes.h"
#include "HAL/UnrealMemory.h"

#include <type_traits>

namespace UE::Online::Trace
{

namespace Private
{

/** A W3C id of InNumBytes bytes. All zero means no id. */
template <int32 InNumBytes>
class TTraceIdBytes
{
public:
	static constexpr int32 NumBytes = InNumBytes;

	/** An invalid, all-zero id. */
	TTraceIdBytes() = default;

	/** InBytes in the order a traceparent writes them: InBytes[0] is its first two hex digits. */
	explicit TTraceIdBytes(const uint8 (&InBytes)[NumBytes])
	{
		FMemory::Memcpy(Bytes, InBytes, NumBytes);
	}

	/** True unless every byte is zero. */
	bool IsValid() const
	{
		return Algo::AnyOf(Bytes, [](const uint8 Byte) { return Byte != 0; });
	}

	/** The id in network byte order, as written in a traceparent. */
	TConstArrayView<uint8> GetBytes() const
	{
		return MakeConstArrayView(Bytes);
	}

	bool operator==(const TTraceIdBytes& Other) const = default;

private:
	uint8 Bytes[NumBytes] = {};
};

} // Private

/** The W3C trace id that every span of one trace shares. All zero means no trace. */
class FTraceId final : public Private::TTraceIdBytes<16>
{
public:
	using TTraceIdBytes::TTraceIdBytes;
};

/** The W3C id of one span within a trace. All zero means no span. */
class FSpanId final : public Private::TTraceIdBytes<8>
{
public:
	using TTraceIdBytes::TTraceIdBytes;
};

static_assert(std::is_trivially_copyable_v<FTraceId> && sizeof(FTraceId) == FTraceId::NumBytes);
static_assert(std::is_trivially_copyable_v<FSpanId> && sizeof(FSpanId) == FSpanId::NumBytes);

/** The id as 32 lowercase hex characters. */
ONLINETRACINGINTERFACE_API FString LexToString(const FTraceId& TraceId);

/** The id as 16 lowercase hex characters. */
ONLINETRACINGINTERFACE_API FString LexToString(const FSpanId& SpanId);

} // UE::Online::Trace

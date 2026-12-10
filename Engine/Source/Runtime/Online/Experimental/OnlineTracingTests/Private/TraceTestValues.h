// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Online/Trace/SpanContext.h"
#include "Online/Trace/TraceIds.h"

namespace UE::Online::Trace::TestValues
{

// The ids from the W3C Trace Context example "00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01".
inline const uint8 ExampleTraceIdBytes[FTraceId::NumBytes] =
{
	0x4b, 0xf9, 0x2f, 0x35, 0x77, 0xb3, 0x4d, 0xa6, 0xa3, 0xce, 0x92, 0x9d, 0x0e, 0x0e, 0x47, 0x36
};

inline const uint8 ExampleSpanIdBytes[FSpanId::NumBytes] =
{
	0x00, 0xf0, 0x67, 0xaa, 0x0b, 0xa9, 0x02, 0xb7
};

inline FTraceId MakeExampleTraceId()
{
	return FTraceId(ExampleTraceIdBytes);
}

inline FSpanId MakeExampleSpanId()
{
	return FSpanId(ExampleSpanIdBytes);
}

inline FSpanContext MakeExampleContext(const ETraceFlags Flags)
{
	return FSpanContext(MakeExampleTraceId(), MakeExampleSpanId(), Flags);
}

} // UE::Online::Trace::TestValues

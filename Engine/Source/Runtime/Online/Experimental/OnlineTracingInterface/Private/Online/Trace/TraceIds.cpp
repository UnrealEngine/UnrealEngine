// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/Trace/TraceIds.h"

#include "Containers/UnrealString.h"

namespace UE::Online::Trace
{

FString LexToString(const FTraceId& TraceId)
{
	return BytesToHexLower(TraceId.GetBytes().GetData(), FTraceId::NumBytes);
}

FString LexToString(const FSpanId& SpanId)
{
	return BytesToHexLower(SpanId.GetBytes().GetData(), FSpanId::NumBytes);
}

} // UE::Online::Trace

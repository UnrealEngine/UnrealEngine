// Copyright Epic Games, Inc. All Rights Reserved.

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

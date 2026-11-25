// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Online/Trace/AttributeKey.h"
#include "Online/Trace/TraceScope.h"

UE_ONLINE_TRACE_DECLARE_SCOPE_EXTERN(ONLINETRACINGTESTS_API, OnlineTracingTestScope);
UE_ONLINE_TRACE_DECLARE_SCOPE_EXTERN(ONLINETRACINGTESTS_API, OnlineTracingOtherTestScope);

namespace UE::Online::Trace::TestAttributes
{

UE_ONLINE_TRACE_DECLARE_ATTRIBUTE(Count, Int64, "test.count", None);
UE_ONLINE_TRACE_DECLARE_ATTRIBUTE(Flag, Bool, "test.flag", None);
UE_ONLINE_TRACE_DECLARE_ATTRIBUTE(Ratio, Double, "test.ratio", Pii);
UE_ONLINE_TRACE_DECLARE_ATTRIBUTE(Label, String, "test.label", Sensitive);

} // UE::Online::Trace::TestAttributes

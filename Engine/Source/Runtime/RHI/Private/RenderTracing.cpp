// Copyright Epic Games, Inc. All Rights Reserved.

#include "RenderTracing.h"
#include "Trace/Trace.inl"
#include "HAL/PlatformTime.h"

UE_TRACE_CHANNEL_DEFINE(RenderTraceChannel);

#if UE_RENDER_TRACING_ENABLED

namespace RenderTracing
{

// TODO: make this configurable.
static ERenderTracingChannels GRenderTracingChannels = ERenderTracingChannels::Submission;

bool IsEnabled(ERenderTracingChannels ChannelMask)
{
	return EnumHasAnyFlags(GRenderTracingChannels, ChannelMask) && UE_TRACE_CHANNELEXPR_IS_ENABLED(RenderTraceChannel);
}

}
#endif

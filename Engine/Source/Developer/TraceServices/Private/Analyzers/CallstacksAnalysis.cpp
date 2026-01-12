// Copyright Epic Games, Inc. All Rights Reserved.

#include "CallstacksAnalysis.h"

#include "Containers/StaticArray.h"
#include "HAL/LowLevelMemTracker.h"
#include "Model/CallstacksProvider.h"
#include "ProfilingDebugging/CallstackTrace.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "Common/Utils.h"

namespace TraceServices
{

enum ERoutes
{
	RouteId_Callstack,
	RouteId_CallstackXORAndRLE,
	RouteId_CallstackZigZagAndVLE
};
	
////////////////////////////////////////////////////////////////////////////////
FCallstacksAnalyzer::FCallstacksAnalyzer(IAnalysisSession& InSession, FCallstacksProvider* InProvider)
	: Session(InSession)
	, Provider(InProvider)
{
	check(Provider != nullptr);
}

////////////////////////////////////////////////////////////////////////////////
void FCallstacksAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	FInterfaceBuilder& Builder = Context.InterfaceBuilder;
	Builder.RouteEvent(RouteId_Callstack, "Memory", "CallstackSpec");
	Builder.RouteEvent(RouteId_CallstackXORAndRLE, "Memory", "CallstackSpecXORAndRLE");
	Builder.RouteEvent(RouteId_CallstackZigZagAndVLE, "Memory", "CallstackSpecZigZagAndVLE");
}

////////////////////////////////////////////////////////////////////////////////
bool FCallstacksAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FCallstacksAnalyzer"));

	switch (RouteId)
	{
		case RouteId_Callstack:
		{
			const TArrayReader<uint64>& Frames = Context.EventData.GetArray<uint64>("Frames");
			uint8 NumFrames = (uint8)FMath::Min(255u, Frames.Num());
			if (const uint32 Id = Context.EventData.GetValue<uint32>("CallstackId"))
			{
				if (NumFrames != Frames.Num())
				{
					UE_LOG(LogTraceServices, Warning, TEXT("Callstack with Id=%u has %u frames, but it will be limited to %u frames!"), Id, Frames.Num(), NumFrames);
				}
				Provider->AddCallstack(Id, Frames.GetData(), NumFrames);
			}
			// Backward compatibility with legacy memory trace format (5.0-EA).
			else if (const uint64 Hash = Context.EventData.GetValue<uint64>("Id"))
			{
				if (NumFrames != Frames.Num())
				{
					UE_LOG(LogTraceServices, Warning, TEXT("Callstack with Hash=%llu has %u frames, but it will be limited to %u frames!"), Hash, Frames.Num(), NumFrames);
				}
				Provider->AddCallstackWithHash(Hash, Frames.GetData(), NumFrames);
			}
		}
		break;

		case RouteId_CallstackXORAndRLE:
		{
			const TArrayReader<uint8>& CompressedFrames = Context.EventData.GetArray<uint8>("CompressedFrames");
			TStaticArray<uint64, UE_CALLSTACK_TRACE_MAX_FRAMES> Frames;
			const uint32 FrameCount = FCallstackXORAndRLE::Uncompress(
				MakeArrayView(CompressedFrames.GetData(), CompressedFrames.Num()),
				Frames
			);
			if (const uint32 Id = Context.EventData.GetValue<uint32>("CallstackId"))
			{
				Provider->AddCallstack(Id, Frames.GetData(), uint8(FrameCount));
			}
		}
		break;

		case RouteId_CallstackZigZagAndVLE:
		{
			const TArrayReader<uint8>& CompressedFrames = Context.EventData.GetArray<uint8>("CompressedFrames");
			TStaticArray<uint64, UE_CALLSTACK_TRACE_MAX_FRAMES> Frames;
			const uint32 FrameCount = FCallstackZigZagAndVLE::Uncompress(
				MakeArrayView(CompressedFrames.GetData(), CompressedFrames.Num()),
				Frames
			);
			if (const uint32 Id = Context.EventData.GetValue<uint32>("CallstackId"))
			{
				Provider->AddCallstack(Id, Frames.GetData(), uint8(FrameCount));
			}
		}
		break;
	}

	return true;
}

} // namespace TraceServices

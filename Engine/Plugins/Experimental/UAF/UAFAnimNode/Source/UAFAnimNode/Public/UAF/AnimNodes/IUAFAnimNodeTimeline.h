// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeInterfaceId.h"
#include "UAF/AnimNodeCore/UAFAnimNodeTrace.h"

namespace UE::UAF
{
	
	enum class EUAFAnimNodeTimelineInitType : uint8
	{
		// don't apply any initial start time
		None,
		// specify start time offset by absolute time in seconds
		Time,
		// specify start time offset by phase
		Phase,
	};
	
	struct FUAFAnimNodeTimelineInitParams
	{
		// Offset Type
		EUAFAnimNodeTimelineInitType Type = EUAFAnimNodeTimelineInitType::None;
		
		// Offset value (either seconds or phase, depending on type)
		float Offset = 0;
	};
	
	struct FUAFAnimNodeTimelineState
	{
		// todo: all these properties should be private with public getter/setters to enable property deprecation in future
		
		// Current Absolute time in Seconds
		float CurrentTime = 0;
		
		// Length of Timeline in Seconds
		float Duration = 0;
		
		// Current Phase in Cycles
		// One unit of phase is one logical loop cycle of animation - where a fractional part of a cycle is expected to roughly match that same ration through another cycle.
		//     For example, Phase = 0.3 matches Phase = 2.3 for synchronization purposes
		// todo: Representation for "No Phase" and Labeled phase types
		float CurrentPhase = 0;
		
		// Rate of change of Phase / Second around the current time in this timeline
		float PhaseVelocity = 0;
		
		bool bIsLooping = false;
		bool bHasLooped = false;
		bool bHasFinished = false;
		
		// Combine two Timeline States using a float AlphaValue (0-1)
		// float values will be blended based on AlphaValue, bools will be combined with OR 
		UAFANIMNODE_API static void Combine(const FUAFAnimNodeTimelineState& TimelineStateA, const FUAFAnimNodeTimelineState& TimelineStateB, float AlphaValue, FUAFAnimNodeTimelineState& OutTimelineState);
	};

	struct IUAFAnimNodeTimeline
	{
	public:
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("IUAFAnimNodeTimeline"));

		virtual ~IUAFAnimNodeTimeline() = default;
		
		// Update current state
		virtual float ComputePhaseVelocity(float DeltaTime) { return 1.0f; }
		
		// Get current state
		virtual void GetTimelineState(FUAFAnimNodeTimelineState& OutTimelineState) const = 0;
		
		// Set initial state after creation (to potentially be moved to a more generic initialization params system)
		virtual void SetTimelineInitParams(const FUAFAnimNodeTimelineInitParams& InitParams) {};
		

	};
	
#if UAF_TRACE_ENABLED
	// Trace all timeline state as node values
	void TraceTimelineState(FUAFAnimGraphUpdateContext& Context, FUAFAnimNode* Node);
	
	#define UAF_TRACE_TIMELINE_STATE(Context, Node) TraceTimelineState(Context, Node);
#else
	#define UAF_TRACE_TIMELINE_STATE(Context, Node)
#endif
	
	
					

}

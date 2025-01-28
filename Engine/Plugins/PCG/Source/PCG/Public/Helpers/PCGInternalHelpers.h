// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h" // UE_INTERNAL

class UPCGComponent;
struct FPCGDataCollection;

namespace UE
{
	UE_INTERNAL class FPCGInternalHelpers
	{
	public:
		/**
		 * Temporary helper that runs the graph attached to the given component in a local executor, waiting
		 *  in a loop for it to finish or to time out. Currently used in some prototype work that needs to
		 *  run graphs in non-main-threads while game thread is blocked, but will either be replaced with
		 *  a similar asynchronous call, or perhaps just removed if the prototypes using it are changed.
		 * 
		 * Note that pcg.GraphMultithreading must be set to true if this is run outside the game thread.
		 */
		UE_INTERNAL PCG_API static bool RunGraphLocallyBlocking(UPCGComponent* PCGComponent, 
			const FPCGDataCollection& InputData, FPCGDataCollection& OutputData, 
			int32 CyclesToWait, double SleepDurationPerCycle);
	};
}
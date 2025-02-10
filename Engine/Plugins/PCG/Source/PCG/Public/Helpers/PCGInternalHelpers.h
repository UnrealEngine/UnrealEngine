// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h" // UE_INTERNAL
#include "Templates/SharedPointer.h"
#include "PCGCommon.h" // EPCGChangeType

class UPCGComponent;
struct FPCGDataCollection;
class FPCGGraphExecutor;
class UPCGGraph;
namespace UE
{
	UE_INTERNAL class FPCGInternalHelpers
	{
	public:
		// Expose methods (temporarily) to be able to manage a custom executor in some prototype work, where the
		//  PCG subsystem executor (currently) cannot be used.
		UE_INTERNAL PCG_API static TSharedPtr<FPCGGraphExecutor> CreateExecutor();
		UE_INTERNAL PCG_API static void ExecuteExecutor(FPCGGraphExecutor& Executor);
#if WITH_EDITOR
		UE_INTERNAL PCG_API static void NotifyGraphChanged(FPCGGraphExecutor& Executor, UPCGGraph* Graph, EPCGChangeType ChangeType);
#endif

		/**
		 * Schedules onto the given executor and waits in a loop for it to finish or to time out. Currently 
		 *  used in some prototype work, but may be replaced with a similar asynchronous call, or perhaps
		 *  just removed if the prototypes using it are changed.
		 */
		UE_INTERNAL PCG_API static bool ScheduleOnExecutorAndWait(FPCGGraphExecutor& Executor, 
			UPCGComponent* PCGComponent, const FPCGDataCollection& InputData, 
			FPCGDataCollection& OutputData, int32 CyclesToWait, double SleepDurationPerCycle);
	};
}
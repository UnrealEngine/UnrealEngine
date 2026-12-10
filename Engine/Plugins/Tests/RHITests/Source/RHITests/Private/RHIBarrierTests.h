// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

class FRHICommandListImmediate;

class FRHIBarrierTests
{
public:
	/** Compute write -> split barrier from ERHIAccess::Unknown to SRVCompute -> compute read, built directly with RHICreateTransition and Begin/EndTransition. */
	static bool Test_SplitBarrier_UnknownBeforeState_RHI(FRHICommandListImmediate& RHICmdList);

	/** Same hazard in the production shape: the write and the read are in separate FRDGBuilder graphs, so the read is the buffer's first use in its graph. */
	static bool Test_SplitBarrier_UnknownBeforeState_RDG(FRHICommandListImmediate& RHICmdList);

	/** Same hazard with a raw RHI writer handing the buffer to RDG: the write is on the raw command list with no transition back, and the read is the buffer's first use in a later graph. */
	static bool Test_SplitBarrier_UnknownBeforeState_RawWriterToRDG(FRHICommandListImmediate& RHICmdList);

	/** AsyncCompute -> All transitions to read-only combinations including graphics bits, extra compute read bits, and compute-only siblings in the same batch. */
	static bool Test_AsyncToAllPipelines_ReadOnlyAccess(FRHICommandListImmediate& RHICmdList);
};

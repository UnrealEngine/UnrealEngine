// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMBytecodesAndCaptures.h"
#include "VerseVM/VVMContextImpl.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMTask.h"

namespace Verse
{

COREUOBJECT_API extern FOpErr StopInterpreterSentry;

template <typename FrameCallback>
void FContextImpl::WalkCallstack(const FrameCallback& OnFrame)
{
	FOp* PC = nullptr;
	VFrame* Frame = nullptr;
	VTask* Task = nullptr;
	GetCurrentPC(PC, Frame, Task);

	// The stack is composed of three nested kinds of segments:
	// - A VTask each time one task resumes another, including the top level entry point.
	// - An FNativeFrame each time Verse calls C++, as well as the top level entry point.
	// - A VFrame for each Verse function call.
	for (FNativeFrame* NativeFrame = _NativeFrame; NativeFrame; NativeFrame = NativeFrame->PreviousNativeFrame)
	{
		// The initial value for Frame will be null if C++ is on the top of the call stack.
		while (Frame)
		{
			if (PC != &StopInterpreterSentry)
			{
				if (OnFrame(*Frame->Procedure, PC, Frame))
				{
					return;
				}
			}

			// The current task's RootFrame may be shared with the task that spawned it.
			// If the current task has suspended and then been resumed by some other task,
			// then its RootFrame->CallerFrame is no longer part of the call stack, and
			// we need to switch to the task that actually resumed it.
			if (Task && Frame == Task->RootFrame.Get())
			{
				PC = Task->YieldPC;
				Frame = Task->YieldFrame.Get();
				Task = Task->YieldTask.Get();
			}
			else
			{
				PC = Frame->CallerPC;
				Frame = Frame->CallerFrame;
			}
		}

		if (OnFrame(NativeFrame->Callee ? VValue(*NativeFrame->Callee) : VValue(), nullptr, nullptr))
		{
			return;
		}

		PC = NativeFrame->CallerPC;
		Frame = NativeFrame->CallerFrame;
		Task = NativeFrame->Task;
	}
}

inline VProcedure* FContextImpl::ResolveCaller(int32 CallerDepth, bool& bOutIsNativeCaller)
{
	check(CallerDepth >= 1);

	int32 FrameDepth = 0;
	VProcedure* Caller = nullptr;
	bOutIsNativeCaller = false;
	WalkCallstack([&bOutIsNativeCaller, &FrameDepth, &Caller, CallerDepth](VValue Callee, FOp*, VFrame* Frame) {
		if (FrameDepth == CallerDepth)
		{
			if (VProcedure* Procedure = Callee.DynamicCast<VProcedure>())
			{
				Caller = Procedure;
			}
			else
			{
				bOutIsNativeCaller = true;
			}
			return true;
		}
		++FrameDepth;
		return false;
	});
	return Caller;
}

} // namespace Verse

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)

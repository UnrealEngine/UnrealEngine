// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMBytecodesAndCaptures.h"
#include "VerseVM/VVMContextImpl.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMTask.h"

namespace Verse
{

COREUOBJECT_API extern FOpErr StopInterpreterSentry;

// Each callback returns whether the walk should stop early (true) or continue (false)
template <typename VFrameCallback, typename NativeFrameCallback>
void FNativeFrame::WalkCallstackFrames(const FOp* InPC, VFrame* InFrame, VTask* InTask, VFrameCallback FrameCallback, NativeFrameCallback NativeCallback) const
{
	for (const FNativeFrame* NativeFrame = this; NativeFrame; NativeFrame = NativeFrame->PreviousNativeFrame)
	{
		while (InFrame)
		{
			if (InPC != &StopInterpreterSentry)
			{
				if (FrameCallback(InPC, InFrame))
				{
					return;
				}
			}

			if (InTask && InFrame == InTask->RootFrame.Get())
			{
				// InTask-spawn boundary: pivot to parent InTask's YieldFrame.
				InPC = InTask->YieldPC;
				InFrame = InTask->YieldFrame.Get();
				InTask = InTask->YieldTask.Get();
			}
			else
			{
				InPC = InFrame->CallerPC;
				InFrame = InFrame->CallerFrame.Get();
			}
		}

		if (NativeCallback(NativeFrame))
		{
			return;
		}

		InPC = NativeFrame->CallerPC;
		InFrame = NativeFrame->CallerFrame;
		InTask = NativeFrame->Task;
	}
}

AUTORTFM_DISABLE inline VProcedure* FNativeFrame::ResolveCaller(int32 CallerDepth, bool& bOutIsNativeCaller) const
{
	check(CallerDepth >= 1);

	int32 FrameDepth = 0;
	VProcedure* Caller = nullptr;
	bOutIsNativeCaller = false;
	WalkCallstackFrames(
		/*PC*/ nullptr,
		/*Frame*/ nullptr,
		/*Task*/ nullptr,
		[&Caller, &FrameDepth, CallerDepth](const FOp*, VFrame* Frame) {
			if (FrameDepth == CallerDepth)
			{
				Caller = Frame->Procedure.Get();
				return true;
			}
			++FrameDepth;
			return false;
		},
		[&bOutIsNativeCaller, &FrameDepth, CallerDepth](const FNativeFrame*) {
			if (FrameDepth == CallerDepth)
			{
				bOutIsNativeCaller = true;
				return true;
			}
			++FrameDepth;
			return false;
		});
	return Caller;
}

} // namespace Verse

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)

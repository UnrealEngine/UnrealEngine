// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMContextImpl.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMTask.h"

namespace Verse
{

template <typename VFrameCallback, typename NativeFrameCallback>
void FNativeFrame::WalkCallstackFrames(VFrame* InFrame, VTask* InTask, VFrameCallback FrameCallback, NativeFrameCallback NativeCallback)
{
	for (const FNativeFrame* NativeFrame = this; NativeFrame; NativeFrame = NativeFrame->PreviousNativeFrame)
	{
		while (InFrame)
		{
			FrameCallback(InFrame);
			if (InTask && InFrame == InTask->RootFrame.Get())
			{
				// InTask-spawn boundary: pivot to parent InTask's YieldFrame.
				InFrame = InTask->YieldFrame.Get();
				InTask = InTask->YieldTask.Get();
			}
			else
			{
				InFrame = InFrame->CallerFrame.Get();
			}
		}

		NativeCallback(NativeFrame);

		InFrame = NativeFrame->CallerFrame;
		InTask = NativeFrame->Task;
	}
}

} // namespace Verse

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)

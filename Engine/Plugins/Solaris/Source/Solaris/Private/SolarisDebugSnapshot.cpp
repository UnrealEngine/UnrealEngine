// Copyright Epic Games, Inc. All Rights Reserved.

#include "SolarisDebugSnapshot.h"
#include "UObject/Stack.h"

FSolarisDebugSnapshot::FSolarisDebugSnapshot(const UObject* ActiveObject, const FFrame& StackFrame)
{
	static FSolarisStackFrame::EId CurrentStackFrameId = FSolarisStackFrame::EId(0);

	for (const FFrame* Frame = &StackFrame; Frame; Frame = Frame->PreviousFrame)
	{
		CurrentStackFrameId = FSolarisStackFrame::EId(int32(CurrentStackFrameId) + 1);
		CodeSkipSizeType ByteCodeOffset = CodeSkipSizeType(Frame->Code - Frame->Node->Script.GetData() - 1);
		StackFrames.Add({ CurrentStackFrameId, ByteCodeOffset, Frame->Node });
	}
}

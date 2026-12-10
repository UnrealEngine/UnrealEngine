// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/LogVisualizerSubsystemTestActor.h"

#include "VisualLogger/VisualLoggerTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LogVisualizerSubsystemTestActor)

#if ENABLE_VISUAL_LOG
void ALogVisualizerSubsystemTestActor::GrabDebugSnapshot(FVisualLogEntry* Snapshot) const
{
	FVisualLogStatusCategory Outer(TEXT("Outer"));
	Outer.Add(TEXT("OuterKey"), TEXT("OuterValue"));
	FVisualLogStatusCategory Inner(TEXT("Inner"));
	Inner.Add(TEXT("InnerKey"), TEXT("InnerValue"));
	Outer.AddChild(Inner);
	Snapshot->Status.Add(Outer);
}
#endif // ENABLE_VISUAL_LOG

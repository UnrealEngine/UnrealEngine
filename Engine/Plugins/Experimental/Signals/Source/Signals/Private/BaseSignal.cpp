// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BaseSignal.h"

#include "Containers/Array.h"
#include "Containers/AllowShrinking.h"

namespace UE::Signals
{

/** A null entry marks an untracked scope. */
thread_local TArray<Private::FCapturedSignals*, TInlineAllocator<4>> SignalCaptureStack;

void FBaseSignal::OnValueGet()
{
	if (!SignalCaptureStack.IsEmpty() && SignalCaptureStack.Top())
	{
		if (ensureAlwaysMsgf(DoesSharedInstanceExist(), TEXT("ComputedSignals can only track signals that have a their life cycle managed a SharedPtr.")))
		{
			SignalCaptureStack.Top()->Add(AsShared());
		}
	}
}

FBaseSignal::FTrackSignalGetOnScope::FTrackSignalGetOnScope(FBaseSignal::FTrackSignalGetOnScope::FOnScopeEnd&& InCallback)
	: Callback(MoveTemp(InCallback))
{
	SignalCaptureStack.Push(&CapturedSignals);
}

FBaseSignal::FTrackSignalGetOnScope::~FTrackSignalGetOnScope()
{
	EAllowShrinking AllowShrinking = SignalCaptureStack.Num() < 5 ? EAllowShrinking::Yes : EAllowShrinking::No;
	SignalCaptureStack.Pop(AllowShrinking);

	Callback.ExecuteIfBound(MoveTemp(CapturedSignals));
}

FUntrackScope::FUntrackScope()
{
	SignalCaptureStack.Push(nullptr);
}

FUntrackScope::~FUntrackScope()
{
	EAllowShrinking AllowShrinking = SignalCaptureStack.Num() < 5 ? EAllowShrinking::Yes : EAllowShrinking::No;
	SignalCaptureStack.Pop(AllowShrinking);
}

}
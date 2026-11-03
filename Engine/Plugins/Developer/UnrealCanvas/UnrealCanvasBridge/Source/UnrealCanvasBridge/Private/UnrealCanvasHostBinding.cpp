// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasHostBinding.h"

#include "Async/Async.h"
#include "CoreGlobals.h"
#include "Logging/LogMacros.h"
#include "UnrealCanvasBridgeModule.h"
#include "UObject/WeakObjectPtr.h"

void UUnrealCanvasHostBinding::Restart()
{
	UE_LOGF(LogUnrealCanvasBridge, Log, "[UnrealCanvasHost] Page requested a server restart.");
	Dispatch([](UUnrealCanvasHostBinding& Self) { Self.OnRestartRequested.Broadcast(); });
}

void UUnrealCanvasHostBinding::SetFullscreen(bool bEnabled)
{
	Dispatch([bEnabled](UUnrealCanvasHostBinding& Self) { Self.OnFullscreenRequested.Broadcast(bEnabled); });
}

void UUnrealCanvasHostBinding::Dispatch(TFunction<void(UUnrealCanvasHostBinding&)> Fn)
{
	if (IsInGameThread())
	{
		Fn(*this);
		return;
	}
	TWeakObjectPtr<UUnrealCanvasHostBinding> WeakThis(this);
	AsyncTask(ENamedThreads::GameThread, [WeakThis, Fn = MoveTemp(Fn)]()
	{
		if (UUnrealCanvasHostBinding* Self = WeakThis.Get())
		{
			Fn(*Self);
		}
	});
}

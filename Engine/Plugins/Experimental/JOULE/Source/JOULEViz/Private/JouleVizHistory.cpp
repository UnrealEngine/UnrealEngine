// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULE/Viz/JouleVizHistory.h"
#include "JOULE/Viz/JouleVizCapture.h"
#include "JOULEVizModule.h"
#include "Async/Async.h"
#include "Containers/Array.h"
#include "Misc/AssertionMacros.h"
#include "Templates/SharedPointer.h"

void JOULE::FJouleVizHistory::Add(TSharedPtr<FJouleVizCapture> Capture)
{
	checkf(IsInGameThread(), TEXT("JOULE: the capture history is game-thread only"));
	Captures.Add(Capture);
	while (Captures.Num() > MaxHistory)
	{
		Captures.RemoveAt(0);
	}

	OnChanged.Broadcast();
}

void JOULE::FJouleVizHistory::Clear()
{
	checkf(IsInGameThread(), TEXT("JOULE: the capture history is game-thread only"));
	Captures.Reset();
	OnChanged.Broadcast();
}

const TArray<TSharedPtr<JOULE::FJouleVizCapture>>& JOULE::FJouleVizHistory::GetCaptures() const
{
	checkf(IsInGameThread(), TEXT("JOULE: the capture history is game-thread only"));

	return Captures;
}

TSharedRef<JOULE::FVizSink> JOULE::RecordRun(const FString& Label, const FJOULEMesh& SourceMesh)
{
	TSharedRef<FJouleVizCapture> Capture = MakeShared<FJouleVizCapture>();
	Capture->Label = Label;
	Capture->SourceMesh = SourceMesh;

	// A worker hands the capture to the game thread; the panel lists and streams it while the run fills it
	if (IsInGameThread())
	{
		FJOULEVizModule::Get().History().Add(Capture);
	}
	else
	{
		AsyncTask(ENamedThreads::GameThread, [Capture]()
		{
			FJOULEVizModule::Get().History().Add(Capture);
		});
	}

	return MakeCaptureSink(Capture);
}

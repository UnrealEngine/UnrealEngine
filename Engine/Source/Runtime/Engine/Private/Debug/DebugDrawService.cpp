// Copyright Epic Games, Inc. All Rights Reserved.

#include "Debug/DebugDrawService.h"
#include "SceneView.h"
#include "UObject/Package.h"
#include "Engine/Canvas.h"
#include "Misc/ScopeLock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DebugDrawService)

FTransactionallySafeCriticalSection UDebugDrawService::DelegatesLock;

TIndirectArray<UDebugDrawService::FFlagDelegates> UDebugDrawService::Delegates;

UDebugDrawService::UDebugDrawService(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

FDebugDrawerHandle UDebugDrawService::Register(const TCHAR* Name, const FDebugDrawDelegate& NewDelegate)
{
	const int32 Index = FEngineShowFlags::FindIndexByName(Name);

	FDebugDrawerHandle Result;

	if (Index != INDEX_NONE)
	{
		UE::TScopeLock ScopeLock(DelegatesLock);

		// Keep the entries sorted by flag index, which is the order Draw broadcasts them in
		int32 Position = 0;

		while (Position < Delegates.Num() && Delegates[Position].FlagIndex < (uint32)Index)
		{
			++Position;
		}

		if (Position == Delegates.Num() || Delegates[Position].FlagIndex != (uint32)Index)
		{
			Delegates.Insert(new FFlagDelegates{ (uint32)Index }, Position);
		}

		Result.Handle = Delegates[Position].Delegate.Add(NewDelegate);
	}

	return Result;
}

void UDebugDrawService::Unregister(const FDebugDrawerHandle HandleToRemove)
{
	UE::TScopeLock ScopeLock(DelegatesLock);

	// Keep empty entries so a delegate can unregister while Draw iterates them
	for (FFlagDelegates& FlagDelegates : Delegates)
	{
		if (FlagDelegates.Delegate.Remove(HandleToRemove.Handle))
		{
			break;
		}
	}
}

void UDebugDrawService::Draw(const FEngineShowFlags& Flags, FViewport* Viewport, FSceneView* View, FCanvas* Canvas, UCanvas* CanvasObject, APlayerController* PlayerController)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_Service_Draw_View);

	if (CanvasObject == nullptr)
	{
		CanvasObject = FindObject<UCanvas>(GetTransientPackage(), TEXT("DebugCanvasObject"));
		if (CanvasObject == nullptr)
		{
			CanvasObject = NewObject<UCanvas>(GetTransientPackage(), TEXT("DebugCanvasObject"));
			CanvasObject->AddToRoot();
		}
	}

	// Canvas must be initialized every draw because the FCanvas passed in is on the stack in some scenarios.
	CanvasObject->Init(View->UnscaledViewRect.Width(), View->UnscaledViewRect.Height(), View, Canvas);

	CanvasObject->Update();
	CanvasObject->SetView(View);

	// PreRender the player's view.
	Draw(Flags, CanvasObject, PlayerController);
}

void UDebugDrawService::Draw(const FEngineShowFlags& Flags, UCanvas* Canvas, APlayerController* PlayerController)
{
	if (Canvas == nullptr || Canvas->Canvas == nullptr)
	{
		return;
	}

	UE::TScopeLock ScopeLock(DelegatesLock);

	TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_Service_Broadcast);

	// Index loop because a delegate may register another one while it's broadcast
	for (int32 Idx = 0; Idx < Delegates.Num(); ++Idx)
	{
		FFlagDelegates& FlagDelegates = Delegates[Idx];

		if (Flags.GetSingleFlag(FlagDelegates.FlagIndex))
		{
			const int32 NumBeforeBroadcast = Delegates.Num();

			FlagDelegates.Delegate.Broadcast(Canvas, PlayerController);

			// A registration may have inserted an entry before this one
			if (Delegates.Num() != NumBeforeBroadcast)
			{
				while (&Delegates[Idx] != &FlagDelegates)
				{
					++Idx;
				}
			}
		}
	}
}

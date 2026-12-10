// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LevelEditorPlaySession.h"

#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Delegates/IDelegateInstance.h"
#include "Editor/EditorEngineDelegates.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/Optional.h"
#include "PlayInEditorDataTypes.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UnrealEdGlobals.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::LevelEditor::Private
{
	/**
	 * The worlds of the play session, in Play In Editor and Simulate In Editor alike: the editor's PIE world contexts. Only these
	 * honor the debug pause; SetPIEWorldsPaused also flags any other game world, which keeps running.
	 */
	TArray<UWorld*> GetPlaySessionWorlds()
	{
		TArray<UWorld*> Worlds;
		for (const FWorldContext& Context : GUnrealEd->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (Context.WorldType == EWorldType::PIE && World)
			{
				Worlds.Add(World);
			}
		}
		return Worlds;
	}

	/** The play session worlds that the editor ticks each frame, which are the ones a frame step can advance. */
	TArray<UWorld*> GetTickingPlaySessionWorlds()
	{
		TArray<UWorld*> Worlds = GetPlaySessionWorlds();
		Worlds.RemoveAll([](const UWorld* World)
		{
			return !World->ShouldTick();
		});
		return Worlds;
	}

	bool AreAllPlaySessionWorldsPaused()
	{
		const TArray<UWorld*> Worlds = GetPlaySessionWorlds();
		for (const UWorld* World : Worlds)
		{
			if (!World->bDebugPauseExecution)
			{
				return false;
			}
		}
		return Worlds.Num() > 0;
	}

	bool IsAnyPlaySessionWorldPaused()
	{
		for (const UWorld* World : GetPlaySessionWorlds())
		{
			if (World->bDebugPauseExecution)
			{
				return true;
			}
		}
		return false;
	}

	FString GetPlaySessionStateError()
	{
		const TOptional<FPlayInEditorSessionInfo> SessionInfo = GUnrealEd->GetPlayInEditorSessionInfo();
		if (!SessionInfo.IsSet())
		{
			return TEXT("No play session is running.");
		}
		if (SessionInfo->NumOutstandingPIELogins > 0 || GetPlaySessionWorlds().IsEmpty())
		{
			return TEXT("The play session is still starting. Retry once it has started.");
		}
		return FString();
	}

	FString GetPlaySessionControlError()
	{
		const FString StateError = GetPlaySessionStateError();
		if (!StateError.IsEmpty())
		{
			return StateError;
		}
		if (GIntraFrameDebuggingGameThread)
		{
			return TEXT("The editor is stopped at a Blueprint breakpoint.");
		}
		return FString();
	}

	/** Clears the frame step requests of the play session's worlds, except KeptWorld's. */
	void ClearFrameStepRequests(const UWorld* KeptWorld = nullptr)
	{
		for (UWorld* World : GetPlaySessionWorlds())
		{
			if (World != KeptWorld)
			{
				World->bDebugFrameStepExecution = false;
			}
		}
	}

	/**
	 * Runs StepPlaySessionFrames one frame at a time. A frame flags each ticking world of the play session to pause again after
	 * its next tick, which UWorld::Tick does at the end of the tick, and unpauses it; the next frame starts once every world is
	 * paused again. GetRunning owns the stepper until it finishes; the core ticker and the PIE event delegates hold weak references.
	 * A single step from elsewhere, such as the toolbar's Advance Frame or the Blueprint debugger's Continue, resumes every world but
	 * steps only the editor's play world, so the stepper then clears the flags it left on the other worlds, which would otherwise
	 * pause alone after one more tick. Unlike Advance Frame, a frame doesn't ask the Blueprint debugger to stop at the first node it
	 * runs: scripts can't make calls while the editor is stopped at a breakpoint, so the caller couldn't continue.
	 */
	class FPlaySessionFrameStepper : public TSharedFromThis<FPlaySessionFrameStepper>
	{
	public:
		static constexpr double FrameTimeoutSeconds = 30.0;

		FPlaySessionFrameStepper(UAsyncFunctionResultVoid& InResult, int32 InNumFrames)
			: Result(&InResult)
			, NumFrames(InNumFrames)
		{
		}

		/** The stepper of the StepPlaySessionFrames call that is running, if any. */
		static TSharedPtr<FPlaySessionFrameStepper>& GetRunning()
		{
			static TSharedPtr<FPlaySessionFrameStepper> Running;
			return Running;
		}

		/** Steps the first frame of a new step. The caller checks that the session is paused and has a ticking world. */
		static void Start(UAsyncFunctionResultVoid& InResult, int32 InNumFrames)
		{
			TSharedRef<FPlaySessionFrameStepper> Stepper = MakeShared<FPlaySessionFrameStepper>(InResult, InNumFrames);
			GetRunning() = Stepper;

			const TWeakPtr<FPlaySessionFrameStepper> WeakStepper = Stepper;
			Stepper->PauseHandle = UE::Editor::PIE::OnPause.AddLambda([WeakStepper](const bool /*bIsSimulating*/)
			{
				if (TSharedPtr<FPlaySessionFrameStepper> Pinned = WeakStepper.Pin())
				{
					ClearFrameStepRequests();
					Pinned->Finish(Pinned->DescribeInterruption(TEXT("paused")));
				}
			});
			Stepper->ResumeHandle = UE::Editor::PIE::OnResume.AddLambda([WeakStepper](const bool /*bIsSimulating*/)
			{
				if (TSharedPtr<FPlaySessionFrameStepper> Pinned = WeakStepper.Pin())
				{
					ClearFrameStepRequests();
					Pinned->Finish(Pinned->DescribeInterruption(TEXT("resumed")));
				}
			});
			Stepper->SingleStepHandle = UE::Editor::PIE::OnSingleStep.AddLambda([WeakStepper](const bool /*bIsSimulating*/)
			{
				TSharedPtr<FPlaySessionFrameStepper> Pinned = WeakStepper.Pin();
				if (Pinned && !Pinned->bIsSendingSingleStep)
				{
					ClearFrameStepRequests(GUnrealEd->PlayWorld.Get());
					Pinned->Finish(Pinned->DescribeInterruption(TEXT("stepped from elsewhere")));
				}
			});
			Stepper->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("StepPlaySessionFrames"), 0.0f, [WeakStepper](float /*DeltaTime*/)
			{
				TSharedPtr<FPlaySessionFrameStepper> Pinned = WeakStepper.Pin();
				return Pinned && Pinned->Tick();
			});

			Stepper->StepFrame();
		}

		/**
		 * Stops the step and completes its result, with Error unless it is empty. Leaves the worlds as they are. A result its
		 * caller already completed is left as the caller completed it.
		 */
		void Finish(const FString& Error)
		{
			if (bIsFinished)
			{
				return;
			}
			bIsFinished = true;

			UE::Editor::PIE::OnPause.Remove(PauseHandle);
			UE::Editor::PIE::OnResume.Remove(ResumeHandle);
			UE::Editor::PIE::OnSingleStep.Remove(SingleStepHandle);
			FTSTicker::RemoveTicker(TickerHandle);

			TSharedRef<FPlaySessionFrameStepper> KeepAlive = AsShared();
			GetRunning().Reset();

			if (Result->bIsComplete)
			{
				return;
			}
			if (Error.IsEmpty())
			{
				Result->SetCompleted();
			}
			else
			{
				Result->SetError(Error);
			}
		}

	private:
		FString DescribeInterruption(const TCHAR* WhatHappened) const
		{
			return FString::Printf(TEXT("The play session was %s during the step, after %d of %d frames."), WhatHappened, NumFramesDone, NumFrames);
		}

		void StepFrame()
		{
			const TArray<UWorld*> Worlds = GetTickingPlaySessionWorlds();
			if (Worlds.IsEmpty())
			{
				Finish(FString::Printf(TEXT("No world of the play session is ticking anymore, after %d of %d frames."), NumFramesDone, NumFrames));
				return;
			}

			for (UWorld* World : Worlds)
			{
				World->bDebugFrameStepExecution = true;
				World->bDebugPauseExecution = false;
			}
			FrameDeadlineSeconds = FPlatformTime::Seconds() + FrameTimeoutSeconds;

			TGuardValue<bool> SendingSingleStep(bIsSendingSingleStep, true);
			GUnrealEd->PlaySessionSingleStepped();
		}

		/**
		 * Returns false once the step is finished. A canceled step, or one whose result its caller completed, still finishes
		 * the frame in progress, so that every world of the session is paused on the same frame.
		 */
		bool Tick()
		{
			if (!GUnrealEd->IsPlayingSessionInEditor() || GUnrealEd->ShouldEndPlayMap())
			{
				Finish(DescribeInterruption(TEXT("ended")));
				return false;
			}

			bool bIsFrameDone = true;
			for (const UWorld* World : GetPlaySessionWorlds())
			{
				if (World->bDebugPauseExecution)
				{
					continue;
				}
				if (!World->bDebugFrameStepExecution)
				{
					Finish(FString::Printf(TEXT("A world of the play session started running outside the step, after %d of %d frames."), NumFramesDone, NumFrames));
					return false;
				}
				bIsFrameDone = false;
			}

			if (!bIsFrameDone)
			{
				if (FPlatformTime::Seconds() > FrameDeadlineSeconds)
				{
					ClearFrameStepRequests();
					GUnrealEd->SetPIEWorldsPaused(true);
					Finish(FString::Printf(TEXT("A world of the play session still hadn't ticked frame %d of %d after %.0f seconds, so the play session was paused again."), NumFramesDone + 1, NumFrames, FrameTimeoutSeconds));
					return false;
				}
				return true;
			}

			++NumFramesDone;
			if (NumFramesDone >= NumFrames)
			{
				Finish(FString());
				return false;
			}
			if (Result->bIsComplete || Result->IsCanceled())
			{
				Finish(FString::Printf(TEXT("The step was canceled after %d of %d frames."), NumFramesDone, NumFrames));
				return false;
			}

			StepFrame();
			return !bIsFinished;
		}

		/** Keeps the pending result alive through garbage collection. */
		TStrongObjectPtr<UAsyncFunctionResultVoid> Result;
		int32 NumFrames = 1;
		int32 NumFramesDone = 0;
		double FrameDeadlineSeconds = 0.0;
		/** Tells the stepper's own single step event apart from a step by anyone else. */
		bool bIsSendingSingleStep = false;
		bool bIsFinished = false;
		FDelegateHandle PauseHandle;
		FDelegateHandle ResumeHandle;
		FDelegateHandle SingleStepHandle;
		FTSTicker::FDelegateHandle TickerHandle;
	};

	bool HasTickingPlaySessionWorld()
	{
		return !GetTickingPlaySessionWorlds().IsEmpty();
	}

	bool IsPlaySessionFrameStepRunning()
	{
		return FPlaySessionFrameStepper::GetRunning().IsValid();
	}

	void StartPlaySessionFrameStep(UAsyncFunctionResultVoid& Result, int32 NumFrames)
	{
		FPlaySessionFrameStepper::Start(Result, NumFrames);
	}

	void FinishPlaySessionFrameStep(const FString& Error)
	{
		if (TSharedPtr<FPlaySessionFrameStepper> RunningStepper = FPlaySessionFrameStepper::GetRunning())
		{
			RunningStepper->Finish(Error);
		}
	}
}

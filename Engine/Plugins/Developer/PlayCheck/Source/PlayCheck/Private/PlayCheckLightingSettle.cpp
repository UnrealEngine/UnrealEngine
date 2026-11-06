// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckLightingSettle.h"

#include "PlayCheckModule.h"
#include "Algo/AnyOf.h"
#include "Containers/Ticker.h"
#include "DynamicRHI.h"
#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "RHIStats.h"
#include "SceneInterface.h"

namespace UE::PlayCheck::LightingSettle
{
	namespace Private
	{
		struct FSettleCVar
		{
			const TCHAR* Name;
			const TCHAR* Value;
		};

		// See PlayCheckLightingSettle.h for what each does and how it was measured.
		static constexpr FSettleCVar SettleCVars[] =
		{
			{ TEXT("r.LumenScene.SurfaceCache.CardCaptureFactor"), TEXT("4") },
			{ TEXT("r.LumenScene.SurfaceCache.CardCapturesPerFrame"), TEXT("1200") },
			{ TEXT("r.LumenScene.Lighting.ForceLightingUpdate"), TEXT("1") },
			{ TEXT("r.Lumen.RadianceCache.ForceFullUpdate"), TEXT("1") },
			{ TEXT("r.Lumen.ScreenProbeGather.Temporal"), TEXT("0") },
			{ TEXT("r.LumenScene.Radiosity.Temporal"), TEXT("0") },
			{ TEXT("r.Lumen.Reflections.Temporal"), TEXT("0") },
		};

		enum class EPhase : uint8
		{
			Idle,
			// The recipe is applied; waiting for every affected world to render SettleFrames frames under it.
			Recipe,
			// The recipe is handed back; waiting for every affected world to render HistoryFrames frames, so the temporal
			// filters hold settled history.
			History,
		};

		// A world's scene frame number goes up each time its scene is rendered (FRendererModule::
		// BeginRenderingViewFamilies, on the game thread), and not for a UI-only draw or one with world rendering off.
		// Another render of the scene in the same engine frame (a Sequencer thumbnail) also bumps it, so a world counts
		// at most one rendered frame per engine frame.
		uint32 GetSceneFrame(const UWorld* const World)
		{
			return (World != nullptr && World->Scene != nullptr) ? World->Scene->GetFrameNumber() : 0;
		}

		// Whether the world renders frames to count: it has a game viewport that draws the world. A dedicated server, or
		// a client gone Headless mid-settle, would otherwise hold the settle until it gave up.
		bool RendersWorld(const UWorld* const World)
		{
			const FWorldContext* const Context = World != nullptr ? GEngine->GetWorldContextFromWorld(World) : nullptr;
			return Context != nullptr && Context->GameViewport != nullptr && !Context->GameViewport->bDisableWorldRendering;
		}

		struct FWorldCount
		{
			TWeakObjectPtr<const UWorld> World;
			// The scene frame number last seen, and the engine frames in this phase in which it moved.
			uint32 LastSceneFrame = 0;
			int32 RenderedFrames = 0;
		};

		struct FState
		{
			// A tag of its own, so handing these cvars back never disturbs the frame-limit cvars a capture also holds at
			// temporary priority.
			FName Tag = FName(TEXT("PlayCheckLightingSettle"));
			EPhase Phase = EPhase::Idle;
			FString Reason;
			TArray<FWorldCount> Worlds;
			// The engine frame of the latest Request and of the latest counted tick: one tick is counted per engine frame,
			// however many times the core ticker runs in it, and none on the request's own frame.
			uint64 RequestFrame = 0;
			uint64 LastTickFrame = 0;
			// Engine frames waited in this phase, for the timeout.
			int32 FramesWaited = 0;
			bool bApplied = false;
			bool bOverBudgetWarned = false;
			bool bShutDown = false;
			FTSTicker::FDelegateHandle TickerHandle;
			FOnSettle OnSettle;
			FOnSettleEnded OnSettleEnded;
		};

		FState& GetState()
		{
			static FState State;
			return State;
		}

		void ApplyCVars(FState& State)
		{
			if (State.bApplied)
			{
				return;
			}
			FString Summary;
			for (const FSettleCVar& Setting : SettleCVars)
			{
				IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(Setting.Name);
				if (CVar == nullptr)
				{
					continue;
				}
				const FString Prior = CVar->GetString();
				CVar->Set(Setting.Value, ECVF_SetByTemp, State.Tag);
				Summary += FString::Printf(TEXT(" %s=%s->%s"), Setting.Name, *Prior, *CVar->GetString());
				if (CVar->GetString() != Setting.Value)
				{
					UE_LOGF(LogPlayCheck, Warning,
						"PlayCheck lighting settle: %ls=%ls is held at a higher priority, so the settle cannot set it to %ls -- lighting may still be converging after the settle reports done, so frames that follow may look washed out or dark",
						Setting.Name, *CVar->GetString(), Setting.Value);
				}
			}
			State.bApplied = true;
			UE_LOGF(LogPlayCheck, Log, "PlayCheck lighting settle: recipe applied (%ls):%ls", *State.Reason, *Summary);
		}

		void RestoreCVars(FState& State)
		{
			if (!State.bApplied)
			{
				return;
			}
			for (const FSettleCVar& Setting : SettleCVars)
			{
				if (IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(Setting.Name))
				{
					CVar->Unset(ECVF_SetByTemp, State.Tag);
				}
			}
			State.bApplied = false;
		}

		// The recipe adds GPU work: a quarter of the surface cache recaptured and every radiance cache probe retraced each
		// frame. On a GPU already over its video memory budget, and paging, that work can hang the device: four -game
		// clients on one GPU at about twice their budgets hit DXGI_ERROR_DEVICE_HUNG during settles (2026-11-06). So over
		// budget the recipe is not applied, or is handed back at once, and the settle only counts its frames.
		bool IsOverMemoryBudget(FState& State)
		{
			FRHIMemoryStats Stats;
			RHIGetMemoryStats(Stats);
			if (!Stats.IsValid() || Stats.UsedLocal <= Stats.BudgetLocal)
			{
				return false;
			}
			if (!State.bOverBudgetWarned)
			{
				State.bOverBudgetWarned = true;
				UE_LOGF(LogPlayCheck, Warning,
					"PlayCheck lighting settle: the GPU is over its video memory budget (%.0f of %.0f MB used), so the settle runs without its recipe (%ls), whose extra GPU work can hang an over-committed GPU -- lighting converges at Lumen's own pace, so frames after the settle may look washed out or dark",
					Stats.UsedLocal / (1024.0 * 1024.0), Stats.BudgetLocal / (1024.0 * 1024.0), *State.Reason);
			}
			return true;
		}

		// Applies the recipe, or hands it back once the GPU is over its video memory budget; it then stays off until the
		// settle ends, so a budget hovering at its limit does not switch it on and off.
		void UpdateCVars(FState& State)
		{
			if (State.bOverBudgetWarned || IsOverMemoryBudget(State))
			{
				RestoreCVars(State);
			}
			else
			{
				ApplyCVars(State);
			}
		}

		// Starts a phase: every world's count starts from its scene's frame number now.
		void BeginPhase(FState& State, const EPhase Phase)
		{
			State.Phase = Phase;
			State.FramesWaited = 0;
			for (FWorldCount& Count : State.Worlds)
			{
				Count.LastSceneFrame = GetSceneFrame(Count.World.Get());
				Count.RenderedFrames = 0;
			}
		}

		// Called once per engine frame: whether every affected world has rendered Needed frames in this phase. Past
		// MaxWaitFrames it gives up on the worlds that have not, naming them.
		bool IsPhaseDone(FState& State, const int32 Needed)
		{
			// A world torn down, or no longer drawn, mid-settle has nothing left to settle.
			State.Worlds.RemoveAll([](const FWorldCount& Count) { return !RendersWorld(Count.World.Get()); });
			FString Waiting;
			for (FWorldCount& Count : State.Worlds)
			{
				const uint32 SceneFrame = GetSceneFrame(Count.World.Get());
				if (SceneFrame != Count.LastSceneFrame)
				{
					Count.LastSceneFrame = SceneFrame;
					++Count.RenderedFrames;
				}
				if (Count.RenderedFrames < Needed)
				{
					Waiting += FString::Printf(TEXT(" %s (%d of %d frames)"), *GetNameSafe(Count.World.Get()), Count.RenderedFrames, Needed);
				}
			}
			if (Waiting.IsEmpty())
			{
				return true;
			}
			if (++State.FramesWaited < MaxWaitFrames)
			{
				return false;
			}
			UE_LOGF(LogPlayCheck, Warning,
				"PlayCheck lighting settle: gave up after %d engine frames waiting for worlds that did not render (minimized, or world rendering off):%ls -- their lighting may still be settling (%ls)",
				MaxWaitFrames, *Waiting, *State.Reason);
			return true;
		}

		bool Tick(float /*DeltaSeconds*/)
		{
			FState& State = GetState();
			if (GFrameCounter <= State.RequestFrame || GFrameCounter == State.LastTickFrame)
			{
				return true;
			}
			State.LastTickFrame = GFrameCounter;
			if (State.Phase == EPhase::Recipe)
			{
				UpdateCVars(State);
				if (IsPhaseDone(State, SettleFrames))
				{
					RestoreCVars(State);
					BeginPhase(State, EPhase::History);
				}
				return true;
			}
			if (State.Phase == EPhase::History && !IsPhaseDone(State, HistoryFrames))
			{
				return true;
			}
			UE_LOGF(LogPlayCheck, Log, "PlayCheck lighting settle: settled (%ls)", *State.Reason);
			State.Phase = EPhase::Idle;
			State.Worlds.Reset();
			State.bOverBudgetWarned = false;
			// Returning false removes this ticker, so it must not be removed again.
			State.TickerHandle.Reset();
			// The ticker may run after this frame's views were rendered, so this frame is counted as the settle's too.
			State.OnSettleEnded.Broadcast(static_cast<int64>(GFrameCounter) + 1);
			return false;
		}
	}

	void Request(const TCHAR* const Reason, const TConstArrayView<const UWorld*> Worlds)
	{
		using namespace Private;
		FState& State = GetState();
		if (State.bShutDown)
		{
			return;
		}
		if (!Algo::AnyOf(Worlds, &RendersWorld))
		{
			// No world draws the new content, so nothing needs settling.
			return;
		}
		const bool bRestart = State.Phase != EPhase::Idle;
		State.Reason = Reason;
		State.RequestFrame = GFrameCounter;
		// The recipe is process-wide: it resets every drawn world's temporal history, not only the new content's, so
		// every world a viewport draws is counted.
		State.Worlds.Reset();
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (RendersWorld(Context.World()))
			{
				State.Worlds.Add({ Context.World() });
			}
		}
		// A restart means new content: every world settles again from the start, under the recipe.
		BeginPhase(State, EPhase::Recipe);
		UE_LOGF(LogPlayCheck, Log, "PlayCheck lighting settle: %ls (%ls) until %d world(s) each render %d frames",
			bRestart ? TEXT("restarted") : TEXT("started"), *State.Reason, State.Worlds.Num(), SettleFrames);
		UpdateCVars(State);
		if (!State.TickerHandle.IsValid())
		{
			State.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Private::Tick));
		}
		State.OnSettle.Broadcast(State.Reason, static_cast<int64>(GFrameCounter));
	}

	bool IsActive()
	{
		return Private::GetState().Phase != Private::EPhase::Idle;
	}

	const FString* GetActiveReason()
	{
		const Private::FState& State = Private::GetState();
		return State.Phase != Private::EPhase::Idle ? &State.Reason : nullptr;
	}

	FOnSettle& OnSettle()
	{
		return Private::GetState().OnSettle;
	}

	FOnSettleEnded& OnSettleEnded()
	{
		return Private::GetState().OnSettleEnded;
	}

	void Startup()
	{
		Private::GetState().bShutDown = false;
	}

	void Shutdown()
	{
		using namespace Private;
		FState& State = GetState();
		State.bShutDown = true;
		State.Phase = EPhase::Idle;
		State.Worlds.Reset();
		if (State.TickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(State.TickerHandle);
			State.TickerHandle.Reset();
		}
		RestoreCVars(State);
		// Their listeners are in the unloading module.
		State.OnSettle.Clear();
		State.OnSettleEnded.Clear();
	}
}

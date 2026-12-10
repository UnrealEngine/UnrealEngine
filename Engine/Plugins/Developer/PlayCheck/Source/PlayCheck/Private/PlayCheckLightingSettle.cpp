// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

#if WITH_EDITOR
#include "Editor/EditorEngineDelegates.h"
#endif

namespace UE::PlayCheck::LightingSettle
{
	namespace Private
	{
		static TAutoConsoleVariable<int32> CVarForceOverBudget(
			TEXT("capture.LightingSettle.ForceOverBudget"),
			0,
			TEXT("Debug: 1 makes the lighting settle read the GPU as over its video memory budget, which turns its Lumen recipe off\n")
			TEXT("for the rest of the play session, as a real over-budget reading does. Setting it back to 0 does not turn the recipe\n")
			TEXT("back on; the next play session does."),
			ECVF_Default);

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
			// Whether it rendered every frame of the recipe phase, rather than being given up on.
			bool bRecipeRendered = false;
			// Whether a level was added to it while the settle ran, which the recipe may not have covered.
			bool bLevelAddedMidSettle = false;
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
			// Set by the first over-budget reading; cleared only when a play session begins.
			bool bRecipeSuppressed = false;
			bool bShutDown = false;
			// The worlds the last settle ended with, each rendered through both its phases with no level added meanwhile,
			// less any a level was added to since; emptied when a settle starts and when a play session begins.
			TArray<TWeakObjectPtr<const UWorld>> SettledWorlds;
			FTSTicker::FDelegateHandle TickerHandle;
			FDelegateHandle PlaySessionBeginHandle;
			FDelegateHandle LevelAddedHandle;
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
		// The first over-budget reading suppresses the recipe for the rest of the play session.
		bool IsOverMemoryBudget(FState& State)
		{
			const bool bForced = CVarForceOverBudget.GetValueOnGameThread() != 0;
			FRHIMemoryStats Stats;
			RHIGetMemoryStats(Stats);
			if (!bForced && (!Stats.IsValid() || Stats.UsedLocal <= Stats.BudgetLocal))
			{
				return false;
			}
			State.bRecipeSuppressed = true;
			UE_LOGF(LogPlayCheck, Warning,
				"PlayCheck lighting settle: the GPU is over its video memory budget (%.0f of %.0f MB used%ls), so the recipe stays off for the rest of the play session, from this settle (%ls) on, since its extra GPU work can hang an over-committed GPU -- lighting converges at Lumen's own pace, so frames after a settle may look washed out or dark",
				Stats.UsedLocal / (1024.0 * 1024.0), Stats.BudgetLocal / (1024.0 * 1024.0),
				bForced ? TEXT(", forced by capture.LightingSettle.ForceOverBudget") : TEXT(""), *State.Reason);
			return true;
		}

		// Off once suppressed, since the budget swings back under its limit as worlds stream.
		void UpdateCVars(FState& State)
		{
			if (State.bRecipeSuppressed || IsOverMemoryBudget(State))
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
					for (FWorldCount& Count : State.Worlds)
					{
						Count.bRecipeRendered = Count.RenderedFrames >= SettleFrames;
					}
					RestoreCVars(State);
					BeginPhase(State, EPhase::History);
				}
				return true;
			}
			if (State.Phase == EPhase::History && !IsPhaseDone(State, HistoryFrames))
			{
				return true;
			}
			// A world the timeout gave up on in either phase has not settled, nor has one that took in a level meanwhile, and no
			// world has once the recipe was suppressed: Lumen then converges at its own pace, well past the settle's frames.
			State.SettledWorlds.Reset();
			for (const FWorldCount& Count : State.Worlds)
			{
				if (!State.bRecipeSuppressed && Count.bRecipeRendered && Count.RenderedFrames >= HistoryFrames && !Count.bLevelAddedMidSettle)
				{
					State.SettledWorlds.Add(Count.World);
				}
			}
			UE_LOGF(LogPlayCheck, Log, "PlayCheck lighting settle: settled (%ls), %d of %d world(s) fully", *State.Reason, State.SettledWorlds.Num(), State.Worlds.Num());
			State.Phase = EPhase::Idle;
			State.Worlds.Reset();
			// Returning false removes this ticker, so it must not be removed again.
			State.TickerHandle.Reset();
			// The ticker may run after this frame's views were rendered, so this frame is counted as the settle's too.
			State.OnSettleEnded.Broadcast(static_cast<int64>(GFrameCounter) + 1);
			return false;
		}

		// New content in a world: its lighting converges again from here, so it is not settled, nor will the settle running
		// now leave it settled, unless that settle was started in this same frame (a capture's level_streamed restart, whose
		// handler can run before this one), which counts it from the start.
		void OnLevelAddedToWorld(ULevel* const /*Level*/, UWorld* const World)
		{
			FState& State = GetState();
			if (State.SettledWorlds.Remove(TWeakObjectPtr<const UWorld>(World)) > 0)
			{
				UE_LOGF(LogPlayCheck, Verbose, "PlayCheck lighting settle: a level was added to %ls, so its lighting is no longer settled", *GetNameSafe(World));
			}
			for (FWorldCount& Count : State.Worlds)
			{
				if (Count.World.Get() == World && State.RequestFrame != GFrameCounter)
				{
					Count.bLevelAddedMidSettle = true;
				}
			}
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
		// One restart per engine frame: a later request in it only recounts the worlds, since one may have begun drawing
		// since the first.
		const bool bJoined = bRestart && State.RequestFrame == GFrameCounter;
		if (!bJoined)
		{
			State.Reason = Reason;
			State.RequestFrame = GFrameCounter;
		}
		// The recipe is process-wide: it resets every drawn world's temporal history, not only the new content's, so
		// every world a viewport draws is counted, and none counts as settled until it ends.
		State.SettledWorlds.Reset();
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
		if (bJoined)
		{
			return;
		}
		UE_LOGF(LogPlayCheck, Log, "PlayCheck lighting settle: %ls (%ls) until %d world(s) each render %d frames%ls",
			bRestart ? TEXT("restarted") : TEXT("started"), *State.Reason, State.Worlds.Num(), SettleFrames,
			State.bRecipeSuppressed ? TEXT(", without the recipe (off for the rest of the play session: the GPU went over its video memory budget)") : TEXT(""));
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

	bool IsSettled(const TConstArrayView<const UWorld*> Worlds)
	{
		using namespace Private;
		const FState& State = GetState();
		if (State.Phase != EPhase::Idle)
		{
			return false;
		}
		for (const UWorld* const World : Worlds)
		{
			if (RendersWorld(World) && !State.SettledWorlds.Contains(TWeakObjectPtr<const UWorld>(World)))
			{
				return false;
			}
		}
		return true;
	}

	bool IsRecipeSuppressed()
	{
		return Private::GetState().bRecipeSuppressed;
	}

	void BeginPlaySession()
	{
		Private::FState& State = Private::GetState();
		if (State.bRecipeSuppressed)
		{
			UE_LOGF(LogPlayCheck, Log, "PlayCheck lighting settle: a play session begins, so the recipe is back on");
		}
		State.bRecipeSuppressed = false;
		State.SettledWorlds.Reset();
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
		Private::FState& State = Private::GetState();
		State.bShutDown = false;
		if (!State.LevelAddedHandle.IsValid())
		{
			State.LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddStatic(&Private::OnLevelAddedToWorld);
		}
#if WITH_EDITOR
		if (!State.PlaySessionBeginHandle.IsValid())
		{
			State.PlaySessionBeginHandle = UE::Editor::PIE::OnBegin.AddLambda([](const bool /*bIsSimulating*/) { BeginPlaySession(); });
		}
#endif
	}

	void Shutdown()
	{
		using namespace Private;
		FState& State = GetState();
#if WITH_EDITOR
		UE::Editor::PIE::OnBegin.Remove(State.PlaySessionBeginHandle);
		State.PlaySessionBeginHandle.Reset();
#endif
		FWorldDelegates::LevelAddedToWorld.Remove(State.LevelAddedHandle);
		State.LevelAddedHandle.Reset();
		State.bShutDown = true;
		State.Phase = EPhase::Idle;
		State.Worlds.Reset();
		State.SettledWorlds.Reset();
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

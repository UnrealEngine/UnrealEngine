// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Slate/SceneViewport.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "PlayCheckBurstManager.h"
#include "PlayCheckLightingSettle.h"
#include "PlayCheckModule.h"
#include "PlayCheckPlayers.h"
#include "RHIStats.h"
#include "Templates/PointerVariants.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

// The settle against one transient Game world the test registers with a game viewport client of its own, so the settle
// counts it as a drawn world. Nothing renders that world, so the settle holds in its recipe phase until the test turns the
// world's rendering off, which ends it within two engine frames. The recipe is observed through CardCaptureFactor, its
// first cvar; capture.LightingSettle.ForceOverBudget stands in for a GPU over its video memory budget.
namespace PlayCheckLightingSettleTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
	// Engine frames a step waits for the settle's ticker before failing.
	constexpr int32 MaxStepFrames = 30;
	const TCHAR* const RecipeCVarName = TEXT("r.LumenScene.SurfaceCache.CardCaptureFactor");
	const TCHAR* const RecipeValue = TEXT("4");

	struct FFixture
	{
		UWorld* World = nullptr;
		TStrongObjectPtr<UGameViewportClient> ViewportClient;
		TSharedPtr<FSceneViewport> Viewport;
		FName ForceTag = FName(TEXT("PlayCheckLightingSettleTest"));
		IConsoleVariable* ForceCVar = nullptr;
		IConsoleVariable* RecipeCVar = nullptr;
		FString PriorRecipeValue;
		FDelegateHandle SettleHandle;
		int32 SettleBroadcasts = 0;
		int32 StepFrames = 0;
		bool bRealOverBudget = false;

		void Create()
		{
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
			check(World);
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
			WorldContext.SetCurrentWorld(World);
			ViewportClient.Reset(NewObject<UGameViewportClient>(GEngine));
			// The engine detaches a game viewport client with no viewport every tick.
			Viewport = FSceneViewport::Create(TStrongPtrVariant<FViewportClient>(ViewportClient.Get()), nullptr);
			ViewportClient->Viewport = Viewport.Get();
			WorldContext.GameViewport = ViewportClient.Get();
		}

		void Destroy()
		{
			UE::PlayCheck::LightingSettle::OnSettle().Remove(SettleHandle);
			if (ForceCVar != nullptr)
			{
				ForceCVar->Unset(ECVF_SetByTemp, ForceTag);
			}
			if (World != nullptr)
			{
				if (FWorldContext* const WorldContext = GEngine->GetWorldContextFromWorld(World))
				{
					WorldContext->GameViewport = nullptr;
				}
				GEngine->DestroyWorldContext(World);
				World->DestroyWorld(/*bInformEngineOfWorld=*/false);
				World = nullptr;
			}
			if (ViewportClient.IsValid())
			{
				ViewportClient->Viewport = nullptr;
			}
			// The viewport holds its client, so it goes first.
			Viewport.Reset();
			ViewportClient.Reset();
			UE::PlayCheck::LightingSettle::BeginPlaySession();
		}

		void SetRendering(const bool bRender) const
		{
			ViewportClient->bDisableWorldRendering = !bRender;
		}

		void SetForced(const bool bForce) const
		{
			if (bForce)
			{
				ForceCVar->Set(TEXT("1"), ECVF_SetByTemp, ForceTag);
			}
			else
			{
				ForceCVar->Unset(ECVF_SetByTemp, ForceTag);
			}
		}

		bool IsRecipeApplied() const
		{
			return RecipeCVar->GetString() == RecipeValue;
		}

		// Counts one engine frame of a bounded wait; true once it is over.
		bool StepTimedOut(FAutomationTestBase& Test, const TCHAR* const What)
		{
			if (++StepFrames < MaxStepFrames)
			{
				return false;
			}
			Test.AddError(FString::Printf(TEXT("%s did not happen within %d engine frames"), What, MaxStepFrames));
			return true;
		}

		bool EndStep()
		{
			StepFrames = 0;
			return true;
		}
	};

	bool RefuseWhileSomethingIsLive(FAutomationTestBase& Test)
	{
		if (!FPlayCheckModule::Get().IsIdle())
		{
			Test.AddError(TEXT("a capture is in flight -- run this with no capture running"));
			return true;
		}
		if (!UE::PlayCheck::ListLivePlayers().IsEmpty())
		{
			Test.AddError(FString::Printf(TEXT("a play session is live (%s) -- run this with no PIE session open"), *UE::PlayCheck::DescribeLivePlayers()));
			return true;
		}
		if (UE::PlayCheck::LightingSettle::IsActive())
		{
			Test.AddError(TEXT("a lighting settle is running -- run this with none running"));
			return true;
		}
		return false;
	}
}

// One over-budget reading keeps the recipe off through the rest of that settle and every later one, though the budget
// recovers; repeat requests in one engine frame broadcast once; a new play session turns the recipe back on.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckLightingSettleOverBudgetLatchTest, "PlayCheck.LightingSettle.OverBudgetLatch", PlayCheckLightingSettleTest::Flags)

bool FPlayCheckLightingSettleOverBudgetLatchTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckLightingSettleTest;
	namespace Settle = UE::PlayCheck::LightingSettle;
	if (RefuseWhileSomethingIsLive(*this))
	{
		return false;
	}
	const TSharedRef<FFixture> Fixture = MakeShared<FFixture>();
	Fixture->ForceCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("capture.LightingSettle.ForceOverBudget"));
	Fixture->RecipeCVar = IConsoleManager::Get().FindConsoleVariable(RecipeCVarName);
	if (!TestNotNull(TEXT("capture.LightingSettle.ForceOverBudget exists"), Fixture->ForceCVar)
		|| !TestNotNull(TEXT("the recipe's CardCaptureFactor cvar exists"), Fixture->RecipeCVar))
	{
		return false;
	}
	Fixture->PriorRecipeValue = Fixture->RecipeCVar->GetString();
	if (Fixture->PriorRecipeValue == RecipeValue)
	{
		AddError(FString::Printf(TEXT("%s is already %s, so the recipe cannot be observed"), RecipeCVarName, RecipeValue));
		return false;
	}
	Settle::BeginPlaySession();
	Fixture->Create();
	Fixture->SettleHandle = Settle::OnSettle().AddLambda([WeakFixture = TWeakPtr<FFixture>(Fixture)](const FString&, int64)
	{
		if (const TSharedPtr<FFixture> Pinned = WeakFixture.Pin())
		{
			++Pinned->SettleBroadcasts;
		}
	});

	// The forced reading always logs it; a GPU really over budget logs it again in the new play session.
	AddExpectedMessagePlain(TEXT("the GPU is over its video memory budget"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);

	// Under budget the recipe applies, and two more requests in the same frame join the first. The budget is read here,
	// so the latch is checked against it and not against itself.
	FRHIMemoryStats MemoryStats;
	RHIGetMemoryStats(MemoryStats);
	Fixture->bRealOverBudget = MemoryStats.IsValid() && MemoryStats.UsedLocal > MemoryStats.BudgetLocal;
	Settle::Request(TEXT("test_start"), { Fixture->World });
	TestTrue(TEXT("a request for a drawn world starts the settle"), Settle::IsActive());
	TestEqual(TEXT("the recipe is suppressed only when the GPU is over its video memory budget"), Settle::IsRecipeSuppressed(), Fixture->bRealOverBudget);
	if (Fixture->bRealOverBudget)
	{
		AddInfo(TEXT("this GPU is over its video memory budget already, so the under-budget checks are skipped"));
	}
	else
	{
		TestTrue(TEXT("under budget the recipe is applied"), Fixture->IsRecipeApplied());
	}
	Settle::Request(TEXT("test_repeat"), { Fixture->World });
	Settle::Request(TEXT("test_repeat"), { Fixture->World });
	TestEqual(TEXT("requests in one engine frame broadcast once"), Fixture->SettleBroadcasts, 1);
	const FString* const ActiveReason = Settle::GetActiveReason();
	TestTrue(TEXT("a joined request keeps the first reason"), ActiveReason != nullptr && *ActiveReason == TEXT("test_start"));
	Fixture->SetForced(true);

	// The settle's next tick reads over budget and hands the recipe back.
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture]()
	{
		if (!Settle::IsRecipeSuppressed())
		{
			return Fixture->StepTimedOut(*this, TEXT("the forced over-budget reading"));
		}
		TestFalse(TEXT("over budget mid-settle the recipe is handed back"), Fixture->IsRecipeApplied());
		TestEqual(TEXT("handed back to its prior value"), Fixture->RecipeCVar->GetString(), Fixture->PriorRecipeValue);
		TestTrue(TEXT("the settle keeps counting without the recipe"), Settle::IsActive());
		Fixture->SetRendering(false);
		return Fixture->EndStep();
	}));

	// After the settle ends and the budget recovers, a later settle still runs without the recipe.
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture]()
	{
		if (Settle::IsActive())
		{
			return Fixture->StepTimedOut(*this, TEXT("the settle's end once its world stopped drawing"));
		}
		TestTrue(TEXT("suppression outlives the settle that saw over budget"), Settle::IsRecipeSuppressed());
		Fixture->SetForced(false);
		Fixture->SetRendering(true);
		const int32 BroadcastsBefore = Fixture->SettleBroadcasts;
		Settle::Request(TEXT("test_level_streamed"), { Fixture->World });
		TestTrue(TEXT("a later request still starts a settle"), Settle::IsActive());
		TestEqual(TEXT("a later request broadcasts"), Fixture->SettleBroadcasts, BroadcastsBefore + 1);
		TestFalse(TEXT("a later settle starts without the recipe"), Fixture->IsRecipeApplied());
		return Fixture->EndStep();
	}));

	// Its ticks keep the recipe off though the budget reads fine.
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture]()
	{
		if (++Fixture->StepFrames < 3)
		{
			return false;
		}
		TestTrue(TEXT("the later settle is still running"), Settle::IsActive());
		TestTrue(TEXT("still suppressed with the budget back under its limit"), Settle::IsRecipeSuppressed());
		TestFalse(TEXT("the later settle's ticks never apply the recipe"), Fixture->IsRecipeApplied());
		Settle::BeginPlaySession();
		TestFalse(TEXT("a new play session lifts the suppression"), Settle::IsRecipeSuppressed());
		return Fixture->EndStep();
	}));

	// The running settle's next tick applies the recipe again.
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture]()
	{
		if (!Fixture->bRealOverBudget && !Fixture->IsRecipeApplied())
		{
			return Fixture->StepTimedOut(*this, TEXT("the recipe's return in a new play session"));
		}
		Fixture->SetRendering(false);
		return Fixture->EndStep();
	}));

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture]()
	{
		if (Settle::IsActive() && !Fixture->StepTimedOut(*this, TEXT("the last settle's end")))
		{
			return false;
		}
		TestEqual(TEXT("the recipe is handed back when the settle ends"), Fixture->RecipeCVar->GetString(), Fixture->PriorRecipeValue);
		Fixture->Destroy();
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/World.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "RenderUtils.h"
#include "ScenePrivate.h"
#include "Tests/AutomationCommon.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

namespace UE::EarlyZPassModeTests
{
	struct FEarlyZPassState
	{
		EDepthDrawingMode Mode = DDM_None;
		bool bMovable = false;
		FExclusiveDepthStencil::Type DepthStencilAccess = FExclusiveDepthStencil::DepthNop_StencilNop;

		bool operator==(const FEarlyZPassState& Other) const
		{
			return Mode == Other.Mode && bMovable == Other.bMovable && DepthStencilAccess == Other.DepthStencilAccess;
		}
	};

	FEarlyZPassState ReadState_RenderThread(const FScene& Scene)
	{
		FEarlyZPassState State;
		State.Mode = Scene.GetEarlyZPassMode();
		State.bMovable = Scene.IsEarlyZPassMovable();
		State.DepthStencilAccess = Scene.GetDefaultBasePassDepthStencilAccess();
		return State;
	}

	FEarlyZPassState ReadState(const FScene& Scene)
	{
		FEarlyZPassState State;
		const FScene* ScenePtr = &Scene;
		ENQUEUE_RENDER_COMMAND(ReadEarlyZPassState)(
			[ScenePtr, &State](FRHICommandListBase&)
		{
			State = ReadState_RenderThread(*ScenePtr);
		});
		FlushRenderingCommands();
		return State;
	}

	FEarlyZPassState ComputeState(const FScene& Scene)
	{
		FEarlyZPassState State;
		FScene::ComputeEarlyZPassMode(Scene.GetFeatureLevel(), State.Mode, State.bMovable);
		State.DepthStencilAccess = FScene::ComputeDefaultBasePassDepthStencilAccess(Scene.GetFeatureLevel());
		return State;
	}
}

/**
 * Renderers read the early Z pass state on the render thread for their whole frame, so a game thread update must not change
 * it under a render command that is already running; it lands in order, after that command.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEarlyZPassModeRenderThreadOwnedTest, "System.Renderer.EarlyZPassMode.UpdateIsOrderedWithRenderCommands", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI)
bool FEarlyZPassModeRenderThreadOwnedTest::RunTest(const FString& Parameters)
{
	using namespace UE::EarlyZPassModeTests;

	UWorld* World = AutomationCommon::GetAnyGameWorld();
	FScene* Scene = World && World->Scene ? World->Scene->GetRenderScene() : nullptr;
	if (!Scene)
	{
		AddError(TEXT("Needs a game world with a scene, run with -game"));
		return false;
	}

	if (!GIsThreadedRendering)
	{
		AddInfo(TEXT("Skipped: needs a rendering thread to hold a render command open"));
		return true;
	}

	// Pick a setting that changes the state on this platform.
	if (Scene->GetShadingPath() != EShadingPath::Deferred)
	{
		AddInfo(TEXT("Skipped: the mobile early Z pass state has no setting that changes at runtime"));
		return true;
	}

	const bool bFullDepthPass = ShouldForceFullDepthPass(Scene->GetShaderPlatform());
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(bFullDepthPass ? TEXT("r.BasePassWriteDepthEvenWithFullPrepass") : TEXT("r.EarlyZPass"));
	if (!TestNotNull(TEXT("Console variable"), CVar))
	{
		return false;
	}

	const int32 OriginalValue = CVar->GetInt();
	const int32 ChangedValue = bFullDepthPass ? (OriginalValue == 0 ? 1 : 0) : (OriginalValue == 0 ? 2 : 0);

	// Tagged SetByTemp writes are unset afterwards, restoring both the value and its set-by priority. Only the interactive
	// console outranks SetByTemp, so a value set from there is overwritten and restored at console priority.
	const EConsoleVariableFlags OriginalSetBy = EConsoleVariableFlags(CVar->GetFlags() & ECVF_SetByMask);
	const bool bOverrideConsole = OriginalSetBy > ECVF_SetByTemp;
	const FName OverrideTag(TEXT("EarlyZPassModeTest"));
	auto RestoreCVar = [CVar, OriginalValue, OriginalSetBy, bOverrideConsole, OverrideTag]()
	{
		if (bOverrideConsole)
		{
			CVar->Set(OriginalValue, OriginalSetBy);
		}
		else
		{
			CVar->Unset(ECVF_SetByTemp, OverrideTag);
		}
	};

	// Bring the scene in line with the current settings before measuring.
	Scene->UpdateEarlyZPassMode();
	const FEarlyZPassState Before = ReadState(*Scene);

	if (bOverrideConsole)
	{
		CVar->Set(ChangedValue, OriginalSetBy);
	}
	else
	{
		CVar->Set(ChangedValue, ECVF_SetByTemp, OverrideTag);
	}
	const FEarlyZPassState Expected = ComputeState(*Scene);
	if (!TestFalse(TEXT("Changing the setting changes the early Z pass state"), Expected == Before))
	{
		RestoreCVar();
		Scene->UpdateEarlyZPassMode();
		FlushRenderingCommands();
		return false;
	}

	// Hold a render command open across the game thread update.
	FEventRef CommandStarted;
	FEventRef UpdateDone;
	FEarlyZPassState InCommandBefore;
	FEarlyZPassState InCommandAfter;
	bool bUpdateObserved = false;
	const FScene* ScenePtr = Scene;
	FEvent* CommandStartedPtr = CommandStarted.Get();
	FEvent* UpdateDonePtr = UpdateDone.Get();
	ENQUEUE_RENDER_COMMAND(HoldEarlyZPassState)(
		[ScenePtr, CommandStartedPtr, UpdateDonePtr, &InCommandBefore, &InCommandAfter, &bUpdateObserved](FRHICommandListBase&)
	{
		InCommandBefore = ReadState_RenderThread(*ScenePtr);
		CommandStartedPtr->Trigger();
		bUpdateObserved = UpdateDonePtr->Wait(FTimespan::FromSeconds(30));
		InCommandAfter = ReadState_RenderThread(*ScenePtr);
	});

	const bool bCommandStarted = CommandStarted->Wait(FTimespan::FromSeconds(30));
	Scene->UpdateEarlyZPassMode();
	UpdateDone->Trigger();
	FlushRenderingCommands();

	const FEarlyZPassState After = ReadState(*Scene);

	RestoreCVar();
	Scene->UpdateEarlyZPassMode();
	FlushRenderingCommands();

	TestTrue(TEXT("The render command started"), bCommandStarted);
	TestTrue(TEXT("The render command stayed open across the update"), bUpdateObserved);
	TestEqual(TEXT("The setting is restored"), CVar->GetInt(), OriginalValue);
	TestTrue(TEXT("The set-by priority is restored"), (CVar->GetFlags() & ECVF_SetByMask) == OriginalSetBy);
	TestTrue(TEXT("The state is unchanged while a render command runs"), InCommandBefore == InCommandAfter);
	TestTrue(TEXT("The running render command sees the old state"), InCommandBefore == Before);
	TestTrue(TEXT("The update lands after the running render command"), After == Expected);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/** cadence.Test.HasDynamicsTier: one switch that sets every CVar of a networked physics test setup, from stock async physics up to full Cadence resimulation. */

#include "CadenceLog.h"
#include "HAL/IConsoleManager.h"
#include "Misc/DelayedAutoRegister.h"

namespace UE::Cadence::Private
{
	static constexpr int32 NumHasDynamicsTiers = 6;

	struct FHasDynamicsTierCVar
	{
		const TCHAR* Name;
		const TCHAR* Values[NumHasDynamicsTiers];

		/** Owned by a change that may not be in this build; skipped without a warning when missing. */
		bool bOptional;
	};

	/** Columns are tiers 1-6: stock async physics, blocking async physics pacing, fixed tick, fixed tick with Cadence input, full Cadence resimulation, variable frame over the async physics pacing UEFN ships (p.AsyncPhysicsBlockMode 2, steps past p.MaxPhysicsStepsPerGameTick dropped). */
	static const FHasDynamicsTierCVar HasDynamicsTierCVars[] =
	{
		{ TEXT("cadence.Enable"),                              { TEXT("0"), TEXT("0"),  TEXT("1"), TEXT("1"), TEXT("1"), TEXT("1") },  false },
		{ TEXT("cadence.FrameModel"),                          { TEXT("0"), TEXT("0"),  TEXT("0"), TEXT("0"), TEXT("0"), TEXT("1") },  false },
		{ TEXT("cadence.Input.Enable"),                        { TEXT("0"), TEXT("0"),  TEXT("0"), TEXT("1"), TEXT("1"), TEXT("1") },  false },
		{ TEXT("cadence.Input.FilterBySubscription"),          { TEXT("1"), TEXT("1"),  TEXT("1"), TEXT("0"), TEXT("0"), TEXT("1") },  false },
		{ TEXT("cadence.StateReplication.Enable"),             { TEXT("0"), TEXT("0"),  TEXT("0"), TEXT("0"), TEXT("1"), TEXT("1") },  false },
		{ TEXT("cadence.PhysicsResim.DriveFromGameThread"),    { TEXT("0"), TEXT("0"),  TEXT("0"), TEXT("0"), TEXT("1"), TEXT("0") },  false },
		{ TEXT("cadence.GTResim.Enable"),                      { TEXT("0"), TEXT("0"),  TEXT("0"), TEXT("0"), TEXT("1"), TEXT("1") },  false },
		{ TEXT("cadence.Resim.MarshalGameThreadWrites"),       { TEXT("0"), TEXT("0"),  TEXT("0"), TEXT("0"), TEXT("1"), TEXT("0") },  false },
		{ TEXT("cadence.Resim.AlwaysStepPhysics"),             { TEXT("0"), TEXT("0"),  TEXT("0"), TEXT("0"), TEXT("1"), TEXT("0") },  false },
		{ TEXT("p.AsyncPhysicsBlockMode"),                     { TEXT("0"), TEXT("1"),  TEXT("0"), TEXT("0"), TEXT("0"), TEXT("2") },  false },
		{ TEXT("p.AsyncInterpolationMultiplier"),              { TEXT("2"), TEXT("1"),  TEXT("2"), TEXT("2"), TEXT("2"), TEXT("2") },  false },
		{ TEXT("p.Resim.RewindBeforeAdvance"),                 { TEXT("1"), TEXT("0"),  TEXT("1"), TEXT("1"), TEXT("1"), TEXT("1") },  false },
		{ TEXT("p.Resim.OnlyRewindIsNotBlockingIfLastStep"),   { TEXT("0"), TEXT("1"),  TEXT("0"), TEXT("0"), TEXT("0"), TEXT("0") },  false },
		{ TEXT("p.Resim.ResimulateOnSpecifiedStep"),           { TEXT("1"), TEXT("-1"), TEXT("1"), TEXT("1"), TEXT("1"), TEXT("1") },  false },
		{ TEXT("p.Resim.GuardFromPerformanceCollapse"),        { TEXT("1"), TEXT("0"),  TEXT("1"), TEXT("1"), TEXT("1"), TEXT("1") },  false },
		{ TEXT("VerseInput.RaiseInputsOnServerFrame"),         { TEXT("1"), TEXT("1"),  TEXT("1"), TEXT("1"), TEXT("1"), TEXT("1") },  true },
		/** verse.input.simproxy.Forward follows cadence.Enable and cadence.Input.ScheduleForwardedInput in CadenceSceneGraph. */
	};

	/**
	 * Tiers set at SetByTemp under their own tag: above ini, hotfix and SetByCode values (CadenceSceneGraph's Verse-side CVar sync included),
	 * below the console, so a console command still overrides a single CVar. The tag lets tier 0 remove the tier's entries and nothing else.
	 */
	static constexpr EConsoleVariableFlags HasDynamicsTierSetBy = ECVF_SetByTemp;
	static const FName HasDynamicsTierTag(TEXT("cadence.Test.HasDynamicsTier"));

	static bool bHasDynamicsTierApplied = false;

	static void RestoreHasDynamicsTier()
	{
		if (!bHasDynamicsTierApplied)
		{
			return;
		}

		FString Restored;
		for (const FHasDynamicsTierCVar& Entry : HasDynamicsTierCVars)
		{
			if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Entry.Name))
			{
				CVar->Unset(HasDynamicsTierSetBy, HasDynamicsTierTag);
				Restored += FString::Printf(TEXT(" %s=%s"), Entry.Name, *CVar->GetString());
			}
		}
		bHasDynamicsTierApplied = false;

		UE_CADENCE_LOG(Log, "cadence.Test.HasDynamicsTier 0 restored:%ls", *Restored);
	}

	static void ApplyHasDynamicsTier(int32 Tier)
	{
		if (Tier == 0)
		{
			RestoreHasDynamicsTier();
			return;
		}

		if (Tier < 1 || Tier > NumHasDynamicsTiers)
		{
			UE_CADENCE_LOG(Warning, "cadence.Test.HasDynamicsTier %d does not exist; the tiers are 1 to %d, 0 restores what a tier set.", Tier, NumHasDynamicsTiers);
			return;
		}

		FString Applied;
		for (const FHasDynamicsTierCVar& Entry : HasDynamicsTierCVars)
		{
			IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Entry.Name);
			if (CVar == nullptr)
			{
				if (!Entry.bOptional)
				{
					UE_CADENCE_LOG(Warning, "cadence.Test.HasDynamicsTier %d: %ls does not exist in this build and was not set.", Tier, Entry.Name);
				}
				continue;
			}

			CVar->Set(Entry.Values[Tier - 1], HasDynamicsTierSetBy, HasDynamicsTierTag);
			Applied += FString::Printf(TEXT(" %s=%s"), Entry.Name, *CVar->GetString());
		}
		bHasDynamicsTierApplied = true;

		UE_CADENCE_LOG(Log, "cadence.Test.HasDynamicsTier %d applied:%ls", Tier, *Applied);
	}

	static int32 GCadenceTestHasDynamicsTier = 0;
	static FAutoConsoleVariableRef CVarCadenceTestHasDynamicsTier(
		TEXT("cadence.Test.HasDynamicsTier"),
		GCadenceTestHasDynamicsTier,
		TEXT("Sets every CVar of one networked physics test setup, for comparing <predicts> has_dynamics calls across setups.\n")
		TEXT("Set the same tier on the server and every client. 0 = remove what a tier set, back to each CVar's value without the tier. A console command still overrides one CVar of a tier.\n")
		TEXT("1 = stock async interpolated physics, Cadence off.\n")
		TEXT("2 = blocking async physics pacing (p.AsyncPhysicsBlockMode 1, one-step interpolation look-behind), Cadence off.\n")
		TEXT("3 = Cadence fixed tick with FixedSync physics, no Cadence input, stock physics resim from recorded push data.\n")
		TEXT("4 = tier 3 plus frame-stamped Cadence input (needs UCadencePlayerInput).\n")
		TEXT("5 = tier 4 plus the game-thread rewind and replay of tracked objects and <predicts> vars, interleaved with the physics resim.\n")
		TEXT("6 = UEFN's async physics pacing (p.AsyncPhysicsBlockMode 2: the game thread never waits, steps past p.MaxPhysicsStepsPerGameTick are dropped) plus Cadence's variable frame: per-frame prediction of tracked objects and <predicts> vars, stamped with the physics frame,\n")
		TEXT("    replayed with the recorded dts and the local input (needs UCadencePlayerInput); physics resimulates on its own. Cadence input carries every\n")
		TEXT("    player's input by physics step to the server and to every client, so <predicts> handlers on a player's input_events predict sim proxies, with held input decaying in a resim."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			ApplyHasDynamicsTier(Variable->GetInt());
		}),
		ECVF_Default);

	/** A tier set from an ini can be applied before the CVars it sets exist, so apply it again once the engine is up. */
	static FDelayedAutoRegisterHelper ApplyHasDynamicsTierAfterEngineInit(EDelayedRegisterRunPhase::EndOfEngineInit, []()
	{
		ApplyHasDynamicsTier(GCadenceTestHasDynamicsTier);
	});
}

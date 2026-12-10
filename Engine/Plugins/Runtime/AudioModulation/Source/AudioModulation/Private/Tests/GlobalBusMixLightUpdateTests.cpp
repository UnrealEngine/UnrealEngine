// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "AudioDeviceManager.h"
#include "AudioModulation.h"
#include "AudioModulationLogging.h"
#include "AudioModulationStatics.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "SoundControlBus.h"
#include "SoundControlBusMix.h"
#include "SoundModulationParameter.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

namespace AudioModulation::Tests::GlobalBusMixLightUpdate
{
	static const TCHAR* KillswitchCVarName = TEXT("au.Perf.LightGlobalBusMixUpdate");

	// Restores the killswitch cvar to its previous value when the test leaves scope.
	// Sets at the cvar's current priority so the priority it already had is not raised, and
	// so a value set from the console earlier still takes effect. IsValid() confirms the value took.
	class FScopedKillswitch
	{
	public:
		explicit FScopedKillswitch(int32 InValue)
			: CVar(IConsoleManager::Get().FindConsoleVariable(KillswitchCVarName))
		{
			if (CVar)
			{
				PreviousValue = CVar->GetInt();
				CVar->SetWithCurrentPriority(InValue);
				bApplied = CVar->GetInt() == InValue;
			}
		}

		~FScopedKillswitch()
		{
			if (CVar)
			{
				CVar->SetWithCurrentPriority(PreviousValue);
			}
		}

		bool IsValid() const { return CVar != nullptr && bApplied; }

	private:
		IConsoleVariable* CVar = nullptr;
		int32 PreviousValue = 1;
		bool bApplied = false;
	};

	struct FStep
	{
		float Value;
		float FadeTime;
		double ElapsedAfter;
		// When not negative, set this duration on the mix's render-side proxy before the step, without updating the
		// mix object (what UAudioModulationStatics::UpdateMix does). The proxy then has a timer the object does not know about.
		double ProxyDuration = -1.0;
	};

	// Drives a global bus mix through the steps and records the bus value after each one.
	// Returns false if the modulation system could not be set up.
	static bool RunScenario(UWorld* InWorld, const TArray<FStep>& InSteps, TArray<float>& OutValues)
	{
		FAudioModulationManager* ModSystem = UAudioModulationStatics::GetModulation(InWorld);
		if (!ModSystem)
		{
			return false;
		}

		USoundModulationParameterVolume* Param = NewObject<USoundModulationParameterVolume>(GetTransientPackage(), NAME_None, RF_Transient);
		USoundControlBus* Bus = NewObject<USoundControlBus>(GetTransientPackage(), NAME_None, RF_Transient);
		if (!Param || !Bus)
		{
			return false;
		}
		Bus->Parameter = Param;

		for (const FStep& Step : InSteps)
		{
			if (Step.ProxyDuration >= 0.0)
			{
				// The global mix object is internal to the system, so find it by the bus it drives.
				USoundControlBusMix* GlobalMix = nullptr;
				for (TObjectIterator<USoundControlBusMix> It; It; ++It)
				{
					if (It->MixStages.Num() == 1 && It->MixStages[0].Bus == Bus)
					{
						GlobalMix = *It;
						break;
					}
				}
				if (!GlobalMix)
				{
					return false;
				}

				const TArray<FSoundControlBusMixStage> Stages = GlobalMix->MixStages;
				ModSystem->UpdateMix(Stages, *GlobalMix, false /* bInUpdateObject */, 0.0f, Step.ProxyDuration, false);
				ModSystem->ProcessModulators(0.0);
			}

			UAudioModulationStatics::SetGlobalBusMixValue(InWorld, Bus, Step.Value, Step.FadeTime);
			// Advance in updates of at most one second so a timer that expires part way through also gets the updates after it.
			for (double Remaining = Step.ElapsedAfter; Remaining > 0.0; Remaining -= 1.0)
			{
				ModSystem->ProcessModulators(FMath::Min(Remaining, 1.0));
			}
			OutValues.Add(UAudioModulationStatics::GetModulatorValue(InWorld, Bus));
		}

		UAudioModulationStatics::ClearGlobalBusMixValue(InWorld, Bus, 0.0f);
		ModSystem->ProcessModulators(0.0);
		ModSystem->ProcessModulators(0.0);
		return true;
	}

	// A unique, offline device: the tests advance modulation from the game thread, which must not overlap a realtime
	// render callback, and must not advance mixes on a device that other worlds share.
	static UWorld* CreateTestWorld(FPreviewScene& PreviewScene)
	{
		UWorld* TestWorld = PreviewScene.GetWorld();
		if (!TestWorld)
		{
			return nullptr;
		}

		FAudioDeviceParams Params = FAudioDeviceManager::Get()->GetDefaultParamsForNewWorld();
		Params.AssociatedWorld = TestWorld;
		Params.Scope = EAudioDeviceScope::Unique;
		Params.RenderMode = Audio::EDeviceRenderMode::NonRealtime;
		FAudioDeviceHandle Handle = FAudioDeviceManager::Get()->RequestAudioDevice(Params);
		TestWorld->SetAudioDevice(Handle);

		return UAudioModulationStatics::GetModulation(TestWorld) ? TestWorld : nullptr;
	}

	// Runs the steps with the light update enabled and disabled and checks the bus values match at every step and
	// that both settle on the last target.
	static bool CompareLightAndFullUpdate(FAutomationTestBase& InTest, const TArray<FStep>& InSteps)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().AllowAudioPlayback(true));
		UWorld* TestWorld = CreateTestWorld(PreviewScene);
		if (!InTest.TestNotNull(TEXT("Test world with modulation system"), TestWorld))
		{
			return false;
		}

		TArray<float> LightValues;
		TArray<float> FullValues;
		{
			FScopedKillswitch Killswitch(1);
			if (!InTest.TestTrue(TEXT("Killswitch cvar exists and was set to 1"), Killswitch.IsValid())
				|| !InTest.TestTrue(TEXT("Scenario with light update enabled"), RunScenario(TestWorld, InSteps, LightValues)))
			{
				return false;
			}
		}
		{
			FScopedKillswitch Killswitch(0);
			if (!InTest.TestTrue(TEXT("Killswitch cvar was set to 0"), Killswitch.IsValid())
				|| !InTest.TestTrue(TEXT("Scenario with light update disabled"), RunScenario(TestWorld, InSteps, FullValues)))
			{
				return false;
			}
		}

		if (!InTest.TestEqual(TEXT("Recorded value count (light)"), LightValues.Num(), InSteps.Num())
			|| !InTest.TestEqual(TEXT("Recorded value count (full)"), FullValues.Num(), InSteps.Num()))
		{
			return false;
		}

		for (int32 Index = 0; Index < InSteps.Num(); ++Index)
		{
			InTest.TestNearlyEqual(*FString::Printf(TEXT("Step %d: light path matches full path"), Index), LightValues[Index], FullValues[Index], UE_KINDA_SMALL_NUMBER);
		}

		// After a long settle the bus must sit on the last target, whichever path produced it.
		InTest.TestNearlyEqual(TEXT("Light path settles on last target"), LightValues.Last(), InSteps.Last().Value, UE_KINDA_SMALL_NUMBER);
		InTest.TestNearlyEqual(TEXT("Full path settles on last target"), FullValues.Last(), InSteps.Last().Value, UE_KINDA_SMALL_NUMBER);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGlobalBusMixLightUpdateEquivalenceTest,
		"System.Engine.AudioModulation.GlobalBusMix.LightUpdateMatchesFullUpdate",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FGlobalBusMixLightUpdateEquivalenceTest::RunTest(const FString& Parameters)
	{
		// The first step creates the global mix, so every later step is an update on an active global mix.
		// Covers an instant update, timed fades (updated mid-fade), and the negative fade time that takes the full path.
		const TArray<FStep> Steps =
		{
			{ 0.25f, 0.0f, 1.0 },
			{ 0.75f, 0.0f, 1.0 },
			{ 0.40f, 2.0f, 0.5 },
			{ 0.90f, 2.0f, 0.5 },
			{ 0.10f, 1.0f, 0.25 },
			{ 0.60f, -1.0f, 1.0 },
			{ 0.30f, 0.0f, 10.0 },
		};

		return CompareLightAndFullUpdate(*this, Steps);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGlobalBusMixLightUpdateProxyTimerTest,
		"System.Engine.AudioModulation.GlobalBusMix.LightUpdateDropsProxyTimer",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FGlobalBusMixLightUpdateProxyTimerTest::RunTest(const FString& Parameters)
	{
		// A timer is put on the proxy behind the object's back (as UAudioModulationStatics::UpdateMix does), then the global
		// value is set again. The full path replaces the proxy with one that has no timer, so the mix must still be
		// active, holding the new value, after the old timer would have expired.
		const TArray<FStep> Steps =
		{
			{ 0.70f, 0.0f, 1.0 },
			{ 0.30f, 0.0f, 10.0, 5.0 },
		};

		return CompareLightAndFullUpdate(*this, Steps);
	}
}

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS

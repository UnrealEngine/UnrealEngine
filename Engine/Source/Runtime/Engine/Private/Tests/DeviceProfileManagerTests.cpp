// Copyright Epic Games, Inc. All Rights Reserved.

#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigUtilities.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

// These tests verify that the optimized device-profile apply modes (dp.CVarApplyMode 1 and 2) leave the console
// in the same final state as the legacy mode 0 - both when a profile is first applied and when a later dynamic
// config change (as produced by a GameFeaturePlugin activation) touches the active profile's sections. They exist
// to give us confidence to make mode 2 the only path; the cross-mode comparison is expected to be retired with
// modes 0 and 1.

namespace
{
	// Test-only config sections we inject into the in-memory DeviceProfiles branch. Applying the active profile does
	// not force a config reload (FConfigContext skips reload when the branch already exists and bForceReload is
	// false), so these runtime edits are visible to the manager's gather/apply path.
	const FString TestProfileName = TEXT("DPTest_Base");
	const FString TestProfileSection = TEXT("DPTest_Base DeviceProfile");
	const FString TestFragmentSection = TEXT("DPTest_Frag DeviceProfileFragment");
	const FString TestFragmentASection = TEXT("DPTest_FragA DeviceProfileFragment");
	const FString TestFragmentBSection = TEXT("DPTest_FragB DeviceProfileFragment");
	const FString TestProfileAName = TEXT("DPTest_A");
	const FString TestProfileBName = TEXT("DPTest_B");
	const FString TestProfileASection = TEXT("DPTest_A DeviceProfile");
	const FString TestProfileBSection = TEXT("DPTest_B DeviceProfile");

	// The scalability group the fixture drives, and the section its level expands from. Level 2 avoids the top-level
	// "@Cine" section so a plain "@2" section is read on desktop platforms.
	const TCHAR* TestScalabilitySection = TEXT("TextureQuality@2");

	// Dedicated cvars owned by the test so applied values and priorities are deterministic and independent of any
	// real project cvar. These self-register at module load in test builds.
	TAutoConsoleVariable<int32> CVarDPTestPlain(TEXT("r.DPTest.Plain"), -1, TEXT("Test cvar for DeviceProfile apply-mode tests."), ECVF_Default);
	TAutoConsoleVariable<int32> CVarDPTestFrag(TEXT("r.DPTest.Frag"), -1, TEXT("Test cvar for DeviceProfile fragment apply-mode tests."), ECVF_Default);
	TAutoConsoleVariable<int32> CVarDPTestShared(TEXT("r.DPTest.Shared"), -1, TEXT("Test cvar set by both a profile and its fragment to check apply order."), ECVF_Default);
	TAutoConsoleVariable<int32> CVarDPTestA(TEXT("r.DPTest.A"), -1, TEXT("Test cvar set only by profile A, to check cleanup when switching active profiles."), ECVF_Default);

	// cvar key -> (string value, ECVF_SetBy* priority)
	using FCVarSnapshot = TMap<FString, TPair<FString, uint32>>;

	// Rewrites the fixture profile's CVars array. Shared by setup and the dynamic-update step so both go through the
	// same in-memory edit.
	void WriteTestProfileCVars(const FString& PlainCVarEntry)
	{
		FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
		check(DeviceProfilesConfig != nullptr);

		const TArray<FString> ProfileCVars = { PlainCVarEntry, TEXT("sg.TextureQuality=2") };
		DeviceProfilesConfig->SetArray(*TestProfileSection, TEXT("CVars"), ProfileCVars);
	}

	// Injects the fixture device profile + fragment on construction and removes them on destruction.
	struct FScopedTestDeviceProfileConfig
	{
		FScopedTestDeviceProfileConfig()
		{
			FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
			check(DeviceProfilesConfig != nullptr);

			WriteTestProfileCVars(TEXT("r.DPTest.Plain=7"));

			const TArray<FString> FragmentIncludes = { TEXT("DPTest_Frag") };
			DeviceProfilesConfig->SetArray(*TestProfileSection, TEXT("FragmentIncludes"), FragmentIncludes);

			const TArray<FString> FragmentCVars = { TEXT("r.DPTest.Frag=3") };
			DeviceProfilesConfig->SetArray(*TestFragmentSection, TEXT("CVars"), FragmentCVars);
		}

		~FScopedTestDeviceProfileConfig()
		{
			GConfig->EmptySection(*TestProfileSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestFragmentSection, GDeviceProfilesIni);
		}
	};

	// Fixture for the fragment-addition case: the profile starts with NO FragmentIncludes, and both the profile and
	// the (not-yet-included) fragment set r.DPTest.Shared so apply order can be checked once the fragment is added.
	struct FScopedTestAdditionConfig
	{
		FScopedTestAdditionConfig()
		{
			FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
			check(DeviceProfilesConfig != nullptr);

			DeviceProfilesConfig->SetArray(*TestProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=7"), TEXT("r.DPTest.Shared=10") });
			DeviceProfilesConfig->SetArray(*TestFragmentSection, TEXT("CVars"), { TEXT("r.DPTest.Frag=3"), TEXT("r.DPTest.Shared=20") });
			// deliberately no FragmentIncludes - the test adds it dynamically
		}

		~FScopedTestAdditionConfig()
		{
			GConfig->EmptySection(*TestProfileSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestFragmentSection, GDeviceProfilesIni);
		}
	};

	// Fixture for the fragment-reorder case: the profile includes two fragments that both set r.DPTest.Shared, so
	// whichever applies later (nearer the profile) wins. The test then reorders the include list without changing
	// either fragment's own section.
	struct FScopedTestReorderConfig
	{
		FScopedTestReorderConfig()
		{
			FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
			check(DeviceProfilesConfig != nullptr);

			DeviceProfilesConfig->SetArray(*TestProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=7") });
			DeviceProfilesConfig->SetArray(*TestProfileSection, TEXT("FragmentIncludes"), { TEXT("DPTest_FragA"), TEXT("DPTest_FragB") });
			DeviceProfilesConfig->SetArray(*TestFragmentASection, TEXT("CVars"), { TEXT("r.DPTest.Shared=100") });
			DeviceProfilesConfig->SetArray(*TestFragmentBSection, TEXT("CVars"), { TEXT("r.DPTest.Shared=200") });
		}

		~FScopedTestReorderConfig()
		{
			GConfig->EmptySection(*TestProfileSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestFragmentASection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestFragmentBSection, GDeviceProfilesIni);
		}
	};

	// Fixture for the profile-switch case: two whole profiles. A sets an exclusive cvar plus a shared one; B sets
	// only the shared one, so switching the active profile A -> B must clean up A's exclusive cvar.
	struct FScopedTestSwitchConfig
	{
		FScopedTestSwitchConfig()
		{
			FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
			check(DeviceProfilesConfig != nullptr);

			DeviceProfilesConfig->SetArray(*TestProfileASection, TEXT("CVars"), { TEXT("r.DPTest.A=1"), TEXT("r.DPTest.Shared=10") });
			DeviceProfilesConfig->SetArray(*TestProfileBSection, TEXT("CVars"), { TEXT("r.DPTest.Shared=20") });
		}

		~FScopedTestSwitchConfig()
		{
			GConfig->EmptySection(*TestProfileASection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestProfileBSection, GDeviceProfilesIni);
		}
	};

	// Fixture for the plugin-mount-across-switch case: profiles A and B as above, plus a fragment that stands in for
	// plugin-mounted content. A starts without the fragment; the test adds/removes it dynamically.
	struct FScopedTestSwitchDynamicConfig
	{
		FScopedTestSwitchDynamicConfig()
		{
			FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
			check(DeviceProfilesConfig != nullptr);

			DeviceProfilesConfig->SetArray(*TestProfileASection, TEXT("CVars"), { TEXT("r.DPTest.A=1"), TEXT("r.DPTest.Shared=10") });
			DeviceProfilesConfig->SetArray(*TestProfileBSection, TEXT("CVars"), { TEXT("r.DPTest.Shared=20") });
			DeviceProfilesConfig->SetArray(*TestFragmentSection, TEXT("CVars"), { TEXT("r.DPTest.Frag=3") });
		}

		~FScopedTestSwitchDynamicConfig()
		{
			GConfig->EmptySection(*TestProfileASection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestProfileBSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestFragmentSection, GDeviceProfilesIni);
		}
	};

	// Forces a specific dp.CVarApplyMode for its lifetime, restoring the cvar/commandline default afterwards.
	struct FScopedCVarApplyMode
	{
		explicit FScopedCVarApplyMode(int32 Mode)
		{
			UDeviceProfileManager::SetCVarApplyModeForTesting(Mode);
		}

		~FScopedCVarApplyMode()
		{
			UDeviceProfileManager::SetCVarApplyModeForTesting(TOptional<int32>());
		}
	};

	// Builds the set of cvars to compare: the profile/fragment cvars, the scalability group cvar, and every
	// underlying member the group expands to (read from the live scalability config so we do not hardcode them).
	TArray<FString> GatherComparisonKeys()
	{
		TArray<FString> Keys = { TEXT("r.DPTest.Plain"), TEXT("r.DPTest.Frag"), TEXT("sg.TextureQuality") };

		if (const FConfigSection* ScalabilitySection = GConfig->GetSection(TestScalabilitySection, false, GScalabilityIni))
		{
			for (const TPair<FName, FConfigValue>& Pair : *ScalabilitySection)
			{
				Keys.AddUnique(Pair.Key.ToString());
			}
		}

		return Keys;
	}

	FCVarSnapshot SnapshotCVars(const TArray<FString>& Keys)
	{
		FCVarSnapshot Snapshot;
		IConsoleManager& ConsoleManager = IConsoleManager::Get();
		for (const FString& Key : Keys)
		{
			if (IConsoleVariable* CVar = ConsoleManager.FindConsoleVariable(*Key, false))
			{
				const uint32 SetBy = static_cast<uint32>(CVar->GetFlags()) & static_cast<uint32>(ECVF_SetByMask);
				Snapshot.Add(Key, TPair<FString, uint32>(CVar->GetString(), SetBy));
			}
		}
		return Snapshot;
	}

	void ApplyProfileByName(const FString& ProfileName)
	{
		UDeviceProfileManager& DeviceProfileManager = UDeviceProfileManager::Get();
		UDeviceProfile* Profile = DeviceProfileManager.FindProfile(ProfileName, true);
		DeviceProfileManager.SetOverrideDeviceProfile(Profile);
	}

	void ApplyTestProfile()
	{
		ApplyProfileByName(TestProfileName);
	}

	FString GetCVarStringValue(const TCHAR* Key)
	{
		const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Key, false);
		return CVar != nullptr ? CVar->GetString() : FString(TEXT("<missing>"));
	}

	// Asserts Baseline (mode 0) and Other reach an identical final cvar state: same set of cvars, each with the same
	// value and SetBy priority. The check is symmetric on purpose - a subset check would miss an extra/orphaned cvar
	// that mode 1/2 sets but legacy mode 0 does not, which is exactly the divergence these tests must catch before
	// mode 2 becomes the only path.
	void CompareSnapshots(FAutomationTestBase& Test, const FCVarSnapshot& Baseline, const FCVarSnapshot& Other, const TCHAR* Label)
	{
		for (const TPair<FString, TPair<FString, uint32>>& Entry : Baseline)
		{
			const TPair<FString, uint32>* OtherValue = Other.Find(Entry.Key);
			if (OtherValue == nullptr)
			{
				Test.AddError(FString::Printf(TEXT("[%s] cvar %s was set by mode 0 but is absent"), Label, *Entry.Key));
				continue;
			}

			Test.TestEqual(*FString::Printf(TEXT("[%s] %s value"), Label, *Entry.Key), OtherValue->Key, Entry.Value.Key);
			Test.TestEqual(*FString::Printf(TEXT("[%s] %s SetBy priority"), Label, *Entry.Key), OtherValue->Value, Entry.Value.Value);
		}

		// Reverse direction: any cvar present in Other but not in mode 0's baseline is an orphan the subset check
		// above would silently accept.
		for (const TPair<FString, TPair<FString, uint32>>& Entry : Other)
		{
			if (!Baseline.Contains(Entry.Key))
			{
				Test.AddError(FString::Printf(TEXT("[%s] cvar %s was set but mode 0 did not set it"), Label, *Entry.Key));
			}
		}
	}
}

/**
 * Applies a device profile (plain cvar + fragment cvar + scalability group) under apply modes 0, 1 and 2 and
 * verifies modes 1 and 2 reach the same final cvar values and priorities as legacy mode 0.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeInitialApplyTest, "System.Engine.DeviceProfiles.CVarApplyMode.InitialApply",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeInitialApplyTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	FScopedTestDeviceProfileConfig ConfigScope;
	const TArray<FString> Keys = GatherComparisonKeys();

	FCVarSnapshot ModeSnapshots[3];
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyTestProfile();
		ModeSnapshots[Mode] = SnapshotCVars(Keys);
		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	}

	// The legacy mode 0 result is the reference the optimized modes must match.
	CompareSnapshots(*this, ModeSnapshots[0], ModeSnapshots[1], TEXT("Mode1 vs Mode0"));
	CompareSnapshots(*this, ModeSnapshots[0], ModeSnapshots[2], TEXT("Mode2 vs Mode0"));

	// Confirm the reference itself applied as authored, so an all-modes-agree-but-all-wrong result cannot pass.
	if (const TPair<FString, uint32>* PlainCVar = ModeSnapshots[0].Find(TEXT("r.DPTest.Plain")))
	{
		TestEqual(TEXT("r.DPTest.Plain value"), PlainCVar->Key, FString(TEXT("7")));
		TestEqual(TEXT("r.DPTest.Plain set by DeviceProfile"), PlainCVar->Value, static_cast<uint32>(ECVF_SetByDeviceProfile));
	}
	else
	{
		AddError(TEXT("r.DPTest.Plain was not set by the profile"));
	}

	if (const TPair<FString, uint32>* FragmentCVar = ModeSnapshots[0].Find(TEXT("r.DPTest.Frag")))
	{
		TestEqual(TEXT("r.DPTest.Frag value"), FragmentCVar->Key, FString(TEXT("3")));
		TestEqual(TEXT("r.DPTest.Frag set by DeviceProfile"), FragmentCVar->Value, static_cast<uint32>(ECVF_SetByDeviceProfile));
	}
	else
	{
		AddError(TEXT("r.DPTest.Frag was not set by the fragment"));
	}

	if (const TPair<FString, uint32>* ScalabilityCVar = ModeSnapshots[0].Find(TEXT("sg.TextureQuality")))
	{
		TestEqual(TEXT("sg.TextureQuality value"), ScalabilityCVar->Key, FString(TEXT("2")));
		TestEqual(TEXT("sg.TextureQuality set by Scalability"), ScalabilityCVar->Value, static_cast<uint32>(ECVF_SetByScalability));
	}
	else
	{
		AddError(TEXT("sg.TextureQuality was not set by the profile"));
	}

	return true;
}

/**
 * With the profile active, simulates a GameFeaturePlugin-style dynamic config change to the profile's section
 * (via PerformDynamicConfig, which drives UpdateCVarsAfterDynamicConfig) and verifies modes 1 and 2 converge on
 * the same updated cvar state as legacy mode 0. This is the path where mode 1 (wipe-and-reset) and mode 2
 * (in-place update) diverge internally, so equal final state here is the property under test.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeDynamicConfigTest, "System.Engine.DeviceProfiles.CVarApplyMode.DynamicConfigUpdate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeDynamicConfigTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	FScopedTestDeviceProfileConfig ConfigScope;
	const TArray<FString> Keys = GatherComparisonKeys();

	FCVarSnapshot ModeSnapshots[3];
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyTestProfile();

		// Mimic a plugin activation loading a dynamic config layer that changes this profile's cvars.
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				WriteTestProfileCVars(TEXT("r.DPTest.Plain=42"));
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
			});

		ModeSnapshots[Mode] = SnapshotCVars(Keys);

		// Reset the section to its authored value so the next mode starts from a clean apply.
		WriteTestProfileCVars(TEXT("r.DPTest.Plain=7"));
		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	}

	CompareSnapshots(*this, ModeSnapshots[0], ModeSnapshots[1], TEXT("Mode1 vs Mode0"));
	CompareSnapshots(*this, ModeSnapshots[0], ModeSnapshots[2], TEXT("Mode2 vs Mode0"));

	// The dynamic change must have actually taken effect under every mode.
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		if (const TPair<FString, uint32>* PlainCVar = ModeSnapshots[Mode].Find(TEXT("r.DPTest.Plain")))
		{
			TestEqual(*FString::Printf(TEXT("[Mode%d] r.DPTest.Plain updated by dynamic config"), Mode), PlainCVar->Key, FString(TEXT("42")));
		}
		else
		{
			AddError(FString::Printf(TEXT("[Mode%d] r.DPTest.Plain missing after dynamic config"), Mode));
		}
	}

	return true;
}

/**
 * Guards fragment-departure cleanup. When a dynamic config change removes a fragment from the active profile's chain
 * - here by clearing the profile's FragmentIncludes - without modifying the fragment's own section, the fragment's
 * cvars must not be left applied under its tag. UpdateCVarsAfterDynamicConfig handles this by unsetting any DP/fragment
 * tag the console manager still holds that is no longer in the recomputed chain; legacy mode 0 gets it for free via its
 * full RestorePushedState-and-rebuild. All three apply modes must return the orphaned cvar to its default.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeFragmentRemovalTest, "System.Engine.DeviceProfiles.CVarApplyMode.FragmentRemovalCleanup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeFragmentRemovalTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		// Fresh sections each iteration - the config scope re-injects FragmentIncludes that the prior iteration cleared.
		FScopedTestDeviceProfileConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);

		ApplyTestProfile();

		// The fragment cvar must be applied before we test its removal, otherwise the case is meaningless.
		TestEqual(*FString::Printf(TEXT("[Mode%d] precondition: fragment cvar applied"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));

		// Drop the fragment from the profile's chain without touching the fragment's own section, then notify the DP
		// manager exactly as a plugin-driven config change would (profile section modified, fragment section not).
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->RemoveKey(*TestProfileSection, TEXT("FragmentIncludes"), GDeviceProfilesIni);
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
			});

		// The orphaned fragment cvar must return to its default under every apply mode.
		TestEqual(*FString::Printf(TEXT("[Mode%d] fragment cvar cleaned after leaving chain"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));

		// With the fix, the departed fragment tag is unset during reconcile and RestoreDefaultDeviceProfile tears
		// down the rest, so no manual per-tag cleanup is needed here.
		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	}

	return true;
}

/**
 * Guards fragment-addition. When a dynamic config change adds a fragment to the active profile's chain - here by
 * setting FragmentIncludes - without modifying the fragment's own section, the fragment's cvars must be applied, and
 * a cvar the fragment shares with the profile must still resolve in chain order (a FragmentIncludes fragment applies
 * before the profile, so the profile wins). All three apply modes must agree.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeFragmentAdditionTest, "System.Engine.DeviceProfiles.CVarApplyMode.FragmentAddition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeFragmentAdditionTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestAdditionConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);

		ApplyTestProfile();

		// Before the fragment is added: its cvar is unset and the profile owns the shared cvar.
		TestEqual(*FString::Printf(TEXT("[Mode%d] precondition: fragment cvar not yet applied"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] precondition: profile owns shared cvar"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("10")));

		// Add the fragment to the chain without touching the fragment's own section.
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("FragmentIncludes"), { TEXT("DPTest_Frag") });
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
			});

		// The added fragment's cvar must now be applied...
		TestEqual(*FString::Printf(TEXT("[Mode%d] added fragment cvar applied"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));
		// ...and the profile must still override the pre-fragment for the shared cvar (chain order preserved).
		TestEqual(*FString::Printf(TEXT("[Mode%d] profile overrides added pre-fragment (order preserved)"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("10")));

		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	}

	return true;
}

/**
 * Guards fragment ordering across a dynamic reorder. Two FragmentIncludes fragments both set r.DPTest.Shared; the
 * one later in the include list (nearer the profile) wins. A dynamic config change that only reorders the include
 * list - same membership, no fragment content change - must flip the winner. This is the case the stored ordered
 * chain catches that a set-based reconcile could not. All three apply modes must agree.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeFragmentReorderTest, "System.Engine.DeviceProfiles.CVarApplyMode.FragmentReorder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeFragmentReorderTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestReorderConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);

		ApplyTestProfile();

		// Include order [FragA, FragB]: FragB applies later, so it wins the shared cvar.
		TestEqual(*FString::Printf(TEXT("[Mode%d] initial order: later fragment wins"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("200")));

		// Reorder the include list to [FragB, FragA] without touching either fragment's own section.
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("FragmentIncludes"), { TEXT("DPTest_FragB"), TEXT("DPTest_FragA") });
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
			});

		// Now FragA applies later, so it wins.
		TestEqual(*FString::Printf(TEXT("[Mode%d] after reorder: new later fragment wins"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("100")));

		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	}

	return true;
}

/**
 * Guards switching the active device profile. Profile A sets an exclusive cvar (r.DPTest.A) plus a shared one; B
 * sets only the shared one. Overriding A then B must apply B's value and clean up A's exclusive cvar (the whole-DP
 * analogue of fragment removal), and RestoreDefaultDeviceProfile must return everything to its default. All three
 * apply modes must agree.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeSwitchProfileTest, "System.Engine.DeviceProfiles.CVarApplyMode.SwitchActiveProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeSwitchProfileTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestSwitchConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);

		// Apply profile A.
		ApplyProfileByName(TestProfileAName);
		TestEqual(*FString::Printf(TEXT("[Mode%d] A applied: exclusive cvar"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] A applied: shared cvar"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("10")));

		// Switch the active profile to B, which does not set r.DPTest.A.
		ApplyProfileByName(TestProfileBName);
		TestEqual(*FString::Printf(TEXT("[Mode%d] switched to B: shared cvar updated"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("20")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] switched to B: A's exclusive cvar cleaned"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("-1")));

		// Restore to the base device profile.
		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] restored: exclusive cvar back to default"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] restored: shared cvar back to default"), Mode),
			GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));
	}

	return true;
}

/**
 * Guards a plugin-style dynamic change interleaved with a profile switch: apply A, dynamically add a fragment to A's
 * chain (as mounting a plugin would), switch the active profile to B, then dynamically revert A's section (as
 * unmounting would, now that A is no longer active). The switch must tear down everything A applied - including the
 * plugin-added fragment - and a dynamic change to a section the now-active profile B does not reference must have no
 * effect. All three apply modes must agree.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModePluginMountSwitchTest, "System.Engine.DeviceProfiles.CVarApplyMode.PluginMountSwitchUnmount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModePluginMountSwitchTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestSwitchDynamicConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);

		// 1) Apply profile A (no fragment yet).
		ApplyProfileByName(TestProfileAName);
		TestEqual(*FString::Printf(TEXT("[Mode%d] A applied: exclusive cvar"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] A applied: shared cvar"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("10")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] A applied: fragment not yet included"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));

		// 2) Mount plugin: dynamically add a fragment to A's chain.
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestPluginLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileASection, TEXT("FragmentIncludes"), { TEXT("DPTest_Frag") });
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileASection);
			});
		TestEqual(*FString::Printf(TEXT("[Mode%d] plugin mounted: fragment cvar applied to A"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] plugin mounted: A's exclusive cvar intact"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("1")));

		// 3) Switch to B: must tear down A and the plugin-added fragment.
		ApplyProfileByName(TestProfileBName);
		TestEqual(*FString::Printf(TEXT("[Mode%d] switched to B: shared cvar updated"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("20")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] switched to B: A's exclusive cvar cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] switched to B: plugin fragment torn down"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));

		// 4) Unmount plugin: revert A's section while B is active - B does not reference it, so nothing should change.
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestPluginLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->RemoveKey(*TestProfileASection, TEXT("FragmentIncludes"), GDeviceProfilesIni);
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileASection);
			});
		TestEqual(*FString::Printf(TEXT("[Mode%d] plugin unmounted (B active): shared cvar unchanged"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("20")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] plugin unmounted (B active): fragment stays cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] plugin unmounted (B active): A cvar stays cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("-1")));

		// 5) Restore to the base device profile.
		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] restored: exclusive cvar default"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] restored: shared cvar default"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] restored: fragment cvar default"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));
	}

	return true;
}

/**
 * Verifies dp.CVarApplyMode can be changed at runtime (as a hotfix fallback would) without corrupting the applied
 * device-profile cvar state. Applies a profile under the default mode, flips the mode to 0 and back via the real
 * cvar, checking the profile's cvar stays correctly applied across each transition, and that a final restore returns
 * it to default - which would fail if a transition had orphaned the other mode's bookkeeping. Uses the real cvar
 * (not the test seam) so the safe-transition handler is exercised.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeRuntimeTransitionTest, "System.Engine.DeviceProfiles.CVarApplyMode.RuntimeModeTransition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeRuntimeTransitionTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	IConsoleVariable* ApplyModeCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("dp.CVarApplyMode"));
	if (ApplyModeCVar == nullptr)
	{
		AddError(TEXT("dp.CVarApplyMode console variable not found"));
		return false;
	}
	const FString OriginalMode = ApplyModeCVar->GetString();

	FScopedTestDeviceProfileConfig ConfigScope;

	// Start from mode 2, apply the profile, then flip the mode via the cvar as a hotfix would.
	ApplyModeCVar->Set(TEXT("2"), ECVF_SetByHotfix);
	ApplyTestProfile();
	TestEqual(TEXT("mode 2: plain cvar applied"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));

	ApplyModeCVar->Set(TEXT("0"), ECVF_SetByHotfix);
	TestEqual(TEXT("after 2->0 transition: plain cvar still applied once"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));

	ApplyModeCVar->Set(TEXT("2"), ECVF_SetByHotfix);
	TestEqual(TEXT("after 0->2 transition: plain cvar still applied once"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));

	// A clean restore proves neither transition orphaned the other mode's bookkeeping (a leak would leave it non-default).
	UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	TestEqual(TEXT("after restore: plain cvar cleaned"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("-1")));

	// Leave the mode as the test found it.
	ApplyModeCVar->Set(*OriginalMode, ECVF_SetByHotfix);

	return true;
}

#if ALLOW_OTHER_PLATFORM_CONFIG

namespace
{
	// Previewable so StompPlatformCVars will set it; owned by these tests so no project config touches it.
	TAutoConsoleVariable<int32> CVarDPTestPreviewGFP(TEXT("r.DPTest.PreviewGFP"), -1, TEXT("Test cvar set through a simulated GameFeaturePlugin layer while a preview device profile is active."), ECVF_Preview);
	const FName PreviewTestModeTag(TEXT("DPTestPreviewMode"));
	const FName PreviewTestGFPTag(TEXT("DPTestPreviewGFP"));
	const FString PreviewTestGFPLayer(TEXT("DPTestPreviewGFPEngine.ini"));
}

/**
 * ClearAllPlatformCVars() with no platform is documented to wipe every cached platform/DP value; the dynamic-config
 * preview refresh relies on that. Loads the host platform's values, wipes, and checks they are gone and reloadable.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfilePreviewClearAllPlatformCVarsTest, "System.Engine.DeviceProfiles.Preview.ClearAllPlatformCVars",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfilePreviewClearAllPlatformCVarsTest::RunTest(const FString& Parameters)
{
	const FName PlatformName(FPlatformProperties::IniPlatformName());
	IConsoleVariable* CVar = CVarDPTestPreviewGFP.AsVariable();

	// GetPlatformValueVariable loads and caches every cvar for the platform key
	TSharedPtr<IConsoleVariable> PlatformValue = CVar->GetPlatformValueVariable(PlatformName);
	TestTrue(TEXT("platform value cached after GetPlatformValueVariable"), CVar->HasPlatformValueVariable(PlatformName));

	IConsoleManager::Get().ClearAllPlatformCVars();
	TestFalse(TEXT("platform value dropped by ClearAllPlatformCVars()"), CVar->HasPlatformValueVariable(PlatformName));

	PlatformValue = CVar->GetPlatformValueVariable(PlatformName);
	TestTrue(TEXT("platform value re-cached on next lookup"), CVar->HasPlatformValueVariable(PlatformName));

	return true;
}

/**
 * Regression for FORT-1113281 / FORT-1145145: a GameFeaturePlugin layer added to the previewed platform's Engine branch
 * after the preview was applied must show up in the live preview values, and must go away when the layer is removed.
 * The GFP is simulated with a string layer on the host platform's own other-platform config, which is exactly what
 * FConfigCacheIni::ForPlatform hands VisitPlatformCVarsForEmulation while previewing.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfilePreviewDynamicConfigRefreshTest, "System.Engine.DeviceProfiles.Preview.DynamicConfigRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfilePreviewDynamicConfigRefreshTest::RunTest(const FString& Parameters)
{
	const FName PlatformName(FPlatformProperties::IniPlatformName());
	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	IConsoleVariable* CVar = CVarDPTestPreviewGFP.AsVariable();

	// preview the host platform's own base profile; its DeviceType routes the preview through ForPlatform(host)
	UDeviceProfile* PreviewProfile = DPManager.FindProfile(PlatformName.ToString(), false);
	if (PreviewProfile == nullptr)
	{
		AddError(FString::Printf(TEXT("No device profile named %s to preview"), *PlatformName.ToString()));
		return false;
	}

	FConfigCacheIni* PlatformConfig = FConfigCacheIni::ForPlatform(PlatformName);
	FConfigBranch* EngineBranch = PlatformConfig ? PlatformConfig->FindBranch(FName(TEXT("Engine")), FString()) : nullptr;
	if (EngineBranch == nullptr)
	{
		AddError(TEXT("Could not find the Engine branch of the host platform's other-platform config"));
		return false;
	}

	ON_SCOPE_EXIT
	{
		UE::DynamicConfig::PerformDynamicConfig(PreviewTestGFPTag, [](FConfigModificationTracker* ChangeTracker)
		{
			FConfigCacheIni::RemoveTagFromAllBranches(PreviewTestGFPTag, ChangeTracker);
			IConsoleManager::Get().UnsetAllConsoleVariablesWithTag(PreviewTestGFPTag);
		});
		DPManager.RestorePreviewDeviceProfile(PreviewTestModeTag);
	};

	DPManager.SetPreviewDeviceProfile(PreviewProfile, PreviewTestModeTag);
	TestEqual(TEXT("cvar untouched by preview before the GFP layer exists"), CVar->GetInt(), -1);

	// GFP activation: only the other-platform branch changes, so nothing but the preview refresh can move the live cvar
	UE::DynamicConfig::PerformDynamicConfig(PreviewTestGFPTag, [EngineBranch](FConfigModificationTracker* ChangeTracker)
	{
		EngineBranch->AddDynamicLayerStringToHierarchy(PreviewTestGFPLayer, TEXT("[PluginCVars_HighPriority]\nr.DPTest.PreviewGFP=42\n"), PreviewTestGFPTag, DynamicLayerPriority::GameFeature, ChangeTracker);
	});
	TestEqual(TEXT("preview picked up the GFP value after activation"), CVar->GetInt(), 42);
	TestEqual(TEXT("GFP value applied at preview priority"), (uint32)(CVar->GetFlags() & ECVF_SetByMask), (uint32)ECVF_SetByPreview);

	// GFP deactivation, same calls FGameFeaturePluginState_Deactivating makes
	UE::DynamicConfig::PerformDynamicConfig(PreviewTestGFPTag, [](FConfigModificationTracker* ChangeTracker)
	{
		FConfigCacheIni::RemoveTagFromAllBranches(PreviewTestGFPTag, ChangeTracker);
		IConsoleManager::Get().UnsetAllConsoleVariablesWithTag(PreviewTestGFPTag);
	});
	TestEqual(TEXT("preview dropped the GFP value after deactivation"), CVar->GetInt(), -1);

	return true;
}

#endif // ALLOW_OTHER_PLATFORM_CONFIG

#endif // WITH_DEV_AUTOMATION_TESTS

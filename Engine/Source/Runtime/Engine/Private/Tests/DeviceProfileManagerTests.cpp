// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "DeviceProfiles/DeviceProfileMatching.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigUtilities.h"
#include "Misc/Guid.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Parse.h"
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
	TAutoConsoleVariable<int32> CVarDPTestScalabilityOnly(TEXT("r.DPTest.ScalabilityOnly"), -1, TEXT("Test cvar listed only in the fixture's scalability level, to check which group levels a profile chain applies."), ECVF_Scalability);
	TAutoConsoleVariable<int32> CVarDPTestScalabilityFinal(TEXT("r.DPTest.ScalabilityFinal"), -1, TEXT("Test marker identifying which scalability level was applied."), ECVF_Scalability);
	TAutoConsoleVariable<int32> CVarDPTestRevealedShadow(TEXT("r.DPTest.RevealedShadow"), -1, TEXT("Test cvar listed only in a shadow scalability level, to check that level was applied."), ECVF_Scalability);
	TAutoConsoleVariable<int32> CVarDPTestRevealedFoliage(TEXT("r.DPTest.RevealedFoliage"), -1, TEXT("Test cvar listed only in a foliage scalability level, to check that level was applied."), ECVF_Scalability);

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

	// Fixture for the fragment-selection cases: a matching rule appends a tagged, so initially disabled, fragment to
	// the profile; two more fragments stand in for a caller's explicit selection.
	const FName TestFragmentTag(TEXT("DPTestTag"));
	struct FScopedTestFragmentSelectionConfig
	{
		FScopedTestFragmentSelectionConfig()
		{
			FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
			check(DeviceProfilesConfig != nullptr);

			DeviceProfilesConfig->SetArray(*TestProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=7") });
			DeviceProfilesConfig->SetArray(*TestProfileSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestTagged\",AppendFragments=\"[DPTestTag]DPTest_Frag\")") });
			DeviceProfilesConfig->SetArray(*TestFragmentSection, TEXT("CVars"), { TEXT("r.DPTest.Frag=3") });
			DeviceProfilesConfig->SetArray(*TestFragmentASection, TEXT("CVars"), { TEXT("r.DPTest.A=1") });
			DeviceProfilesConfig->SetArray(*TestFragmentBSection, TEXT("CVars"), { TEXT("r.DPTest.Shared=30") });
		}

		~FScopedTestFragmentSelectionConfig()
		{
			GConfig->EmptySection(*TestProfileSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestFragmentSection, GDeviceProfilesIni);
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

	const FString TestParentProfileSection = TEXT("DPTest_Parent DeviceProfile");
	const FString TestChildProfileName = TEXT("DPTest_Child");
	const FString TestChildProfileSection = TEXT("DPTest_Child DeviceProfile");
	const FString TestNeutralProfileName = TEXT("DPTest_Neutral");
	const FString TestNeutralProfileSection = TEXT("DPTest_Neutral DeviceProfile");
	const FString TestGrandchildProfileName = TEXT("DPTest_Grandchild");
	const FString TestGrandchildProfileSection = TEXT("DPTest_Grandchild DeviceProfile");
	const TCHAR* TestOverriddenScalabilitySection = TEXT("TextureQuality@0");

	// Fixture for scalability groups set at two levels of a profile chain: the parent sets sg.TextureQuality=2 and the
	// child overrides it to 0. r.DPTest.ScalabilityOnly is listed only in the parent's level, so it reveals whether that
	// level was applied even though the child overrides it. The neutral profile sets no group, so switching to it from
	// the boot profile cannot reach the injected level before the chain under test is applied.
	struct FScopedTestScalabilityChainConfig
	{
		FScopedTestScalabilityChainConfig()
		{
			FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
			check(DeviceProfilesConfig != nullptr);

			DeviceProfilesConfig->SetArray(*TestParentProfileSection, TEXT("CVars"), { TEXT("sg.TextureQuality=2") });
			DeviceProfilesConfig->SetString(*TestChildProfileSection, TEXT("BaseProfileName"), TEXT("DPTest_Parent"));
			DeviceProfilesConfig->SetArray(*TestChildProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=7"), TEXT("sg.TextureQuality=0") });
			DeviceProfilesConfig->SetArray(*TestNeutralProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=1") });
			DeviceProfilesConfig->SetString(*TestGrandchildProfileSection, TEXT("BaseProfileName"), TEXT("DPTest_Child"));

			GConfig->SetString(TestScalabilitySection, TEXT("r.DPTest.ScalabilityOnly"), TEXT("2"), GScalabilityIni);
		}

		~FScopedTestScalabilityChainConfig()
		{
			GConfig->EmptySection(*TestParentProfileSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestChildProfileSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestNeutralProfileSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestGrandchildProfileSection, GDeviceProfilesIni);
			GConfig->RemoveKey(TestScalabilitySection, TEXT("r.DPTest.ScalabilityOnly"), GScalabilityIni);
			GConfig->RemoveKey(TestOverriddenScalabilitySection, TEXT("r.DPTest.ScalabilityOnly"), GScalabilityIni);

			// a mode guard leaving scope re-applies the boot profile, which can apply the injected level after the
			// test's own cleanup
			CVarDPTestScalabilityOnly.AsVariable()->Unset(ECVF_SetByScalability);
		}
	};

	// Fixture for parent/child precedence across dynamic config changes: the child sets r.DPTest.Shared, and the test
	// adds and removes the same cvar in the parent (directly and through a fragment) to check the child keeps winning.
	struct FScopedTestPrecedenceConfig
	{
		FScopedTestPrecedenceConfig()
		{
			FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
			check(DeviceProfilesConfig != nullptr);

			DeviceProfilesConfig->SetArray(*TestParentProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=7") });
			DeviceProfilesConfig->SetString(*TestChildProfileSection, TEXT("BaseProfileName"), TEXT("DPTest_Parent"));
			DeviceProfilesConfig->SetArray(*TestChildProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Shared=20") });
			DeviceProfilesConfig->SetArray(*TestNeutralProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=1") });
			DeviceProfilesConfig->SetArray(*TestFragmentSection, TEXT("CVars"), { TEXT("r.DPTest.Shared=30") });
		}

		~FScopedTestPrecedenceConfig()
		{
			GConfig->EmptySection(*TestParentProfileSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestChildProfileSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestNeutralProfileSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestFragmentSection, GDeviceProfilesIni);
		}
	};

	// A -DPApplyMode= commandline override locks the mode, so a mode change is refused before any other check.
	bool IsApplyModeLockedByCommandline()
	{
		int32 CommandlineMode = 0;
		return FParse::Value(FCommandLine::Get(), TEXT("DPApplyMode="), CommandlineMode);
	}

	// A -DPFragments= commandline override replaces the matching rules' result, which the selection tests drive.
	bool IsFragmentSelectionForcedByCommandline()
	{
		FString CommandlineFragments;
		return FParse::Value(FCommandLine::Get(), TEXT("DPFragments="), CommandlineFragments, false);
	}

	// A mode other than the cvar's value, which the change handler compares against (the test override plays no part),
	// so setting it requests a transition.
	FString GetOtherApplyMode(const FString& CVarMode)
	{
		return CVarMode == TEXT("1") ? TEXT("2") : TEXT("1");
	}

	// Counts dp.CVarApplyMode transitions logged while it is attached to GLog.
	struct FTransitionLogCounter : public FOutputDevice
	{
		int32 Count = 0;

		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (FCString::Strstr(Message, TEXT("dp.CVarApplyMode transitioning")) != nullptr)
			{
				++Count;
			}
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

		GConfig->ForEachValueInSection(TestScalabilitySection, GScalabilityIni,
			[&Keys](FName Key, const FString& /*Value*/)
			{
				Keys.AddUnique(Key.ToString());
			});

		return Keys;
	}

	// The scalability chain cvars plus every member of both levels the chain sets, read from the live scalability config.
	TArray<FString> GatherScalabilityChainComparisonKeys()
	{
		TArray<FString> Keys = { TEXT("r.DPTest.Plain"), TEXT("r.DPTest.ScalabilityOnly"), TEXT("sg.TextureQuality") };

		for (const TCHAR* SectionName : { TestScalabilitySection, TestOverriddenScalabilitySection })
		{
			if (const FConfigSection* ScalabilitySection = GConfig->GetSection(SectionName, false, GScalabilityIni))
			{
				for (const TPair<FName, FConfigValue>& Pair : *ScalabilitySection)
				{
					Keys.AddUnique(Pair.Key.ToString());
				}
			}
		}

		return Keys;
	}

	// Rewrites one fixture profile's CVars through a dynamic config change, as a plugin layer would.
	void SetProfileCVarsDynamically(const FString& SectionName, const TArray<FString>& CVars)
	{
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[&SectionName, &CVars](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->Find(GDeviceProfilesIni)->SetArray(*SectionName, TEXT("CVars"), CVars);
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(SectionName);
			});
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

	// Switches to the neutral profile and clears the injected scalability cvar, so the next apply starts from a state
	// every apply mode reaches identically.
	void ApplyNeutralProfileAndResetScalabilityOnly()
	{
		ApplyProfileByName(TestNeutralProfileName);
		CVarDPTestScalabilityOnly.AsVariable()->Unset(ECVF_SetByScalability);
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

/** A scalability group set by several profiles in a chain applies only the winning level, in every apply mode. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeScalabilityChainTest, "System.Engine.DeviceProfiles.CVarApplyMode.ScalabilityGroupChainOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeScalabilityChainTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	FScopedTestScalabilityChainConfig ConfigScope;
	const TArray<FString> Keys = GatherScalabilityChainComparisonKeys();

	FCVarSnapshot AppliedSnapshots[3];
	FCVarSnapshot SwitchedAwaySnapshots[3];
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyNeutralProfileAndResetScalabilityOnly();

		ApplyProfileByName(TestChildProfileName);
		AppliedSnapshots[Mode] = SnapshotCVars(Keys);
		TestEqual(*FString::Printf(TEXT("[Mode%d] child level wins"), Mode), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("0")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] overridden parent level not applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.ScalabilityOnly")), FString(TEXT("-1")));

		ApplyProfileByName(TestNeutralProfileName);
		SwitchedAwaySnapshots[Mode] = SnapshotCVars(Keys);

		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
		CVarDPTestScalabilityOnly.AsVariable()->Unset(ECVF_SetByScalability);
	}

	CompareSnapshots(*this, AppliedSnapshots[0], AppliedSnapshots[1], TEXT("Mode1 vs Mode0, applied"));
	CompareSnapshots(*this, AppliedSnapshots[0], AppliedSnapshots[2], TEXT("Mode2 vs Mode0, applied"));
	CompareSnapshots(*this, SwitchedAwaySnapshots[0], SwitchedAwaySnapshots[1], TEXT("Mode1 vs Mode0, switched away"));
	CompareSnapshots(*this, SwitchedAwaySnapshots[0], SwitchedAwaySnapshots[2], TEXT("Mode2 vs Mode0, switched away"));

	return true;
}

/** Dynamic config changes to a profile chain leave the nearest profile's scalability level in effect and applied. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeScalabilityChainDynamicTest, "System.Engine.DeviceProfiles.CVarApplyMode.ScalabilityGroupChainDynamicConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeScalabilityChainDynamicTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	const TCHAR* StepLabels[] = { TEXT("child override removed"), TEXT("child override restored"), TEXT("parent level changed"), TEXT("parent group removed"), TEXT("parent group added"),
		TEXT("child level section edited"), TEXT("child override removed after section edit") };
	constexpr int32 NumSteps = UE_ARRAY_COUNT(StepLabels);

	FCVarSnapshot ModeSnapshots[3][NumSteps];
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestScalabilityChainConfig ConfigScope;
		const TArray<FString> Keys = GatherScalabilityChainComparisonKeys();
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyNeutralProfileAndResetScalabilityOnly();

		ApplyProfileByName(TestChildProfileName);
		TestEqual(*FString::Printf(TEXT("[Mode%d] precondition: child level wins"), Mode), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("0")));

		SetProfileCVarsDynamically(TestChildProfileSection, { TEXT("r.DPTest.Plain=7") });
		ModeSnapshots[Mode][0] = SnapshotCVars(Keys);
		TestEqual(*FString::Printf(TEXT("[Mode%d] %s: parent level in effect"), Mode, StepLabels[0]), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("2")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] %s: parent level applied"), Mode, StepLabels[0]), GetCVarStringValue(TEXT("r.DPTest.ScalabilityOnly")), FString(TEXT("2")));

		SetProfileCVarsDynamically(TestChildProfileSection, { TEXT("r.DPTest.Plain=7"), TEXT("sg.TextureQuality=0") });
		ModeSnapshots[Mode][1] = SnapshotCVars(Keys);
		TestEqual(*FString::Printf(TEXT("[Mode%d] %s: child level in effect"), Mode, StepLabels[1]), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("0")));

		SetProfileCVarsDynamically(TestParentProfileSection, { TEXT("sg.TextureQuality=1") });
		ModeSnapshots[Mode][2] = SnapshotCVars(Keys);
		TestEqual(*FString::Printf(TEXT("[Mode%d] %s: child level still in effect"), Mode, StepLabels[2]), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("0")));

		SetProfileCVarsDynamically(TestParentProfileSection, {});
		ModeSnapshots[Mode][3] = SnapshotCVars(Keys);
		TestEqual(*FString::Printf(TEXT("[Mode%d] %s: child level still in effect"), Mode, StepLabels[3]), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("0")));

		SetProfileCVarsDynamically(TestParentProfileSection, { TEXT("sg.TextureQuality=2") });
		ModeSnapshots[Mode][4] = SnapshotCVars(Keys);
		TestEqual(*FString::Printf(TEXT("[Mode%d] %s: child level still in effect"), Mode, StepLabels[4]), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("0")));

		// Editing the active level's section re-sets the group; that must not take the group away from the chain.
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->SetString(TestOverriddenScalabilitySection, TEXT("r.DPTest.ScalabilityOnly"), TEXT("0"), GScalabilityIni);
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GScalabilityIni)).Add(TestOverriddenScalabilitySection);
			});
		ModeSnapshots[Mode][5] = SnapshotCVars(Keys);
		TestEqual(*FString::Printf(TEXT("[Mode%d] %s: edited level applied"), Mode, StepLabels[5]), GetCVarStringValue(TEXT("r.DPTest.ScalabilityOnly")), FString(TEXT("0")));

		SetProfileCVarsDynamically(TestChildProfileSection, { TEXT("r.DPTest.Plain=7") });
		ModeSnapshots[Mode][6] = SnapshotCVars(Keys);
		TestEqual(*FString::Printf(TEXT("[Mode%d] %s: parent level in effect"), Mode, StepLabels[6]), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("2")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] %s: parent level applied"), Mode, StepLabels[6]), GetCVarStringValue(TEXT("r.DPTest.ScalabilityOnly")), FString(TEXT("2")));

		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
		CVarDPTestScalabilityOnly.AsVariable()->Unset(ECVF_SetByScalability);
	}

	for (int32 Step = 0; Step < NumSteps; ++Step)
	{
		CompareSnapshots(*this, ModeSnapshots[0][Step], ModeSnapshots[1][Step], *FString::Printf(TEXT("Mode1 vs Mode0, %s"), StepLabels[Step]));
		CompareSnapshots(*this, ModeSnapshots[0][Step], ModeSnapshots[2][Step], *FString::Printf(TEXT("Mode2 vs Mode0, %s"), StepLabels[Step]));
	}

	return true;
}

/**
 * In apply mode 2, a scalability level set after the profile stays in effect across dynamic config changes to the
 * active chain. (Modes 0 and 1 rebuild the whole chain on a change, so neither keeps it.)
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeUserScalabilityTest, "System.Engine.DeviceProfiles.CVarApplyMode.ScalabilityGroupUserOverrideSurvivesDynamicConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeUserScalabilityTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	IConsoleVariable* GroupCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.TextureQuality"));
	if (GroupCVar == nullptr)
	{
		AddError(TEXT("sg.TextureQuality console variable not found"));
		return false;
	}

	// Scalability::SetQualityLevels sets user levels untagged; a test tag lands in the same place but can be removed
	// without disturbing the scalability entries the boot profile owns.
	const FName UserTag(TEXT("DPTestUser"));

	FScopedTestScalabilityChainConfig ConfigScope;
	FScopedCVarApplyMode ModeGuard(2);
	ApplyNeutralProfileAndResetScalabilityOnly();

	ApplyProfileByName(TestChildProfileName);
	TestEqual(TEXT("precondition: child level wins"), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("0")));

	GroupCVar->Set(TEXT("3"), ECVF_SetByScalability, UserTag);
	TestEqual(TEXT("user level applied"), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("3")));

	SetProfileCVarsDynamically(TestChildProfileSection, { TEXT("r.DPTest.Plain=8"), TEXT("sg.TextureQuality=0") });
	TestEqual(TEXT("child entry edited: user level kept"), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("3")));
	TestEqual(TEXT("child entry edited: edit applied"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("8")));

	SetProfileCVarsDynamically(TestParentProfileSection, { TEXT("sg.TextureQuality=1") });
	TestEqual(TEXT("parent level changed: user level kept"), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("3")));

	SetProfileCVarsDynamically(TestChildProfileSection, { TEXT("r.DPTest.Plain=8") });
	TestEqual(TEXT("child override removed: user level kept"), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("3")));

	SetProfileCVarsDynamically(TestChildProfileSection, { TEXT("r.DPTest.Plain=8"), TEXT("sg.TextureQuality=0") });
	TestEqual(TEXT("child gains the group (no later entry): user level kept"), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("3")));

	SetProfileCVarsDynamically(TestParentProfileSection, {});
	SetProfileCVarsDynamically(TestParentProfileSection, { TEXT("sg.TextureQuality=2") });
	TestEqual(TEXT("parent gains the group (later child entry): user level kept"), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("3")));

	// Removing the user's level must reveal the chain's level, which the child owns again.
	GroupCVar->Unset(ECVF_SetByScalability, UserTag);
	TestEqual(TEXT("user level removed: child level in effect"), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("0")));

	UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	CVarDPTestScalabilityOnly.AsVariable()->Unset(ECVF_SetByScalability);

	return true;
}

/** In apply mode 2, one dynamic config change to several chain entries applies only the final scalability level. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeScalabilityTransactionTest, "System.Engine.DeviceProfiles.CVarApplyMode.ScalabilityGroupMultiEntryUpdate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeScalabilityTransactionTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	FScopedTestScalabilityChainConfig ConfigScope;
	FScopedCVarApplyMode ModeGuard(2);
	ApplyNeutralProfileAndResetScalabilityOnly();

	ApplyProfileByName(TestGrandchildProfileName);
	TestEqual(TEXT("precondition: child level wins"), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("0")));

	// The child's removal alone would reveal the parent's level 2; the grandchild's addition in the same change wins.
	UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
		[](FConfigModificationTracker* ChangeTracker)
		{
			FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
			DeviceProfilesConfig->SetArray(*TestChildProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=7") });
			DeviceProfilesConfig->SetArray(*TestGrandchildProfileSection, TEXT("CVars"), { TEXT("sg.TextureQuality=1") });
			TSet<FString>& ModifiedSections = ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni));
			ModifiedSections.Add(TestChildProfileSection);
			ModifiedSections.Add(TestGrandchildProfileSection);
		});
	TestEqual(TEXT("grandchild level in effect"), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("1")));
	TestEqual(TEXT("revealed intermediate level not applied"), GetCVarStringValue(TEXT("r.DPTest.ScalabilityOnly")), FString(TEXT("-1")));

	UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	CVarDPTestScalabilityOnly.AsVariable()->Unset(ECVF_SetByScalability);

	return true;
}

/**
 * Re-applying or replacing the active chain applies each scalability group once: the new chain's winning level if it
 * still sets the group, otherwise the level the group falls back to.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeScalabilityReapplyTest, "System.Engine.DeviceProfiles.CVarApplyMode.ScalabilityGroupChainReapply",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeScalabilityReapplyTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	IConsoleVariable* GroupCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.TextureQuality"));
	if (GroupCVar == nullptr)
	{
		AddError(TEXT("sg.TextureQuality console variable not found"));
		return false;
	}

	// a level beneath the chain that lists r.DPTest.ScalabilityOnly, so applying it is visible
	const FName BelowTag(TEXT("DPTestBelow"));

	uint32 GroupApplyCount = 0;
	const FDelegateHandle CountHandle = GroupCVar->OnChangedDelegate().AddLambda([&GroupApplyCount](IConsoleVariable*) { ++GroupApplyCount; });
	ON_SCOPE_EXIT { GroupCVar->OnChangedDelegate().Remove(CountHandle); };

	for (int32 Mode = 1; Mode <= 2; ++Mode)
	{
		FScopedTestScalabilityChainConfig ConfigScope;

		// the child's level gets its own marker, so an apply of that level is visible too
		GConfig->SetString(TestOverriddenScalabilitySection, TEXT("r.DPTest.ScalabilityFinal"), TEXT("0"), GScalabilityIni);
		ON_SCOPE_EXIT
		{
			GConfig->RemoveKey(TestOverriddenScalabilitySection, TEXT("r.DPTest.ScalabilityFinal"), GScalabilityIni);
			CVarDPTestScalabilityFinal.AsVariable()->Unset(ECVF_SetByScalability);
		};

		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyNeutralProfileAndResetScalabilityOnly();

		GroupCVar->Set(TEXT("2"), ECVF_SetByScalability, BelowTag);
		ApplyProfileByName(TestChildProfileName);
		CVarDPTestScalabilityOnly.AsVariable()->Unset(ECVF_SetByScalability);
		CVarDPTestScalabilityFinal.AsVariable()->Unset(ECVF_SetByScalability);
		TestEqual(*FString::Printf(TEXT("[Mode%d] precondition: child level wins"), Mode), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("0")));

		GroupApplyCount = 0;
		UDeviceProfileManager::Get().ReapplyDeviceProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain keeps the group: level in effect"), Mode), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("0")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain keeps the group: applied once"), Mode), GroupApplyCount, 1u);
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain keeps the group: level applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.ScalabilityFinal")), FString(TEXT("0")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain keeps the group: level beneath not applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.ScalabilityOnly")), FString(TEXT("-1")));

		CVarDPTestScalabilityFinal.AsVariable()->Unset(ECVF_SetByScalability);
		GroupApplyCount = 0;
		ApplyProfileByName(TestNeutralProfileName);
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain drops the group: level beneath in effect"), Mode), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("2")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain drops the group: applied once"), Mode), GroupApplyCount, 1u);
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain drops the group: level beneath applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.ScalabilityOnly")), FString(TEXT("2")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain drops the group: dropped level not re-applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.ScalabilityFinal")), FString(TEXT("-1")));

		// the neutral chain sets no group, so nothing else applies the level the unset falls back to
		GroupCVar->Unset(ECVF_SetByScalability, BelowTag);
		GroupCVar->OnChangedDelegate().Broadcast(GroupCVar);
		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
		CVarDPTestScalabilityOnly.AsVariable()->Unset(ECVF_SetByScalability);
	}

	return true;
}

/** A child profile keeps overriding its parent as dynamic config changes add and remove the value in either. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModePrecedenceTest, "System.Engine.DeviceProfiles.CVarApplyMode.ParentChildPrecedenceDynamicConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModePrecedenceTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	struct FStep
	{
		const TCHAR* Label;
		const TCHAR* ExpectedShared;
	};
	const FStep Steps[] =
	{
		{ TEXT("parent gains the child's cvar"), TEXT("20") },
		{ TEXT("child drops it"), TEXT("10") },
		{ TEXT("child regains it"), TEXT("20") },
		{ TEXT("parent drops it"), TEXT("20") },
		{ TEXT("plugin fragment on parent sets it"), TEXT("20") },
		{ TEXT("plugin fragment removed"), TEXT("20") },
	};
	constexpr int32 NumSteps = UE_ARRAY_COUNT(Steps);
	const TArray<FString> Keys = { TEXT("r.DPTest.Plain"), TEXT("r.DPTest.Shared") };

	FCVarSnapshot ModeSnapshots[3][NumSteps];
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestPrecedenceConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyProfileByName(TestNeutralProfileName);

		ApplyProfileByName(TestChildProfileName);
		TestEqual(*FString::Printf(TEXT("[Mode%d] precondition: child value"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("20")));

		for (int32 Step = 0; Step < NumSteps; ++Step)
		{
			switch (Step)
			{
			case 0:
				SetProfileCVarsDynamically(TestParentProfileSection, { TEXT("r.DPTest.Plain=7"), TEXT("r.DPTest.Shared=10") });
				break;
			case 1:
				SetProfileCVarsDynamically(TestChildProfileSection, {});
				break;
			case 2:
				SetProfileCVarsDynamically(TestChildProfileSection, { TEXT("r.DPTest.Shared=20") });
				break;
			case 3:
				SetProfileCVarsDynamically(TestParentProfileSection, { TEXT("r.DPTest.Plain=7") });
				break;
			case 4:
				UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestPluginLayer")),
					[](FConfigModificationTracker* ChangeTracker)
					{
						GConfig->Find(GDeviceProfilesIni)->SetArray(*TestParentProfileSection, TEXT("FragmentIncludes"), { TEXT("DPTest_Frag") });
						ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestParentProfileSection);
					});
				break;
			case 5:
				UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestPluginLayer")),
					[](FConfigModificationTracker* ChangeTracker)
					{
						GConfig->RemoveKey(*TestParentProfileSection, TEXT("FragmentIncludes"), GDeviceProfilesIni);
						ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestParentProfileSection);
					});
				break;
			}

			ModeSnapshots[Mode][Step] = SnapshotCVars(Keys);
			TestEqual(*FString::Printf(TEXT("[Mode%d] %s"), Mode, Steps[Step].Label), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(Steps[Step].ExpectedShared));
		}

		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	}

	for (int32 Step = 0; Step < NumSteps; ++Step)
	{
		CompareSnapshots(*this, ModeSnapshots[0][Step], ModeSnapshots[1][Step], *FString::Printf(TEXT("Mode1 vs Mode0, %s"), Steps[Step].Label));
		CompareSnapshots(*this, ModeSnapshots[0][Step], ModeSnapshots[2][Step], *FString::Printf(TEXT("Mode2 vs Mode0, %s"), Steps[Step].Label));
	}

	return true;
}

/** A cvar registered after a dynamic config change takes the value of the final chain's last entry that sets it. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeLateRegistrationTest, "System.Engine.DeviceProfiles.CVarApplyMode.LateRegisteredCVarPrecedenceDynamicConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeLateRegistrationTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	AddExpectedMessagePlain(TEXT("Setting unregistered CVar"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

	struct FCase
	{
		const TCHAR* Label;
		const TCHAR* InitialParentValue;
		const TCHAR* UpdatedParentValue;
		const TCHAR* UpdatedChildValue;
		const TCHAR* ExpectedValue;
	};
	const FCase Cases[] =
	{
		{ TEXT("parent gains the child's cvar"), nullptr, TEXT("10"), TEXT("20"), TEXT("20") },
		{ TEXT("parent changes its value beneath the child"), TEXT("5"), TEXT("10"), TEXT("20"), TEXT("20") },
		{ TEXT("child drops it as the parent gains it"), nullptr, TEXT("10"), nullptr, TEXT("10") },
		{ TEXT("child changes it as the parent gains it"), nullptr, TEXT("10"), TEXT("25"), TEXT("25") },
		{ TEXT("child drops it over the parent's value"), TEXT("5"), TEXT("5"), nullptr, TEXT("5") },
	};

	constexpr int32 NumCases = UE_ARRAY_COUNT(Cases);

	for (int32 Mode = 1; Mode <= 2; ++Mode)
	{
		for (int32 CaseIndex = 0; CaseIndex < NumCases; ++CaseIndex)
		{
			const FCase& Case = Cases[CaseIndex];
			const FString CVarName = FString::Printf(TEXT("r.DPTest.LateRegistered%d_%d"), Mode, CaseIndex);
			const auto ProfileCVars = [&CVarName](const TCHAR* Value)
			{
				return Value ? TArray<FString>{ FString::Printf(TEXT("%s=%s"), *CVarName, Value) } : TArray<FString>();
			};

			FScopedTestPrecedenceConfig ConfigScope;
			GConfig->Find(GDeviceProfilesIni)->SetArray(*TestParentProfileSection, TEXT("CVars"), ProfileCVars(Case.InitialParentValue));
			GConfig->Find(GDeviceProfilesIni)->SetArray(*TestChildProfileSection, TEXT("CVars"), ProfileCVars(TEXT("20")));

			FScopedCVarApplyMode ModeGuard(Mode);
			ApplyProfileByName(TestNeutralProfileName);
			ApplyProfileByName(TestChildProfileName);

			const TArray<FString> UpdatedParentCVars = ProfileCVars(Case.UpdatedParentValue);
			const TArray<FString> UpdatedChildCVars = ProfileCVars(Case.UpdatedChildValue);
			UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
				[&UpdatedParentCVars, &UpdatedChildCVars](FConfigModificationTracker* ChangeTracker)
				{
					GConfig->Find(GDeviceProfilesIni)->SetArray(*TestParentProfileSection, TEXT("CVars"), UpdatedParentCVars);
					GConfig->Find(GDeviceProfilesIni)->SetArray(*TestChildProfileSection, TEXT("CVars"), UpdatedChildCVars);
					TSet<FString>& ModifiedSections = ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni));
					ModifiedSections.Add(TestParentProfileSection);
					ModifiedSections.Add(TestChildProfileSection);
				});

			// registering replaces the placeholder the profile values were stored in, taking its value
			IConsoleVariable* LateCVar = IConsoleManager::Get().RegisterConsoleVariable(*CVarName, TEXT(""), TEXT("Test cvar registered after the profile sets it."), ECVF_Default);
			TestEqual(*FString::Printf(TEXT("[Mode%d] %s"), Mode, Case.Label), LateCVar->GetString(), FString(Case.ExpectedValue));

			UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
			IConsoleManager::Get().UnregisterConsoleObject(LateCVar, false);
		}
	}

	return true;
}

/** A dp.CVarApplyMode change made while a dynamic config change is applied in place leaves the mode alone, and the update completes. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeDynamicModeChangeTest, "System.Engine.DeviceProfiles.CVarApplyMode.ModeChangeRejectedDuringDynamicConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeDynamicModeChangeTest::RunTest(const FString& Parameters)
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

	if (IsApplyModeLockedByCommandline())
	{
		AddInfo(TEXT("-DPApplyMode= locks dp.CVarApplyMode, so a mode change cannot reach the apply guard"));
		return true;
	}
	// the request is made at ECVF_SetByTemp, so a value set at or above that priority would keep it from taking effect
	if ((ApplyModeCVar->GetFlags() & ECVF_SetByMask) >= ECVF_SetByTemp)
	{
		AddInfo(TEXT("dp.CVarApplyMode is set at or above ECVF_SetByTemp, so the test's request cannot take effect"));
		return true;
	}

	AddExpectedMessagePlain(TEXT("cannot change during device profile application"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	FScopedTestPrecedenceConfig ConfigScope;
	FScopedCVarApplyMode ModeGuard(2);
	ApplyProfileByName(TestNeutralProfileName);
	ApplyProfileByName(TestChildProfileName);
	const FString ModeBeforeUpdate = ApplyModeCVar->GetString();
	const FString RequestedMode = GetOtherApplyMode(ModeBeforeUpdate);

	// a value set by the update requests a mode change from its callback, at a priority above the ones that set the
	// mode at boot
	const FName ModeChangeTag(TEXT("DPTestModeChange"));
	bool bModeChangeRequested = false;
	const FDelegateHandle ModeChangeHandle = CVarDPTestPlain.AsVariable()->OnChangedDelegate().AddLambda(
		[ApplyModeCVar, ModeChangeTag, &RequestedMode, &bModeChangeRequested](IConsoleVariable*)
		{
			if (!bModeChangeRequested)
			{
				bModeChangeRequested = true;
				ApplyModeCVar->Set(*RequestedMode, ECVF_SetByTemp, ModeChangeTag);
			}
		});
	ON_SCOPE_EXIT
	{
		CVarDPTestPlain.AsVariable()->OnChangedDelegate().Remove(ModeChangeHandle);
		ApplyModeCVar->Unset(ECVF_SetByTemp, ModeChangeTag);
	};

	FTransitionLogCounter TransitionLog;
	GLog->AddOutputDevice(&TransitionLog);
	ON_SCOPE_EXIT{ GLog->RemoveOutputDevice(&TransitionLog); };

	UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
		[](FConfigModificationTracker* ChangeTracker)
		{
			GConfig->Find(GDeviceProfilesIni)->SetArray(*TestParentProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=8"), TEXT("r.DPTest.Shared=10") });
			GConfig->Find(GDeviceProfilesIni)->SetArray(*TestChildProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Shared=25") });
			TSet<FString>& ModifiedSections = ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni));
			ModifiedSections.Add(TestParentProfileSection);
			ModifiedSections.Add(TestChildProfileSection);
		});
	GLog->Flush();

	TestTrue(TEXT("mode change requested during the update"), bModeChangeRequested);
	TestEqual(TEXT("rejected request: cvar put back to the mode in effect"), ApplyModeCVar->GetString(), ModeBeforeUpdate);
	TestEqual(TEXT("rejected request: its entry keeps its priority"), (uint32)(ApplyModeCVar->GetFlags() & ECVF_SetByMask), (uint32)ECVF_SetByTemp);
	TestEqual(TEXT("mode change: no transition"), TransitionLog.Count, 0);
	TestEqual(TEXT("same update: parent's changed value"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("8")));
	TestEqual(TEXT("same update: child's changed value over the parent's gained one"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("25")));

	// the same request after the update is accepted
	ApplyModeCVar->Set(*RequestedMode, ECVF_SetByTemp, ModeChangeTag);
	GLog->Flush();
	TestEqual(TEXT("same request after the update: transition"), TransitionLog.Count, 1);
	ApplyModeCVar->Unset(ECVF_SetByTemp, ModeChangeTag);
	GLog->Flush();
	TestEqual(TEXT("test value removed: transition back"), TransitionLog.Count, 2);
	TestEqual(TEXT("test value removed: mode value restored"), ApplyModeCVar->GetString(), ModeBeforeUpdate);

	SetProfileCVarsDynamically(TestChildProfileSection, { TEXT("r.DPTest.Shared=20") });
	TestEqual(TEXT("next update: child keeps overriding the parent"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("20")));

	UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	TestEqual(TEXT("restore: parent's value cleaned"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("-1")));
	TestEqual(TEXT("restore: child's value cleaned"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));

	return true;
}

/** A reapply requested by a cvar callback during an in-place dynamic config change is rejected and the update completes. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeNestedReapplyTest, "System.Engine.DeviceProfiles.CVarApplyMode.ReapplyRejectedDuringDynamicConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeNestedReapplyTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	AddExpectedMessagePlain(TEXT("ReapplyDeviceProfile ignored"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	int32 ReapplyCount = 0;
	const FDelegateHandle ReapplyCountHandle = DPManager.OnReapplyDeviceProfiles().AddLambda([&ReapplyCount]() { ++ReapplyCount; });
	ON_SCOPE_EXIT{ DPManager.OnReapplyDeviceProfiles().Remove(ReapplyCountHandle); };

	FScopedTestPrecedenceConfig ConfigScope;
	FScopedCVarApplyMode ModeGuard(2);
	ApplyProfileByName(TestNeutralProfileName);
	ApplyProfileByName(TestChildProfileName);

	bool bRequested = false;
	const FDelegateHandle ReapplyHandle = CVarDPTestPlain.AsVariable()->OnChangedDelegate().AddLambda(
		[&bRequested](IConsoleVariable*)
		{
			if (!bRequested)
			{
				bRequested = true;
				UDeviceProfileManager::Get().ReapplyDeviceProfile();
			}
		});
	ON_SCOPE_EXIT{ CVarDPTestPlain.AsVariable()->OnChangedDelegate().Remove(ReapplyHandle); };

	UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
		[](FConfigModificationTracker* ChangeTracker)
		{
			GConfig->Find(GDeviceProfilesIni)->SetArray(*TestParentProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=8"), TEXT("r.DPTest.Shared=10") });
			GConfig->Find(GDeviceProfilesIni)->SetArray(*TestChildProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Shared=25") });
			TSet<FString>& ModifiedSections = ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni));
			ModifiedSections.Add(TestParentProfileSection);
			ModifiedSections.Add(TestChildProfileSection);
		});

	TestTrue(TEXT("reapply requested during the update"), bRequested);
	TestEqual(TEXT("rejected request: no reapply ran"), ReapplyCount, 0);
	TestEqual(TEXT("update completed: parent's value"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("8")));
	TestEqual(TEXT("update completed: child's value over the parent's"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("25")));

	// the same request after the update is accepted
	DPManager.ReapplyDeviceProfile();
	TestEqual(TEXT("reapply after the update: ran"), ReapplyCount, 1);
	TestEqual(TEXT("reapply after the update: child's value over the parent's"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("25")));

	SetProfileCVarsDynamically(TestChildProfileSection, {});
	TestEqual(TEXT("next update: child's removed value reveals the parent's"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("10")));

	SetProfileCVarsDynamically(TestChildProfileSection, { TEXT("r.DPTest.Shared=20") });
	TestEqual(TEXT("next update: child's gained value over the parent's"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("20")));

	DPManager.RestoreDefaultDeviceProfile();
	TestEqual(TEXT("restore: parent's value cleaned"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("-1")));
	TestEqual(TEXT("restore: child's value cleaned"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));

	return true;
}

/** A dp.Override request made by a cvar callback during an update is rejected: the cvar goes back to the accepted value in the entry the request wrote, and the same request later is accepted. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeOverrideRequestRejectedTest, "System.Engine.DeviceProfiles.CVarApplyMode.OverrideRequestRejectedDuringDynamicConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeOverrideRequestRejectedTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	IConsoleVariable* OverrideCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("dp.Override"));
	if (OverrideCVar == nullptr)
	{
		AddError(TEXT("dp.Override console variable not found"));
		return false;
	}

	// the request is made at ECVF_SetByHotfix, so a value set at or above that priority would keep it from taking effect
	if ((OverrideCVar->GetFlags() & ECVF_SetByMask) >= ECVF_SetByHotfix)
	{
		AddInfo(TEXT("dp.Override is set at or above ECVF_SetByHotfix, so the test's request cannot take effect"));
		return true;
	}

	AddExpectedMessagePlain(TEXT("dp.Override change to"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	FScopedTestPrecedenceConfig ConfigScope;
	FScopedCVarApplyMode ModeGuard(2);
	ApplyProfileByName(TestNeutralProfileName);
	ApplyProfileByName(TestChildProfileName);
	const FString AcceptedValue = OverrideCVar->GetString();

	// the request is tagged at an array priority, so its entry can be checked and removed on its own
	const FName RequestTag(TEXT("DPTestOverrideRequest"));
	bool bRequested = false;
	const FDelegateHandle RequestHandle = CVarDPTestPlain.AsVariable()->OnChangedDelegate().AddLambda(
		[OverrideCVar, RequestTag, &bRequested](IConsoleVariable*)
		{
			if (!bRequested)
			{
				bRequested = true;
				OverrideCVar->Set(*TestNeutralProfileName, ECVF_SetByHotfix, RequestTag);
			}
		});
	ON_SCOPE_EXIT
	{
		CVarDPTestPlain.AsVariable()->OnChangedDelegate().Remove(RequestHandle);
		OverrideCVar->Unset(ECVF_SetByHotfix, RequestTag);
	};

	SetProfileCVarsDynamically(TestParentProfileSection, { TEXT("r.DPTest.Plain=8") });

	TestTrue(TEXT("override requested during the update"), bRequested);
	TestEqual(TEXT("rejected request: active profile unchanged"), DPManager.GetActiveDeviceProfileName(), TestChildProfileName);
	TestEqual(TEXT("rejected request: cvar put back to the accepted value"), OverrideCVar->GetString(), AcceptedValue);
	TestEqual(TEXT("rejected request: its entry keeps its priority"), (uint32)(OverrideCVar->GetFlags() & ECVF_SetByMask), (uint32)ECVF_SetByHotfix);
	TestEqual(TEXT("update completed: parent's value"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("8")));
	// with no override before the test, the check above also covers the empty string staying empty
	if (!AcceptedValue.IsEmpty())
	{
		AddInfo(FString::Printf(TEXT("dp.Override was '%s' before the test, so the empty-string case was not exercised"), *AcceptedValue));
	}

	// the entry still carries the request's tag
	OverrideCVar->Unset(ECVF_SetByHotfix, RequestTag);
	TestEqual(TEXT("request entry removed by its tag: accepted value still in effect"), OverrideCVar->GetString(), AcceptedValue);

	// the same request after the update is accepted
	OverrideCVar->Set(*TestNeutralProfileName, ECVF_SetByHotfix, RequestTag);
	TestEqual(TEXT("same request after the update: override applied"), DPManager.GetActiveDeviceProfileName(), TestNeutralProfileName);
	OverrideCVar->Unset(ECVF_SetByHotfix, RequestTag);
	TestEqual(TEXT("request removed: accepted value back"), OverrideCVar->GetString(), AcceptedValue);

	DPManager.RestoreDefaultDeviceProfile();
	TestEqual(TEXT("restore: parent's value cleaned"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("-1")));

	return true;
}

/** A reapply requested from a revealed group's callback is rejected; every revealed group still gets its level once. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeRevealedNestedReapplyTest, "System.Engine.DeviceProfiles.CVarApplyMode.ReapplyRejectedDuringRevealedScalabilityCallbacks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeRevealedNestedReapplyTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	struct FGroup
	{
		const TCHAR* Name;
		const TCHAR* RevealedSection;
		IConsoleVariable* Marker;
	};
	const FGroup Groups[] =
	{
		{ TEXT("sg.TextureQuality"), TestScalabilitySection, CVarDPTestScalabilityOnly.AsVariable() },
		{ TEXT("sg.ShadowQuality"), TEXT("ShadowQuality@2"), CVarDPTestRevealedShadow.AsVariable() },
		{ TEXT("sg.FoliageQuality"), TEXT("FoliageQuality@2"), CVarDPTestRevealedFoliage.AsVariable() },
	};
	constexpr int32 NumGroups = UE_ARRAY_COUNT(Groups);

	IConsoleVariable* GroupCVars[NumGroups];
	for (int32 GroupIndex = 0; GroupIndex < NumGroups; ++GroupIndex)
	{
		GroupCVars[GroupIndex] = IConsoleManager::Get().FindConsoleVariable(Groups[GroupIndex].Name);
		if (GroupCVars[GroupIndex] == nullptr)
		{
			AddError(FString::Printf(TEXT("%s console variable not found"), Groups[GroupIndex].Name));
			return false;
		}
	}

	// one rejection per mode
	AddExpectedMessagePlain(TEXT("ReapplyDeviceProfile ignored"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);

	// levels beneath the chain that list each group's marker, so applying a revealed level is visible
	const FName BelowTag(TEXT("DPTestBelow"));

	for (int32 Mode = 1; Mode <= 2; ++Mode)
	{
		FScopedTestScalabilityChainConfig ConfigScope;
		GConfig->Find(GDeviceProfilesIni)->SetArray(*TestChildProfileSection, TEXT("CVars"),
			{ TEXT("r.DPTest.Plain=7"), TEXT("sg.TextureQuality=0"), TEXT("sg.ShadowQuality=0"), TEXT("sg.FoliageQuality=0") });
		GConfig->SetString(Groups[1].RevealedSection, TEXT("r.DPTest.RevealedShadow"), TEXT("2"), GScalabilityIni);
		GConfig->SetString(Groups[2].RevealedSection, TEXT("r.DPTest.RevealedFoliage"), TEXT("2"), GScalabilityIni);
		ON_SCOPE_EXIT
		{
			GConfig->RemoveKey(Groups[1].RevealedSection, TEXT("r.DPTest.RevealedShadow"), GScalabilityIni);
			GConfig->RemoveKey(Groups[2].RevealedSection, TEXT("r.DPTest.RevealedFoliage"), GScalabilityIni);
			for (const FGroup& Group : Groups)
			{
				Group.Marker->Unset(ECVF_SetByScalability);
			}
		};

		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyNeutralProfileAndResetScalabilityOnly();

		for (IConsoleVariable* GroupCVar : GroupCVars)
		{
			GroupCVar->Set(TEXT("2"), ECVF_SetByScalability, BelowTag);
		}
		ApplyProfileByName(TestChildProfileName);
		for (const FGroup& Group : Groups)
		{
			Group.Marker->Unset(ECVF_SetByScalability);
		}

		// the first revealed group's callback requests a reapply
		int32 CallbackCounts[NumGroups] = {};
		bool bRequested = false;
		FDelegateHandle Handles[NumGroups];
		for (int32 GroupIndex = 0; GroupIndex < NumGroups; ++GroupIndex)
		{
			Handles[GroupIndex] = GroupCVars[GroupIndex]->OnChangedDelegate().AddLambda(
				[GroupIndex, &CallbackCounts, &bRequested](IConsoleVariable*)
				{
					++CallbackCounts[GroupIndex];
					if (!bRequested)
					{
						bRequested = true;
						UDeviceProfileManager::Get().ReapplyDeviceProfile();
					}
				});
		}
		ON_SCOPE_EXIT
		{
			for (int32 GroupIndex = 0; GroupIndex < NumGroups; ++GroupIndex)
			{
				GroupCVars[GroupIndex]->OnChangedDelegate().Remove(Handles[GroupIndex]);
			}
		};

		ApplyProfileByName(TestNeutralProfileName);
		bRequested = true;

		for (int32 GroupIndex = 0; GroupIndex < NumGroups; ++GroupIndex)
		{
			const FGroup& Group = Groups[GroupIndex];
			TestEqual(*FString::Printf(TEXT("[Mode%d] %s: revealed level"), Mode, Group.Name), GroupCVars[GroupIndex]->GetString(), FString(TEXT("2")));
			TestEqual(*FString::Printf(TEXT("[Mode%d] %s: applied once"), Mode, Group.Name), CallbackCounts[GroupIndex], 1);
			TestEqual(*FString::Printf(TEXT("[Mode%d] %s: revealed level's marker"), Mode, Group.Name), Group.Marker->GetString(), FString(TEXT("2")));
		}

		// unset runs no scalability callbacks, so apply the levels the groups fall back to
		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
		for (IConsoleVariable* GroupCVar : GroupCVars)
		{
			GroupCVar->Unset(ECVF_SetByScalability, BelowTag);
			GroupCVar->OnChangedDelegate().Broadcast(GroupCVar);
		}
	}

	return true;
}

/** A cvar registered after the chain set it keeps the chain's precedence through later dynamic config changes. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeRegisteredAfterApplyTest, "System.Engine.DeviceProfiles.CVarApplyMode.RegisteredAfterApplyPrecedenceDynamicConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeRegisteredAfterApplyTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	AddExpectedMessagePlain(TEXT("Setting unregistered CVar"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

	for (int32 Mode = 1; Mode <= 2; ++Mode)
	{
		const FString CVarName = FString::Printf(TEXT("r.DPTest.RegisteredAfterApply%d"), Mode);

		FScopedTestPrecedenceConfig ConfigScope;
		GConfig->Find(GDeviceProfilesIni)->SetArray(*TestChildProfileSection, TEXT("CVars"), { FString::Printf(TEXT("%s=20"), *CVarName) });

		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyProfileByName(TestNeutralProfileName);
		ApplyProfileByName(TestChildProfileName);

		// registering replaces the placeholder the chain's values were stored in, with no tagged history
		IConsoleVariable* LateCVar = IConsoleManager::Get().RegisterConsoleVariable(*CVarName, TEXT(""), TEXT("Test cvar registered after the profile sets it."), ECVF_Default);
		TestEqual(*FString::Printf(TEXT("[Mode%d] registered: child's value"), Mode), LateCVar->GetString(), FString(TEXT("20")));

		SetProfileCVarsDynamically(TestParentProfileSection, { TEXT("r.DPTest.Plain=7"), FString::Printf(TEXT("%s=10"), *CVarName) });
		TestEqual(*FString::Printf(TEXT("[Mode%d] parent gains it: child's value"), Mode), LateCVar->GetString(), FString(TEXT("20")));

		SetProfileCVarsDynamically(TestChildProfileSection, {});
		TestEqual(*FString::Printf(TEXT("[Mode%d] child drops it: parent's value"), Mode), LateCVar->GetString(), FString(TEXT("10")));

		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
		IConsoleManager::Get().UnregisterConsoleObject(LateCVar, false);
	}

	return true;
}

/** A scalability group the chain drops but an override sets is applied once, at the override's level. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeOverrideSuppliesGroupTest, "System.Engine.DeviceProfiles.CVarApplyMode.OverrideSuppliesDroppedScalabilityGroup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeOverrideSuppliesGroupTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	IConsoleVariable* GroupCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.TextureQuality"));
	if (GroupCVar == nullptr)
	{
		AddError(TEXT("sg.TextureQuality console variable not found"));
		return false;
	}

	// a level beneath the chain that lists r.DPTest.ScalabilityOnly, so applying it is visible
	const FName BelowTag(TEXT("DPTestBelow"));

	uint32 GroupApplyCount = 0;
	const FDelegateHandle CountHandle = GroupCVar->OnChangedDelegate().AddLambda([&GroupApplyCount](IConsoleVariable*) { ++GroupApplyCount; });
	ON_SCOPE_EXIT { GroupCVar->OnChangedDelegate().Remove(CountHandle); };

	for (int32 Mode = 1; Mode <= 2; ++Mode)
	{
		FScopedTestScalabilityChainConfig ConfigScope;

		// the override's level gets its own marker
		GConfig->SetString(TestOverriddenScalabilitySection, TEXT("r.DPTest.ScalabilityFinal"), TEXT("0"), GScalabilityIni);
		ON_SCOPE_EXIT
		{
			GConfig->RemoveKey(TestOverriddenScalabilitySection, TEXT("r.DPTest.ScalabilityFinal"), GScalabilityIni);
			CVarDPTestScalabilityFinal.AsVariable()->Unset(ECVF_SetByScalability);
		};

		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyNeutralProfileAndResetScalabilityOnly();

		GroupCVar->Set(TEXT("2"), ECVF_SetByScalability, BelowTag);
		ApplyProfileByName(TestChildProfileName);
		CVarDPTestScalabilityOnly.AsVariable()->Unset(ECVF_SetByScalability);
		CVarDPTestScalabilityFinal.AsVariable()->Unset(ECVF_SetByScalability);

		// the override applies with every profile apply, so it is on the command line only for the switch
		{
			const FString OriginalCommandLine = FCommandLine::Get();
			FCommandLine::Set(*(OriginalCommandLine + TEXT(" -DPCVars=sg.TextureQuality=0")));
			ON_SCOPE_EXIT{ FCommandLine::Set(*OriginalCommandLine); };
			GroupApplyCount = 0;
			ApplyProfileByName(TestNeutralProfileName);
		}

		TestEqual(*FString::Printf(TEXT("[Mode%d] override's level in effect"), Mode), GetCVarStringValue(TEXT("sg.TextureQuality")), FString(TEXT("0")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] applied once"), Mode), GroupApplyCount, 1u);
		TestEqual(*FString::Printf(TEXT("[Mode%d] override's level applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.ScalabilityFinal")), FString(TEXT("0")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] revealed level not applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.ScalabilityOnly")), FString(TEXT("-1")));

		// unset runs no scalability callbacks, so apply the level the group falls back to
		GroupCVar->Unset(ECVF_SetByDeviceProfile);
		GroupCVar->Unset(ECVF_SetByScalability, BelowTag);
		GroupCVar->OnChangedDelegate().Broadcast(GroupCVar);
		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
		CVarDPTestScalabilityOnly.AsVariable()->Unset(ECVF_SetByScalability);
	}

	return true;
}

/** A dynamic config change notified by a callback during an in-place update is applied once that update finishes, and neither change is lost. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeNestedDynamicConfigTest, "System.Engine.DeviceProfiles.CVarApplyMode.DynamicConfigDuringDynamicConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeNestedDynamicConfigTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	FScopedTestPrecedenceConfig ConfigScope;
	FScopedCVarApplyMode ModeGuard(2);
	ApplyProfileByName(TestNeutralProfileName);
	ApplyProfileByName(TestChildProfileName);

	int32 NestedChangeCount = 0;
	FString SharedDuringCallback;
	const FDelegateHandle NestedHandle = CVarDPTestPlain.AsVariable()->OnChangedDelegate().AddLambda(
		[&NestedChangeCount, &SharedDuringCallback](IConsoleVariable*)
		{
			if (NestedChangeCount == 0)
			{
				++NestedChangeCount;
				SetProfileCVarsDynamically(TestChildProfileSection, { TEXT("r.DPTest.Shared=30") });
				SharedDuringCallback = GetCVarStringValue(TEXT("r.DPTest.Shared"));
			}
		});
	ON_SCOPE_EXIT{ CVarDPTestPlain.AsVariable()->OnChangedDelegate().Remove(NestedHandle); };

	// the outer update gains a value and changes one; its change notifies the nested change
	SetProfileCVarsDynamically(TestParentProfileSection, { TEXT("r.DPTest.Plain=8"), TEXT("r.DPTest.Frag=5") });

	TestEqual(TEXT("nested change notified once"), NestedChangeCount, 1);
	TestEqual(TEXT("nested change: deferred while the outer update ran"), SharedDuringCallback, FString(TEXT("20")));
	TestEqual(TEXT("outer update: changed value"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("8")));
	TestEqual(TEXT("outer update: gained value"), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("5")));
	TestEqual(TEXT("nested change: applied once the outer update finished"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("30")));

	// removing the outer update's gained value proves it was recorded
	SetProfileCVarsDynamically(TestParentProfileSection, { TEXT("r.DPTest.Plain=8") });
	TestEqual(TEXT("later update: outer's gained value removed"), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));

	UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	TestEqual(TEXT("restore: parent's value cleaned"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("-1")));
	TestEqual(TEXT("restore: child's value cleaned"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));

	return true;
}

/** A reapply requested by a scalability callback of an in-place update is rejected; the changed and revealed groups still get their final levels once. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeRebuildDuringGroupCallbacksTest, "System.Engine.DeviceProfiles.CVarApplyMode.ReapplyRejectedDuringDeferredScalabilityCallbacks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeRebuildDuringGroupCallbacksTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	IConsoleVariable* TextureCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.TextureQuality"));
	IConsoleVariable* ShadowCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.ShadowQuality"));
	if (TextureCVar == nullptr || ShadowCVar == nullptr)
	{
		AddError(TEXT("scalability group console variables not found"));
		return false;
	}

	AddExpectedMessagePlain(TEXT("ReapplyDeviceProfile ignored"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	// levels beneath the chain that list each group's marker, so applying a revealed level is visible
	const FName BelowTag(TEXT("DPTestBelow"));
	const TCHAR* TextureUpdatedSection = TEXT("TextureQuality@1");
	const TCHAR* ShadowRevealedSection = TEXT("ShadowQuality@2");

	FScopedTestScalabilityChainConfig ConfigScope;
	GConfig->Find(GDeviceProfilesIni)->SetArray(*TestChildProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=7"), TEXT("sg.TextureQuality=0"), TEXT("sg.ShadowQuality=0") });
	GConfig->SetString(ShadowRevealedSection, TEXT("r.DPTest.RevealedShadow"), TEXT("2"), GScalabilityIni);
	GConfig->SetString(TextureUpdatedSection, TEXT("r.DPTest.ScalabilityFinal"), TEXT("1"), GScalabilityIni);
	ON_SCOPE_EXIT
	{
		GConfig->RemoveKey(ShadowRevealedSection, TEXT("r.DPTest.RevealedShadow"), GScalabilityIni);
		GConfig->RemoveKey(TextureUpdatedSection, TEXT("r.DPTest.ScalabilityFinal"), GScalabilityIni);
		CVarDPTestRevealedShadow.AsVariable()->Unset(ECVF_SetByScalability);
		CVarDPTestScalabilityFinal.AsVariable()->Unset(ECVF_SetByScalability);
	};

	FScopedCVarApplyMode ModeGuard(2);
	ApplyNeutralProfileAndResetScalabilityOnly();
	TextureCVar->Set(TEXT("2"), ECVF_SetByScalability, BelowTag);
	ShadowCVar->Set(TEXT("2"), ECVF_SetByScalability, BelowTag);
	ApplyProfileByName(TestChildProfileName);
	CVarDPTestRevealedShadow.AsVariable()->Unset(ECVF_SetByScalability);
	CVarDPTestScalabilityFinal.AsVariable()->Unset(ECVF_SetByScalability);

	// the first deferred group callback requests a reapply
	int32 TextureCount = 0;
	int32 ShadowCount = 0;
	bool bRequested = false;
	const auto RequestReapplyOnce = [&bRequested]()
	{
		if (!bRequested)
		{
			bRequested = true;
			UDeviceProfileManager::Get().ReapplyDeviceProfile();
		}
	};
	const FDelegateHandle TextureHandle = TextureCVar->OnChangedDelegate().AddLambda([&TextureCount, &RequestReapplyOnce](IConsoleVariable*)
		{
			++TextureCount;
			RequestReapplyOnce();
		});
	const FDelegateHandle ShadowHandle = ShadowCVar->OnChangedDelegate().AddLambda([&ShadowCount, &RequestReapplyOnce](IConsoleVariable*)
		{
			++ShadowCount;
			RequestReapplyOnce();
		});
	ON_SCOPE_EXIT
	{
		TextureCVar->OnChangedDelegate().Remove(TextureHandle);
		ShadowCVar->OnChangedDelegate().Remove(ShadowHandle);
	};

	// the update changes one group and drops the other from the only entry that sets it
	SetProfileCVarsDynamically(TestChildProfileSection, { TEXT("r.DPTest.Plain=7"), TEXT("sg.TextureQuality=1") });
	bRequested = true;

	TestEqual(TEXT("changed group: level"), TextureCVar->GetString(), FString(TEXT("1")));
	TestEqual(TEXT("changed group: level's marker"), GetCVarStringValue(TEXT("r.DPTest.ScalabilityFinal")), FString(TEXT("1")));
	TestEqual(TEXT("changed group: applied once"), TextureCount, 1);
	TestEqual(TEXT("dropped group: revealed level"), ShadowCVar->GetString(), FString(TEXT("2")));
	TestEqual(TEXT("dropped group: applied once"), ShadowCount, 1);
	TestEqual(TEXT("dropped group: revealed level's marker"), GetCVarStringValue(TEXT("r.DPTest.RevealedShadow")), FString(TEXT("2")));

	// unset runs no scalability callbacks, so apply the levels the groups fall back to
	UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	for (IConsoleVariable* GroupCVar : { TextureCVar, ShadowCVar })
	{
		GroupCVar->Unset(ECVF_SetByScalability, BelowTag);
		GroupCVar->OnChangedDelegate().Broadcast(GroupCVar);
	}
	CVarDPTestScalabilityOnly.AsVariable()->Unset(ECVF_SetByScalability);

	return true;
}

/** A dynamic config change notified while deferred changes are reconciled waits for a later pass; each pass applies one change and none is lost. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeTickedReconcileTest, "System.Engine.DeviceProfiles.CVarApplyMode.DeferredDynamicConfigReconciledOnePassAtATime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeTickedReconcileTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	FScopedTestPrecedenceConfig ConfigScope;
	FScopedCVarApplyMode ModeGuard(2);
	ApplyProfileByName(TestNeutralProfileName);
	ApplyProfileByName(TestChildProfileName);

	// every change to the shared value notifies the next one, up to a limit, so each reconcile notifies another change
	const TCHAR* ChainedValues[] = { TEXT("30"), TEXT("35"), TEXT("40") };
	constexpr int32 NumChainedValues = UE_ARRAY_COUNT(ChainedValues);
	int32 NotifiedCount = 0;
	const FDelegateHandle ChainHandle = CVarDPTestShared.AsVariable()->OnChangedDelegate().AddLambda(
		[&NotifiedCount, &ChainedValues](IConsoleVariable*)
		{
			if (NotifiedCount < NumChainedValues)
			{
				SetProfileCVarsDynamically(TestChildProfileSection, { FString::Printf(TEXT("r.DPTest.Shared=%s"), ChainedValues[NotifiedCount]) });
				++NotifiedCount;
			}
		});
	ON_SCOPE_EXIT{ CVarDPTestShared.AsVariable()->OnChangedDelegate().Remove(ChainHandle); };

	// the outer update changes the shared value, which notifies the first chained change; the pass at the end of the
	// update applies it, which notifies the second, which waits for the next pass (the core ticker's, run here directly:
	// ticking the whole core ticker in a test also runs the game's own deferred profile switch)
	SetProfileCVarsDynamically(TestChildProfileSection, { TEXT("r.DPTest.Shared=25") });
	TestEqual(TEXT("after the update: first chained change applied"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("30")));
	TestEqual(TEXT("after the update: second chained change notified, not applied"), NotifiedCount, 2);

	UDeviceProfileManager::ReconcilePendingDynamicConfigChangesForTesting();
	TestEqual(TEXT("first pass: second chained change applied"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("35")));
	TestEqual(TEXT("first pass: third chained change notified, not applied"), NotifiedCount, 3);

	UDeviceProfileManager::ReconcilePendingDynamicConfigChangesForTesting();
	TestEqual(TEXT("second pass: third chained change applied"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("40")));

	UDeviceProfileManager::ReconcilePendingDynamicConfigChangesForTesting();
	TestEqual(TEXT("third pass: nothing pending"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("40")));

	UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	TestEqual(TEXT("restore: child's value cleaned"), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));

	return true;
}

/** Tagged fragments start disabled and can be enabled and disabled in every apply mode. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeTaggedFragmentToggleTest, "System.Engine.DeviceProfiles.CVarApplyMode.TaggedFragmentToggle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeTaggedFragmentToggleTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}
	if (IsFragmentSelectionForcedByCommandline())
	{
		AddInfo(TEXT("-DPFragments= replaces the matching rules' result, which this test drives"));
		return true;
	}

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestFragmentSelectionConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);

		ApplyTestProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] profile applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] tagged fragment starts disabled"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));

		FName Tag = TestFragmentTag;
		const FSelectedFragmentProperties* Fragment = DPManager.GetActiveDeviceProfileFragmentByTag(Tag);
		TestTrue(*FString::Printf(TEXT("[Mode%d] tagged fragment selected"), Mode), Fragment != nullptr && !Fragment->bEnabled);

		DPManager.ChangeTaggedFragmentState(TestFragmentTag, true);
		TestEqual(*FString::Printf(TEXT("[Mode%d] enabled fragment applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] enabled fragment: profile still applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));

		// a reapply matches the fragments again but keeps the toggle
		DPManager.ReapplyDeviceProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] reapply: enabled fragment kept"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] reapply: profile still applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));

		DPManager.ChangeTaggedFragmentState(TestFragmentTag, false);
		TestEqual(*FString::Printf(TEXT("[Mode%d] disabled fragment removed"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] disabled fragment: profile still applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));

		DPManager.RestoreDefaultDeviceProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] restore: profile's value cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("-1")));
	}

	return true;
}

/** Explicit fragment selections replace rule matches and retain tagged-fragment toggles, across reapplies and dynamic changes; a plain override of the same profile returns to the rules. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeExplicitFragmentsTest, "System.Engine.DeviceProfiles.CVarApplyMode.OverrideWithExplicitFragments",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeExplicitFragmentsTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}
	if (IsFragmentSelectionForcedByCommandline())
	{
		AddInfo(TEXT("-DPFragments= replaces the matching rules' result, which this test drives"));
		return true;
	}

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestFragmentSelectionConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);

		const TArray<FSelectedFragmentProperties> Fragments = UDeviceProfileManager::FragmentStringToFragmentProperties(TEXT("DPTest_FragA,[DPTestTag]DPTest_FragB"));
		DPManager.SetOverrideDeviceProfile(DPManager.FindProfile(TestProfileName, true), Fragments);
		TestEqual(*FString::Printf(TEXT("[Mode%d] profile applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] rule-matched fragment not applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] explicit fragment applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] explicit tagged fragment starts disabled"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));

		DPManager.ChangeTaggedFragmentState(TestFragmentTag, true);
		TestEqual(*FString::Printf(TEXT("[Mode%d] enabled tagged fragment applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("30")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] enabled tagged fragment: explicit fragment still applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] enabled tagged fragment: rule-matched fragment still not applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));

		// a reapply keeps the explicit selection and its toggle
		DPManager.ReapplyDeviceProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] reapply: explicit fragment kept"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] reapply: tagged fragment still enabled"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("30")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] reapply: rule-matched fragment still not applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));

		// a dynamic change to the profile applies, and its changed rules are not consulted while the selection is explicit
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=8") });
				GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestRules\",AppendFragments=\"DPTest_Frag\")") });
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
			});
		TestEqual(*FString::Printf(TEXT("[Mode%d] dynamic change applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("8")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] dynamic change: explicit fragment kept"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] dynamic change: tagged fragment still enabled"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("30")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] dynamic change: changed rules not consulted"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));

		// overriding with the same profile and no fragments drops the explicit selection for the rules' result
		DPManager.SetOverrideDeviceProfile(DPManager.FindProfile(TestProfileName, true));
		TestEqual(*FString::Printf(TEXT("[Mode%d] plain override: explicit fragment dropped"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] plain override: explicit tagged fragment dropped"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] plain override: rule-matched fragment applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));

		DPManager.RestoreDefaultDeviceProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] restore: rule-matched fragment's value cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] restore: explicit fragment's value cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] restore: tagged fragment's value cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));
	}

	return true;
}

/** Dynamic full reapplies notify listeners around the cvar changes; mode 2 in-place updates do not. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeReapplyDelegatesTest, "System.Engine.DeviceProfiles.CVarApplyMode.ReapplyDelegatesDynamicConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeReapplyDelegatesTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	int32 WillReapplyCount = 0;
	int32 ReapplyCount = 0;
	// the cvar each step changes, read inside the delegates: the old value before the reapply, the new one after it
	FString ValueAtWillReapply;
	FString ValueAtReapply;
	const TCHAR* ObservedCVar = TEXT("r.DPTest.Plain");
	const FDelegateHandle WillReapplyHandle = DPManager.WillReapplyDeviceProfiles().AddLambda([&WillReapplyCount, &ValueAtWillReapply, &ObservedCVar]()
		{
			++WillReapplyCount;
			ValueAtWillReapply = GetCVarStringValue(ObservedCVar);
		});
	const FDelegateHandle ReapplyHandle = DPManager.OnReapplyDeviceProfiles().AddLambda([&ReapplyCount, &ValueAtReapply, &ObservedCVar]()
		{
			++ReapplyCount;
			ValueAtReapply = GetCVarStringValue(ObservedCVar);
		});
	ON_SCOPE_EXIT
	{
		DPManager.WillReapplyDeviceProfiles().Remove(WillReapplyHandle);
		DPManager.OnReapplyDeviceProfiles().Remove(ReapplyHandle);
	};

	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestAdditionConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyTestProfile();

		WillReapplyCount = 0;
		ReapplyCount = 0;
		ValueAtWillReapply.Reset();
		ValueAtReapply.Reset();
		ObservedCVar = TEXT("r.DPTest.Plain");
		SetProfileCVarsDynamically(TestProfileSection, { TEXT("r.DPTest.Plain=8"), TEXT("r.DPTest.Shared=10") });
		const int32 ExpectedReapplies = Mode == 2 ? 0 : 1;
		TestEqual(*FString::Printf(TEXT("[Mode%d] value change: will-reapply"), Mode), WillReapplyCount, ExpectedReapplies);
		TestEqual(*FString::Printf(TEXT("[Mode%d] value change: reapplied"), Mode), ReapplyCount, ExpectedReapplies);
		if (ExpectedReapplies == 1)
		{
			TestEqual(*FString::Printf(TEXT("[Mode%d] value change: will-reapply saw the old value"), Mode), ValueAtWillReapply, FString(TEXT("7")));
			TestEqual(*FString::Printf(TEXT("[Mode%d] value change: reapply saw the new value"), Mode), ValueAtReapply, FString(TEXT("8")));
		}
		TestEqual(*FString::Printf(TEXT("[Mode%d] value change applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("8")));

		WillReapplyCount = 0;
		ReapplyCount = 0;
		ValueAtWillReapply.Reset();
		ValueAtReapply.Reset();
		ObservedCVar = TEXT("r.DPTest.Frag");
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("FragmentIncludes"), { TEXT("DPTest_Frag") });
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
			});
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain change: will-reapply"), Mode), WillReapplyCount, 1);
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain change: reapplied"), Mode), ReapplyCount, 1);
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain change: will-reapply saw the old value"), Mode), ValueAtWillReapply, FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain change: reapply saw the new value"), Mode), ValueAtReapply, FString(TEXT("3")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] chain change applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));

		DPManager.RestoreDefaultDeviceProfile();
	}

	return true;
}

/** A dynamic change to the matching rules replaces the matched fragments; a tagged fragment keeps its toggle. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeMatchingRulesChangeTest, "System.Engine.DeviceProfiles.CVarApplyMode.MatchingRulesDynamicConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeMatchingRulesChangeTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}
	if (IsFragmentSelectionForcedByCommandline())
	{
		AddInfo(TEXT("-DPFragments= replaces the matching rules' result, which this test drives"));
		return true;
	}

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestFragmentSelectionConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);

		GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestRules\",AppendFragments=\"DPTest_FragA,[DPTestTag]DPTest_Frag\")") });
		ApplyTestProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] matched fragment applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] unmatched fragment not applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));

		DPManager.ChangeTaggedFragmentState(TestFragmentTag, true);
		TestEqual(*FString::Printf(TEXT("[Mode%d] tagged fragment enabled"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));

		// the rule now selects B instead of A, without touching either fragment's section
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestRules\",AppendFragments=\"DPTest_FragB,[DPTestTag]DPTest_Frag\")") });
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
			});
		TestEqual(*FString::Printf(TEXT("[Mode%d] rules changed: replaced fragment removed"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] rules changed: newly matched fragment applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("30")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] rules changed: tagged fragment still enabled"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));

		DPManager.RestoreDefaultDeviceProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] restore: matched fragment's value cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] restore: tagged fragment's value cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));
	}

	return true;
}

/** When matched fragments set the same cvar, the later fragment in the rule's list wins. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeMatchedFragmentOrderTest, "System.Engine.DeviceProfiles.CVarApplyMode.MatchedFragmentOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeMatchedFragmentOrderTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}
	if (IsFragmentSelectionForcedByCommandline())
	{
		AddInfo(TEXT("-DPFragments= replaces the matching rules' result, which this test drives"));
		return true;
	}

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestFragmentSelectionConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);

		GConfig->Find(GDeviceProfilesIni)->SetArray(*TestFragmentASection, TEXT("CVars"), { TEXT("r.DPTest.Shared=10") });
		GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestRules\",AppendFragments=\"DPTest_FragA,DPTest_FragB\")") });
		ApplyTestProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] later matched fragment wins"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("30")));

		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestRules\",AppendFragments=\"DPTest_FragB,DPTest_FragA\")") });
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
			});
		TestEqual(*FString::Printf(TEXT("[Mode%d] rules reordered: later matched fragment wins"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("10")));

		DPManager.RestoreDefaultDeviceProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] restore: matched fragments' value cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));
	}

	return true;
}

/** A dynamic change deferred during ReapplyDeviceProfile is applied as its scope ends, inside the one Will/On pair the reapply sends. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeNestedReapplyDelegatesTest, "System.Engine.DeviceProfiles.CVarApplyMode.ReapplyDelegatesCoverDeferredDynamicConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeNestedReapplyDelegatesTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	int32 WillReapplyCount = 0;
	int32 ReapplyCount = 0;
	// the deferred change's cvar, read inside the delegates: unset at the outer will-reapply, applied by the outer reapply
	FString FragAtWillReapply;
	FString FragAtReapply;
	const FDelegateHandle WillReapplyHandle = DPManager.WillReapplyDeviceProfiles().AddLambda([&WillReapplyCount, &FragAtWillReapply]()
		{
			++WillReapplyCount;
			FragAtWillReapply = GetCVarStringValue(TEXT("r.DPTest.Frag"));
		});
	const FDelegateHandle ReapplyHandle = DPManager.OnReapplyDeviceProfiles().AddLambda([&ReapplyCount, &FragAtReapply]()
		{
			++ReapplyCount;
			FragAtReapply = GetCVarStringValue(TEXT("r.DPTest.Frag"));
		});
	ON_SCOPE_EXIT
	{
		DPManager.WillReapplyDeviceProfiles().Remove(WillReapplyHandle);
		DPManager.OnReapplyDeviceProfiles().Remove(ReapplyHandle);
	};

	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestAdditionConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyTestProfile();

		// the reapply's own cvar changes make a plugin-style change that adds the fragment; it is deferred until the
		// reapply's operation ends. The set of the profile's value, not the unset before it, so the reapply has already
		// read the chain the change alters.
		bool bRequested = false;
		const FDelegateHandle ChangeHandle = CVarDPTestPlain.AsVariable()->OnChangedDelegate().AddLambda([&bRequested](IConsoleVariable* Variable)
			{
				if (!bRequested && Variable->GetInt() == 7)
				{
					bRequested = true;
					UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
						[](FConfigModificationTracker* ChangeTracker)
						{
							GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("FragmentIncludes"), { TEXT("DPTest_Frag") });
							ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
						});
				}
			});
		ON_SCOPE_EXIT{ CVarDPTestPlain.AsVariable()->OnChangedDelegate().Remove(ChangeHandle); };

		WillReapplyCount = 0;
		ReapplyCount = 0;
		FragAtWillReapply.Reset();
		FragAtReapply.Reset();
		DPManager.ReapplyDeviceProfile();
		TestTrue(*FString::Printf(TEXT("[Mode%d] change requested during the reapply"), Mode), bRequested);
		TestEqual(*FString::Printf(TEXT("[Mode%d] one will-reapply"), Mode), WillReapplyCount, 1);
		TestEqual(*FString::Printf(TEXT("[Mode%d] one reapply"), Mode), ReapplyCount, 1);
		TestEqual(*FString::Printf(TEXT("[Mode%d] will-reapply ran before the deferred change"), Mode), FragAtWillReapply, FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] reapply ran after the deferred change"), Mode), FragAtReapply, FString(TEXT("3")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] deferred change applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] profile still applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));

		DPManager.RestoreDefaultDeviceProfile();
	}

	return true;
}

/** A will-reapply listener may change the override; the reapply then applies the selection in effect afterwards. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeListenerOverrideTest, "System.Engine.DeviceProfiles.CVarApplyMode.ReapplyListenerOverridesSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeListenerOverrideTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}
	if (IsFragmentSelectionForcedByCommandline())
	{
		AddInfo(TEXT("-DPFragments= replaces the matching rules' result, which this test drives"));
		return true;
	}

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestFragmentSelectionConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyTestProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] tagged fragment starts disabled"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));

		bool bOverridden = false;
		const FDelegateHandle WillReapplyHandle = DPManager.WillReapplyDeviceProfiles().AddLambda([&bOverridden, &DPManager]()
			{
				if (!bOverridden)
				{
					bOverridden = true;
					DPManager.SetOverrideDeviceProfile(DPManager.FindProfile(TestProfileName, true), UDeviceProfileManager::FragmentStringToFragmentProperties(TEXT("DPTest_FragA")));
				}
			});
		ON_SCOPE_EXIT{ DPManager.WillReapplyDeviceProfiles().Remove(WillReapplyHandle); };

		// the rules now select the fragment outright, which changes the chain and re-applies the profile
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestRules\",AppendFragments=\"DPTest_Frag\")") });
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
			});
		TestTrue(*FString::Printf(TEXT("[Mode%d] listener overrode the profile"), Mode), bOverridden);
		TestEqual(*FString::Printf(TEXT("[Mode%d] listener's explicit fragment applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] rule-matched fragment not applied over the explicit selection"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] profile applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));

		DPManager.RestoreDefaultDeviceProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] restore: explicit fragment's value cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("-1")));
	}

	return true;
}

/** A will-reapply listener may toggle a tagged fragment; the reapply applies the toggle rather than the selection matched before it ran. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeListenerToggleTest, "System.Engine.DeviceProfiles.CVarApplyMode.ReapplyListenerTogglesFragment",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeListenerToggleTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}
	if (IsFragmentSelectionForcedByCommandline())
	{
		AddInfo(TEXT("-DPFragments= replaces the matching rules' result, which this test drives"));
		return true;
	}

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestFragmentSelectionConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyTestProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] tagged fragment starts disabled"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));

		bool bToggled = false;
		const FDelegateHandle WillReapplyHandle = DPManager.WillReapplyDeviceProfiles().AddLambda([&bToggled, &DPManager]()
			{
				if (!bToggled)
				{
					bToggled = true;
					DPManager.ChangeTaggedFragmentState(TestFragmentTag, true);
				}
			});
		ON_SCOPE_EXIT{ DPManager.WillReapplyDeviceProfiles().Remove(WillReapplyHandle); };

		// the rules now add a fragment, which changes the chain and re-applies the profile
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestRules\",AppendFragments=\"DPTest_FragA,[DPTestTag]DPTest_Frag\")") });
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
			});
		TestTrue(*FString::Printf(TEXT("[Mode%d] listener toggled the fragment"), Mode), bToggled);
		TestEqual(*FString::Printf(TEXT("[Mode%d] newly matched fragment applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] listener's toggle kept"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] profile applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));

		DPManager.RestoreDefaultDeviceProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] restore: tagged fragment's value cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("-1")));
	}

	return true;
}

/** A will-reapply listener may change the matching rules; the reapply commits the selection those rules produce, not the one matched before it ran. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeListenerRulesTest, "System.Engine.DeviceProfiles.CVarApplyMode.ReapplyListenerChangesRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeListenerRulesTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}
	if (IsFragmentSelectionForcedByCommandline())
	{
		AddInfo(TEXT("-DPFragments= replaces the matching rules' result, which this test drives"));
		return true;
	}

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestFragmentSelectionConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyTestProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] fragment B's cvar starts unset"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));

		bool bRulesChanged = false;
		const FDelegateHandle WillReapplyHandle = DPManager.WillReapplyDeviceProfiles().AddLambda([&bRulesChanged]()
			{
				if (!bRulesChanged)
				{
					bRulesChanged = true;
					// notified while the outer change is processed, so the profile reconciliation for it is deferred
					UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
						[](FConfigModificationTracker* ChangeTracker)
						{
							GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestRules\",AppendFragments=\"DPTest_FragB\")") });
							ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
						});
				}
			});
		ON_SCOPE_EXIT{ DPManager.WillReapplyDeviceProfiles().Remove(WillReapplyHandle); };

		// the rules now add fragment A, which changes the chain and re-applies the profile; the listener replaces them with B
		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				GConfig->Find(GDeviceProfilesIni)->SetArray(*TestProfileSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestRules\",AppendFragments=\"DPTest_FragA\")") });
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestProfileSection);
			});
		TestTrue(*FString::Printf(TEXT("[Mode%d] listener changed the rules"), Mode), bRulesChanged);
		TestEqual(*FString::Printf(TEXT("[Mode%d] listener's rules' fragment applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("30")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] replaced rules' fragment not applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] profile applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));

		DPManager.RestoreDefaultDeviceProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] restore: fragment B's value cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("-1")));
	}

	return true;
}

/** A reapply a will-reapply listener requests runs inside the one Will/On pair of the reapply that notified it. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModeListenerReapplyTest, "System.Engine.DeviceProfiles.CVarApplyMode.ReapplyRequestedByListenerCoalesced",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModeListenerReapplyTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	int32 WillReapplyCount = 0;
	int32 ReapplyCount = 0;
	// the listener requests only during the reapply under test, not during the setup around it
	bool bArmed = false;
	const FDelegateHandle WillReapplyHandle = DPManager.WillReapplyDeviceProfiles().AddLambda([&WillReapplyCount, &bArmed, &DPManager]()
		{
			if (++WillReapplyCount == 1 && bArmed)
			{
				DPManager.ReapplyDeviceProfile();
			}
		});
	const FDelegateHandle ReapplyHandle = DPManager.OnReapplyDeviceProfiles().AddLambda([&ReapplyCount]() { ++ReapplyCount; });
	ON_SCOPE_EXIT
	{
		DPManager.WillReapplyDeviceProfiles().Remove(WillReapplyHandle);
		DPManager.OnReapplyDeviceProfiles().Remove(ReapplyHandle);
	};

	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestDeviceProfileConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyTestProfile();

		WillReapplyCount = 0;
		ReapplyCount = 0;
		bArmed = true;
		DPManager.ReapplyDeviceProfile();
		bArmed = false;
		TestEqual(*FString::Printf(TEXT("[Mode%d] one will-reapply"), Mode), WillReapplyCount, 1);
		TestEqual(*FString::Printf(TEXT("[Mode%d] one reapply"), Mode), ReapplyCount, 1);
		TestEqual(*FString::Printf(TEXT("[Mode%d] profile applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] fragment applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));

		DPManager.RestoreDefaultDeviceProfile();
	}

	return true;
}

/** A reapply an on-reapply listener requests runs after the pair that notified it and sends its own Will/On pair. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileCVarApplyModePostListenerReapplyTest, "System.Engine.DeviceProfiles.CVarApplyMode.ReapplyRequestedFromOnReapplyNotified",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileCVarApplyModePostListenerReapplyTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	int32 WillReapplyCount = 0;
	int32 ReapplyCount = 0;
	// the listener's reapply sends its own pair while the first pair's post-reapply broadcast is still running
	int32 WillReapplyCountAtRequest = -1;
	// the listener requests only during the reapply under test, not during the setup around it
	bool bArmed = false;
	const FDelegateHandle WillReapplyHandle = DPManager.WillReapplyDeviceProfiles().AddLambda([&WillReapplyCount]() { ++WillReapplyCount; });
	const FDelegateHandle ReapplyHandle = DPManager.OnReapplyDeviceProfiles().AddLambda([&ReapplyCount, &WillReapplyCount, &WillReapplyCountAtRequest, &bArmed, &DPManager]()
		{
			if (++ReapplyCount == 1 && bArmed)
			{
				WillReapplyCountAtRequest = WillReapplyCount;
				DPManager.ReapplyDeviceProfile();
			}
		});
	ON_SCOPE_EXIT
	{
		DPManager.WillReapplyDeviceProfiles().Remove(WillReapplyHandle);
		DPManager.OnReapplyDeviceProfiles().Remove(ReapplyHandle);
	};

	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedTestDeviceProfileConfig ConfigScope;
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyTestProfile();

		WillReapplyCount = 0;
		ReapplyCount = 0;
		WillReapplyCountAtRequest = -1;
		bArmed = true;
		DPManager.ReapplyDeviceProfile();
		bArmed = false;
		TestEqual(*FString::Printf(TEXT("[Mode%d] requested after the first pair's will-reapply"), Mode), WillReapplyCountAtRequest, 1);
		TestEqual(*FString::Printf(TEXT("[Mode%d] two will-reapplies"), Mode), WillReapplyCount, 2);
		TestEqual(*FString::Printf(TEXT("[Mode%d] two reapplies"), Mode), ReapplyCount, 2);
		TestEqual(*FString::Printf(TEXT("[Mode%d] profile applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] fragment applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));

		DPManager.RestoreDefaultDeviceProfile();
	}

	return true;
}

namespace
{
	const FString TestSelectorASection = TEXT("DPTest_SelectorA");
	const FString TestSelectorBSection = TEXT("DPTest_SelectorB");

	TArray<FString> GetFragmentNames(const TArray<FSelectedFragmentProperties>& Fragments)
	{
		TArray<FString> Names;
		for (const FSelectedFragmentProperties& Fragment : Fragments)
		{
			Names.Add(Fragment.Fragment);
		}
		return Names;
	}

	// Fixture for the shared-rule cases: the profile imports two selector sections. A sets a user variable that the
	// profile's own rule reads, so A's rules must run first; each selector and the profile append one fragment.
	struct FScopedTestImportedSelectorsConfig
	{
		FScopedTestImportedSelectorsConfig()
		{
			FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
			check(DeviceProfilesConfig != nullptr);

			DeviceProfilesConfig->SetArray(*TestProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=7") });
			DeviceProfilesConfig->SetArray(*TestProfileSection, TEXT("ImportFragmentSelectors"), { TestSelectorASection, TestSelectorBSection });
			DeviceProfilesConfig->SetArray(*TestProfileSection, TEXT("MatchingRules"),
				{ TEXT("(RuleName=\"DPTestOwn\",IfConditions=((Arg1=\"$(USR_DPTestTier)\",Operator=\"==\",Arg2=\"deferred\")),OnTrue=((AppendFragments=\"DPTest_Frag\")))") });
			SetSelectorARules(TEXT("DPTest_FragA"));
			DeviceProfilesConfig->SetArray(*TestSelectorBSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestSelectorB\",AppendFragments=\"DPTest_FragB\")") });
			DeviceProfilesConfig->SetArray(*TestFragmentSection, TEXT("CVars"), { TEXT("r.DPTest.Frag=3") });
			DeviceProfilesConfig->SetArray(*TestFragmentASection, TEXT("CVars"), { TEXT("r.DPTest.A=1") });
			DeviceProfilesConfig->SetArray(*TestFragmentBSection, TEXT("CVars"), { TEXT("r.DPTest.Shared=30") });
		}

		~FScopedTestImportedSelectorsConfig()
		{
			GConfig->EmptySection(*TestProfileSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestSelectorASection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestSelectorBSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestFragmentSection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestFragmentASection, GDeviceProfilesIni);
			GConfig->EmptySection(*TestFragmentBSection, GDeviceProfilesIni);
		}

		static void SetSelectorARules(const FString& AppendedFragment)
		{
			GConfig->Find(GDeviceProfilesIni)->SetArray(*TestSelectorASection, TEXT("MatchingRules"),
				{ FString::Printf(TEXT("(RuleName=\"DPTestSelectorA\",SetUserVar=\"USR_DPTestTier=deferred\",AppendFragments=\"%s\")"), *AppendedFragment) });
		}
	};
}

/** Imported selector sections' rules run in import order, before the profile's own, and share user variables with them. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileImportFragmentSelectorsMatchingTest, "System.Engine.DeviceProfiles.ImportFragmentSelectors.Matching",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileImportFragmentSelectorsMatchingTest::RunTest(const FString& Parameters)
{
	if (IsFragmentSelectionForcedByCommandline())
	{
		AddInfo(TEXT("-DPFragments= replaces the matching rules' result, which this test drives"));
		return true;
	}

	FScopedTestImportedSelectorsConfig ConfigScope;
	const TArray<FString> Matched = GetFragmentNames(UDeviceProfileManager::FindMatchingFragments(TestProfileName, GConfig));
	TestEqual(TEXT("imported rules first, in import order, then the profile's own"), FString::Join(Matched, TEXT(",")), FString(TEXT("DPTest_FragA,DPTest_FragB,DPTest_Frag")));

	return true;
}

/** Importing a section without MatchingRules warns once per profile and section, and the profile's own rules still match. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileImportFragmentSelectorsMissingSectionTest, "System.Engine.DeviceProfiles.ImportFragmentSelectors.MissingSection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileImportFragmentSelectorsMissingSectionTest::RunTest(const FString& Parameters)
{
	if (IsFragmentSelectionForcedByCommandline())
	{
		AddInfo(TEXT("-DPFragments= replaces the matching rules' result, which this test drives"));
		return true;
	}

	// the warning is remembered for the process, so each run imports a section no earlier run has
	const FString MissingSection = TEXT("DPTest_SelectorMissing_") + FGuid::NewGuid().ToString();
	FConfigFile* DeviceProfilesConfig = GConfig->Find(GDeviceProfilesIni);
	check(DeviceProfilesConfig != nullptr);
	DeviceProfilesConfig->SetArray(*TestProfileSection, TEXT("ImportFragmentSelectors"), { MissingSection });
	DeviceProfilesConfig->SetArray(*TestProfileSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestOwn\",AppendFragments=\"DPTest_FragA\")") });
	ON_SCOPE_EXIT
	{
		GConfig->EmptySection(*TestProfileSection, GDeviceProfilesIni);
	};

	AddExpectedMessagePlain(FString::Printf(TEXT("imports selector [%s], which has no MatchingRules"), *MissingSection), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		const TArray<FString> Matched = GetFragmentNames(UDeviceProfileManager::FindMatchingFragments(TestProfileName, GConfig));
		TestEqual(*FString::Printf(TEXT("[pass %d] profile's own rules still match"), Pass), FString::Join(Matched, TEXT(",")), FString(TEXT("DPTest_FragA")));
	}

	return true;
}

/**
 * In every apply mode, an imported selector's fragment applies with the profile, and a dynamic config change to the
 * selector section alone (not the profile's) re-matches the active profile's fragments.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileImportFragmentSelectorsApplyTest, "System.Engine.DeviceProfiles.ImportFragmentSelectors.ApplyAndDynamicUpdate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileImportFragmentSelectorsApplyTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}
	if (IsFragmentSelectionForcedByCommandline())
	{
		AddInfo(TEXT("-DPFragments= replaces the matching rules' result, which this test drives"));
		return true;
	}

	FScopedTestImportedSelectorsConfig ConfigScope;
	for (int32 Mode = 0; Mode <= 2; ++Mode)
	{
		FScopedCVarApplyMode ModeGuard(Mode);
		ApplyTestProfile();
		TestEqual(*FString::Printf(TEXT("[Mode%d] profile applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("7")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] imported selector's fragment applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] profile rule reading the imported user variable applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));

		UE::DynamicConfig::PerformDynamicConfig(FName(TEXT("DPTestDynamicLayer")),
			[](FConfigModificationTracker* ChangeTracker)
			{
				FScopedTestImportedSelectorsConfig::SetSelectorARules(TEXT("DPTest_FragB"));
				ChangeTracker->ModifiedSectionsPerBranch.FindOrAdd(FName(*GDeviceProfilesIni)).Add(TestSelectorASection);
			});
		TestEqual(*FString::Printf(TEXT("[Mode%d] fragment the selector no longer appends is cleaned"), Mode), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("-1")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] fragment the selector now appends is applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Shared")), FString(TEXT("30")));
		TestEqual(*FString::Printf(TEXT("[Mode%d] profile's own rule still applied"), Mode), GetCVarStringValue(TEXT("r.DPTest.Frag")), FString(TEXT("3")));

		FScopedTestImportedSelectorsConfig::SetSelectorARules(TEXT("DPTest_FragA"));
		UDeviceProfileManager::Get().RestoreDefaultDeviceProfile();
	}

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
		UDeviceProfileManager::ReconcilePendingDynamicConfigChangesForTesting();
		DPManager.RestorePreviewDeviceProfile(PreviewTestModeTag);
	};

	DPManager.SetPreviewDeviceProfile(PreviewProfile, PreviewTestModeTag);
	TestEqual(TEXT("cvar untouched by preview before the GFP layer exists"), CVar->GetInt(), -1);

	// GFP activation: only the other-platform branch changes, so nothing but the preview refresh can move the live cvar
	UE::DynamicConfig::PerformDynamicConfig(PreviewTestGFPTag, [EngineBranch](FConfigModificationTracker* ChangeTracker)
	{
		EngineBranch->AddDynamicLayerStringToHierarchy(PreviewTestGFPLayer, TEXT("[PluginCVars_HighPriority]\nr.DPTest.PreviewGFP=42\n"), PreviewTestGFPTag, DynamicLayerPriority::GameFeature, ChangeTracker);
	});
	TestEqual(TEXT("preview refresh deferred to the next tick after activation"), CVar->GetInt(), -1);
	UDeviceProfileManager::ReconcilePendingDynamicConfigChangesForTesting();
	TestEqual(TEXT("preview picked up the GFP value after activation"), CVar->GetInt(), 42);
	TestEqual(TEXT("GFP value applied at preview priority"), (uint32)(CVar->GetFlags() & ECVF_SetByMask), (uint32)ECVF_SetByPreview);

	// GFP deactivation, same calls FGameFeaturePluginState_Deactivating makes
	UE::DynamicConfig::PerformDynamicConfig(PreviewTestGFPTag, [](FConfigModificationTracker* ChangeTracker)
	{
		FConfigCacheIni::RemoveTagFromAllBranches(PreviewTestGFPTag, ChangeTracker);
		IConsoleManager::Get().UnsetAllConsoleVariablesWithTag(PreviewTestGFPTag);
	});
	UDeviceProfileManager::ReconcilePendingDynamicConfigChangesForTesting();
	TestEqual(TEXT("preview dropped the GFP value after deactivation"), CVar->GetInt(), -1);

	return true;
}

/**
 * A profile operation requested from a cvar callback while a preview is applied is rejected and the preview completes;
 * one requested from the preview-changed delegate, which runs after it, is accepted.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfilePreviewReentryTest, "System.Engine.DeviceProfiles.Preview.OperationsDuringPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfilePreviewReentryTest::RunTest(const FString& Parameters)
{
	const FName PlatformName(FPlatformProperties::IniPlatformName());
	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	IConsoleVariable* CVar = CVarDPTestPreviewGFP.AsVariable();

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

	AddExpectedMessagePlain(TEXT("ReapplyDeviceProfile ignored"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	FScopedTestPrecedenceConfig ConfigScope;
	ApplyProfileByName(TestNeutralProfileName);
	ApplyProfileByName(TestChildProfileName);

	// the preview sets the test cvar through a plugin layer, so its callback runs during the preview
	UE::DynamicConfig::PerformDynamicConfig(PreviewTestGFPTag, [EngineBranch](FConfigModificationTracker* ChangeTracker)
	{
		EngineBranch->AddDynamicLayerStringToHierarchy(PreviewTestGFPLayer, TEXT("[PluginCVars_HighPriority]\nr.DPTest.PreviewGFP=7\n"), PreviewTestGFPTag, DynamicLayerPriority::GameFeature, ChangeTracker);
	});
	ON_SCOPE_EXIT
	{
		UE::DynamicConfig::PerformDynamicConfig(PreviewTestGFPTag, [](FConfigModificationTracker* ChangeTracker)
		{
			FConfigCacheIni::RemoveTagFromAllBranches(PreviewTestGFPTag, ChangeTracker);
			IConsoleManager::Get().UnsetAllConsoleVariablesWithTag(PreviewTestGFPTag);
		});
		DPManager.RestorePreviewDeviceProfile(PreviewTestModeTag);
		DPManager.RestoreDefaultDeviceProfile();
	};

	int32 ReapplyCount = 0;
	const FDelegateHandle ReapplyCountHandle = DPManager.OnReapplyDeviceProfiles().AddLambda([&ReapplyCount]() { ++ReapplyCount; });
	ON_SCOPE_EXIT{ DPManager.OnReapplyDeviceProfiles().Remove(ReapplyCountHandle); };

	bool bRequestedFromCallback = false;
	const FDelegateHandle CallbackHandle = CVar->OnChangedDelegate().AddLambda([&bRequestedFromCallback](IConsoleVariable*)
		{
			if (!bRequestedFromCallback)
			{
				bRequestedFromCallback = true;
				UDeviceProfileManager::Get().ReapplyDeviceProfile();
			}
		});
	ON_SCOPE_EXIT{ CVar->OnChangedDelegate().Remove(CallbackHandle); };

	// the preview-changed delegate runs after the preview; the listener registered here switches the override once
	bool bRequestedFromDelegate = false;
	const FDelegateHandle PreviewChangedHandle = DPManager.OnPreviewDeviceProfileChanged().AddLambda([&bRequestedFromDelegate]()
		{
			if (!bRequestedFromDelegate)
			{
				bRequestedFromDelegate = true;
				UDeviceProfileManager& Manager = UDeviceProfileManager::Get();
				Manager.SetOverrideDeviceProfile(Manager.FindProfile(TestNeutralProfileName, false));
			}
		});
	ON_SCOPE_EXIT{ DPManager.OnPreviewDeviceProfileChanged().Remove(PreviewChangedHandle); };

	DPManager.SetPreviewDeviceProfile(PreviewProfile, PreviewTestModeTag);

	TestTrue(TEXT("preview applied the test cvar"), bRequestedFromCallback);
	TestEqual(TEXT("request from a preview callback: rejected"), ReapplyCount, 0);
	TestEqual(TEXT("preview completed: cvar at the plugin layer's value"), CVar->GetInt(), 7);
	TestTrue(TEXT("preview completed: previewed profile recorded"), DPManager.GetPreviewDeviceProfile() == PreviewProfile);
	TestTrue(TEXT("preview-changed delegate ran"), bRequestedFromDelegate);
	TestEqual(TEXT("request from the preview-changed delegate: accepted"), DPManager.GetActiveDeviceProfileName(), TestNeutralProfileName);

	return true;
}

/** In legacy mode an override profile held only by another platform's config has its fragments matched from that config. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeviceProfileOtherPlatformOverrideFragmentsTest, "System.Engine.DeviceProfiles.CVarApplyMode.OtherPlatformOverrideFragments",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeviceProfileOtherPlatformOverrideFragmentsTest::RunTest(const FString& Parameters)
{
	if (!GEngine)
	{
		return false;
	}
	if (IsFragmentSelectionForcedByCommandline())
	{
		AddInfo(TEXT("-DPFragments= replaces the matching rules' result, which this test drives"));
		return true;
	}

	// the host platform's other-platform config system stands in for another platform's; the profile exists only there
	FConfigCacheIni* PlatformConfig = FConfigCacheIni::ForPlatform(FName(FPlatformProperties::IniPlatformName()));
	FConfigFile* DeviceProfilesConfig = PlatformConfig != nullptr && PlatformConfig != GConfig ? PlatformConfig->Find(GDeviceProfilesIni) : nullptr;
	if (DeviceProfilesConfig == nullptr)
	{
		AddInfo(TEXT("The host platform's other-platform config system has no DeviceProfiles config to plant a profile in"));
		return true;
	}

	const FString OtherProfileName = TEXT("DPTest_Other");
	const FString OtherProfileSection = TEXT("DPTest_Other DeviceProfile");
	DeviceProfilesConfig->SetArray(*OtherProfileSection, TEXT("CVars"), { TEXT("r.DPTest.Plain=9") });
	DeviceProfilesConfig->SetArray(*OtherProfileSection, TEXT("MatchingRules"), { TEXT("(RuleName=\"DPTestRules\",AppendFragments=\"DPTest_FragA\")") });
	DeviceProfilesConfig->SetArray(*TestFragmentASection, TEXT("CVars"), { TEXT("r.DPTest.A=1") });
	ON_SCOPE_EXIT
	{
		PlatformConfig->EmptySection(*OtherProfileSection, GDeviceProfilesIni);
		PlatformConfig->EmptySection(*TestFragmentASection, GDeviceProfilesIni);
	};

	UDeviceProfileManager& DPManager = UDeviceProfileManager::Get();
	FScopedCVarApplyMode ModeGuard(0);
	DPManager.SetOverrideDeviceProfile(DPManager.FindProfile(OtherProfileName, true));
	TestEqual(TEXT("profile applied from the other config"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("9")));
	TestEqual(TEXT("fragment matched from the other config"), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("1")));

	DPManager.RestoreDefaultDeviceProfile();
	TestEqual(TEXT("restore: profile's value cleaned"), GetCVarStringValue(TEXT("r.DPTest.Plain")), FString(TEXT("-1")));
	TestEqual(TEXT("restore: fragment's value cleaned"), GetCVarStringValue(TEXT("r.DPTest.A")), FString(TEXT("-1")));

	return true;
}

#endif // ALLOW_OTHER_PLATFORM_CONFIG

#endif // WITH_DEV_AUTOMATION_TESTS

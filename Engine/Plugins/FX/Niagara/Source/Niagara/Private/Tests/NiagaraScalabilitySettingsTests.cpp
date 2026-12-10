// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "HAL/IConsoleManager.h"
#include "Misc/CoreMisc.h"
#include "Misc/App.h"
#include "NiagaraEffectType.h"
#include "NiagaraEmitter.h"
#include "NiagaraPlatformSet.h"
#include "NiagaraRuntimeTestWorld.h"
#include "NiagaraSettings.h"
#include "NiagaraSystem.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace NiagaraScalabilitySettingsTestsLocal
{
	/**
	 * The two quality levels the cases switch between. The expected entries follow from the masks built below, never from
	 * GetQualityLevel(), because editor preview overrides can change the level a platform set is judged at.
	 */
	constexpr int32 LevelA = 0;
	constexpr int32 LevelB = 1;

	const int32 MaskA = FNiagaraPlatformSet::CreateQualityLevelMask(LevelA);
	const int32 MaskB = FNiagaraPlatformSet::CreateQualityLevelMask(LevelB);

	/**
	 * Forces the Niagara quality level for the scope through the override the baker uses, and clears it on destruction.
	 * The override is process-wide, so the tests assume no other override is set while they run, as the baker does.
	 */
	class FScopedQualityLevel
	{
	public:
		explicit FScopedQualityLevel(int32 QualityLevel)
		{
			Set(QualityLevel);
		}

		~FScopedQualityLevel()
		{
			FNiagaraPlatformSet::ClearNiagaraQualityLevelOverride();
		}

		FScopedQualityLevel(const FScopedQualityLevel&) = delete;
		FScopedQualityLevel& operator=(const FScopedQualityLevel&) = delete;

		void Set(int32 QualityLevel)
		{
			FNiagaraPlatformSet::SetNiagaraQualityLevelOverride(QualityLevel);
		}
	};

	FNiagaraSystemScalabilitySettings MakeSystemEntry(int32 QualityMask, float MaxDistance, int32 MaxInstances)
	{
		FNiagaraSystemScalabilitySettings Entry;
		Entry.Platforms = FNiagaraPlatformSet(QualityMask);
		Entry.bCullByDistance = true;
		Entry.MaxDistance = MaxDistance;
		Entry.bCullMaxInstanceCount = true;
		Entry.MaxInstances = MaxInstances;
		return Entry;
	}

	FNiagaraEmitterScalabilitySettings MakeEmitterEntry(int32 QualityMask, float SpawnCountScale)
	{
		FNiagaraEmitterScalabilitySettings Entry;
		Entry.Platforms = FNiagaraPlatformSet(QualityMask);
		Entry.bScaleSpawnCount = true;
		Entry.SpawnCountScale = SpawnCountScale;
		return Entry;
	}

	UNiagaraEffectType* NewEffectType()
	{
		return NewObject<UNiagaraEffectType>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UNiagaraEffectType::StaticClass(), TEXT("NiagaraScalabilityTestEffectType")), RF_Transient);
	}

	/** Effect type with one system entry per level: the entry for level B comes second, so "take the first entry" is caught. */
	UNiagaraEffectType* NewTwoLevelEffectType()
	{
		UNiagaraEffectType* EffectType = NewEffectType();
		EffectType->SystemScalabilitySettings.Settings.Add(MakeSystemEntry(MaskA, 1000.0f, 3));
		EffectType->SystemScalabilitySettings.Settings.Add(MakeSystemEntry(MaskB, 2000.0f, 7));
		EffectType->EmitterScalabilitySettings.Settings.Add(MakeEmitterEntry(MaskA, 0.25f));
		EffectType->EmitterScalabilitySettings.Settings.Add(MakeEmitterEntry(MaskB, 0.75f));
		return EffectType;
	}
}

/**
 * Scalability settings resolution on transient effect types, systems and emitters: platform-set quality masks, the effect
 * type entry active at the current quality level, system and emitter overrides, and re-resolution when the quality level
 * console variable changes. Catches: effects that use another quality level's cost limits (wrong distance or instance caps,
 * wrong spawn scale) on a platform, which is silent in shipped builds. Pure data, so it runs without a renderer.
 */
BEGIN_DEFINE_SPEC(FNiagaraScalabilitySettingsSpec, "Niagara.Runtime.Scalability.Settings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool bLevelsAvailable = false;
END_DEFINE_SPEC(FNiagaraScalabilitySettingsSpec)

void FNiagaraScalabilitySettingsSpec::Define()
{
	using namespace NiagaraScalabilitySettingsTestsLocal;
	using namespace UE::Niagara::RuntimeTest;

	BeforeEach([this]()
	{
		bLevelsAvailable = false;
		// Quality refresh reinitializes all loaded systems; run these global-setting cases in isolated unattended automation.
		if (!IsRunningCommandlet() && !FApp::IsUnattended())
		{
			AddWarning(TEXT("Scalability settings tests require unattended automation or a commandlet to preserve live editor effects and quality overrides."));
			return;
		}
		// A platform set enabled for every level is active at a level only if the active device profile offers that level.
		const FNiagaraPlatformSet AllLevels(MaskA | MaskB);
		FScopedQualityLevel Quality(LevelA);
		const bool bAActive = AllLevels.IsActive();
		Quality.Set(LevelB);
		const bool bBActive = AllLevels.IsActive();
		bLevelsAvailable = GetDefault<UNiagaraSettings>()->QualityLevels.Num() > LevelB && bAActive && bBActive;
		if (!bLevelsAvailable)
		{
			AddWarning(TEXT("The active device profile does not offer both quality levels 0 and 1."));
		}
	});

	Describe("FNiagaraPlatformSet", [this]()
	{
		It("is active only when its quality mask holds the current quality level", [this]()
		{
			if (!bLevelsAvailable)
			{
				return;
			}
			const FNiagaraPlatformSet OnlyA(MaskA);
			const FNiagaraPlatformSet OnlyB(MaskB);

			FScopedQualityLevel Quality(LevelA);
			TestTrue(TEXT("At level 0 a set holding level 0 is active"), OnlyA.IsActive());
			TestFalse(TEXT("At level 0 a set holding only level 1 is inactive"), OnlyB.IsActive());

			Quality.Set(LevelB);
			TestFalse(TEXT("A quality change re-evaluates the set: at level 1 a set holding only level 0 is inactive"), OnlyA.IsActive());
			TestTrue(TEXT("A quality change re-evaluates the set: at level 1 a set holding level 1 is active"), OnlyB.IsActive());
		});

		It("reports per level whether it is enabled, and SetEnabledForEffectQuality changes only the given level", [this]()
		{
			if (!bLevelsAvailable)
			{
				return;
			}
			FNiagaraPlatformSet Set(MaskB);
			TestFalse(TEXT("IsEnabledForQualityLevel is false for a level outside the mask"), Set.IsEnabledForQualityLevel(LevelA));
			TestTrue(TEXT("IsEnabledForQualityLevel is true for a level in the mask"), Set.IsEnabledForQualityLevel(LevelB));
			TestFalse(TEXT("IsEffectQualityEnabled is false for a level outside the mask"), Set.IsEffectQualityEnabled(LevelA));
			TestTrue(TEXT("IsEffectQualityEnabled is true for a level in the mask"), Set.IsEffectQualityEnabled(LevelB));

			Set.SetEnabledForEffectQuality(LevelA, true);
			Set.SetEnabledForEffectQuality(LevelB, false);
			Set.OnChanged();
			TestTrue(TEXT("SetEnabledForEffectQuality(true) enables that level"), Set.IsEnabledForQualityLevel(LevelA));
			TestFalse(TEXT("SetEnabledForEffectQuality(false) disables that level"), Set.IsEnabledForQualityLevel(LevelB));
			TestEqual(TEXT("SetEnabledForEffectQuality touches only the given level's bit"), Set.QualityLevelMask, MaskA);
		});
	});

	Describe("Enable by platform set", [this]()
	{
		It("an emitter and a system are allowed by scalability only at quality levels in their platform set", [this]()
		{
			if (!bLevelsAvailable)
			{
				return;
			}
			TStrongObjectPtr<UNiagaraSystem> System(CreateTransientEmptySystem(0));
			System->GetScalabilityPlatformSet() = FNiagaraPlatformSet(MaskB);
			UNiagaraEmitter* Emitter = NewObject<UNiagaraEmitter>(System.Get(), NAME_None, RF_Transient);
			FVersionedNiagaraEmitterData* EmitterData = Emitter ? Emitter->GetLatestEmitterData() : nullptr;
			if (!TestNotNull(TEXT("Fixture: the emitter has version data"), EmitterData))
			{
				return;
			}
			EmitterData->Platforms = FNiagaraPlatformSet(MaskB);

			FScopedQualityLevel Quality(LevelA);
			TestFalse(TEXT("At a level outside its platform set the emitter is disabled by scalability"), EmitterData->IsAllowedByScalability());
			TestFalse(TEXT("At a level outside its platform set the system is disabled by scalability"), System->IsAllowedByScalability());

			Quality.Set(LevelB);
			TestTrue(TEXT("At a level in its platform set the emitter is allowed by scalability"), EmitterData->IsAllowedByScalability());
			TestTrue(TEXT("At a level in its platform set the system is allowed by scalability"), System->IsAllowedByScalability());

			System->MarkAsGarbage();
		});
	});

	Describe("UNiagaraEffectType", [this]()
	{
		It("resolves the system scalability entry whose platform set is active at the current level, not the first entry", [this]()
		{
			if (!bLevelsAvailable)
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewTwoLevelEffectType());

			FScopedQualityLevel Quality(LevelA);
			TestEqual(TEXT("At level 0 the level 0 entry's MaxDistance applies"), EffectType->GetActiveSystemScalabilitySettings().MaxDistance, 1000.0f);
			TestEqual(TEXT("At level 0 the level 0 entry's MaxInstances applies"), EffectType->GetActiveSystemScalabilitySettings().MaxInstances, 3);

			Quality.Set(LevelB);
			TestEqual(TEXT("At level 1 the second (level 1) entry's MaxDistance applies"), EffectType->GetActiveSystemScalabilitySettings().MaxDistance, 2000.0f);
			TestEqual(TEXT("At level 1 the second (level 1) entry's MaxInstances applies"), EffectType->GetActiveSystemScalabilitySettings().MaxInstances, 7);
		});

		It("resolves the emitter scalability entry whose platform set is active at the current level, not the first entry", [this]()
		{
			if (!bLevelsAvailable)
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewTwoLevelEffectType());

			FScopedQualityLevel Quality(LevelA);
			TestEqual(TEXT("At level 0 the level 0 emitter entry's SpawnCountScale applies"), EffectType->GetActiveEmitterScalabilitySettings().SpawnCountScale, 0.25f);

			Quality.Set(LevelB);
			TestEqual(TEXT("At level 1 the second (level 1) emitter entry's SpawnCountScale applies"), EffectType->GetActiveEmitterScalabilitySettings().SpawnCountScale, 0.75f);
		});
	});

	Describe("System and emitter overrides", [this]()
	{
		// The effect type has one entry for every level; the system override is active only at level 1.
		auto MakeOverriddenSystem = [](UNiagaraEffectType* EffectType)
		{
			EffectType->SystemScalabilitySettings.Settings.Add(MakeSystemEntry(MaskA | MaskB, 1000.0f, 5));
			EffectType->SystemScalabilitySettings.Settings.Last().bCullPerSystemMaxInstanceCount = true;
			EffectType->SystemScalabilitySettings.Settings.Last().MaxSystemInstances = 9;

			UNiagaraSystem* System = CreateTransientEmptySystem(0);
			System->SetEffectType(EffectType);

			FNiagaraSystemScalabilityOverride& Override = System->GetSystemScalabilityOverrides().Overrides.AddDefaulted_GetRef();
			Override.Platforms = FNiagaraPlatformSet(MaskB);
			Override.bOverrideDistanceSettings = true;
			Override.bCullByDistance = false;
			Override.MaxDistance = 4000.0f;
			// Values in groups the override does not enable; they must not reach the resolved settings.
			Override.bCullMaxInstanceCount = false;
			Override.MaxInstances = 50;
			Override.bCullPerSystemMaxInstanceCount = false;
			Override.MaxSystemInstances = 60;
			System->SetOverrideScalabilitySettings(true);
			return System;
		};

		It("a system override replaces only the field groups it enables", [this, MakeOverriddenSystem]()
		{
			if (!bLevelsAvailable)
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewEffectType());
			TStrongObjectPtr<UNiagaraSystem> System(MakeOverriddenSystem(EffectType.Get()));

			FScopedQualityLevel Quality(LevelB);
			System->UpdateScalability();
			const FNiagaraSystemScalabilitySettings& Settings = System->GetScalabilitySettings();
			TestEqual(TEXT("The overridden MaxDistance applies"), Settings.MaxDistance, 4000.0f);
			TestFalse(TEXT("The overridden bCullByDistance applies"), Settings.bCullByDistance != 0);
			TestEqual(TEXT("MaxInstances keeps the effect type's value: the instance count group is not overridden"), Settings.MaxInstances, 5);
			TestTrue(TEXT("bCullMaxInstanceCount keeps the effect type's value"), Settings.bCullMaxInstanceCount != 0);
			TestEqual(TEXT("MaxSystemInstances keeps the effect type's value: the per-system group is not overridden"), Settings.MaxSystemInstances, 9);
			TestTrue(TEXT("bCullPerSystemMaxInstanceCount keeps the effect type's value"), Settings.bCullPerSystemMaxInstanceCount != 0);

			System->MarkAsGarbage();
		});

		It("a system override whose platform set is inactive at the current level does not apply", [this, MakeOverriddenSystem]()
		{
			if (!bLevelsAvailable)
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewEffectType());
			TStrongObjectPtr<UNiagaraSystem> System(MakeOverriddenSystem(EffectType.Get()));

			FScopedQualityLevel Quality(LevelA);
			System->UpdateScalability();
			const FNiagaraSystemScalabilitySettings& Settings = System->GetScalabilitySettings();
			TestEqual(TEXT("At level 0 the effect type's MaxDistance applies, not the level 1 override's"), Settings.MaxDistance, 1000.0f);
			TestTrue(TEXT("At level 0 the effect type's bCullByDistance applies"), Settings.bCullByDistance != 0);

			System->MarkAsGarbage();
		});

		It("an emitter's spawn count scale comes from the active effect type entry, replaced by an active emitter override", [this]()
		{
			if (!bLevelsAvailable)
			{
				return;
			}
			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewEffectType());
			EffectType->EmitterScalabilitySettings.Settings.Add(MakeEmitterEntry(MaskA | MaskB, 0.25f));
			TStrongObjectPtr<UNiagaraSystem> System(CreateTransientEmptySystem(0));
			System->SetEffectType(EffectType.Get());
			UNiagaraEmitter* Emitter = NewObject<UNiagaraEmitter>(System.Get(), NAME_None, RF_Transient);
			FVersionedNiagaraEmitterData* EmitterData = Emitter ? Emitter->GetLatestEmitterData() : nullptr;
			if (!TestNotNull(TEXT("Fixture: the emitter has version data"), EmitterData))
			{
				return;
			}
			FNiagaraEmitterScalabilityOverride& Override = EmitterData->ScalabilityOverrides.Overrides.AddDefaulted_GetRef();
			Override.Platforms = FNiagaraPlatformSet(MaskB);
			Override.bOverrideSpawnCountScale = true;
			Override.bScaleSpawnCount = true;
			Override.SpawnCountScale = 0.5f;

			FScopedQualityLevel Quality(LevelA);
			Emitter->UpdateScalability();
			TestEqual(TEXT("At level 0 (override inactive) the effect type's SpawnCountScale applies"), EmitterData->GetScalabilitySettings().SpawnCountScale, 0.25f);

			Quality.Set(LevelB);
			Emitter->UpdateScalability();
			TestEqual(TEXT("At level 1 the active emitter override's SpawnCountScale applies"), EmitterData->GetScalabilitySettings().SpawnCountScale, 0.5f);
			TestTrue(TEXT("At level 1 the active emitter override's bScaleSpawnCount applies"), EmitterData->GetScalabilitySettings().bScaleSpawnCount != 0);

			System->MarkAsGarbage();
		});
	});

	Describe("Quality level console variable", [this]()
	{
		It("a change of the Niagara quality level console variable re-resolves a system's scalability settings without an explicit update", [this]()
		{
			if (!bLevelsAvailable)
			{
				return;
			}
			IConsoleVariable* QualityLevel = IConsoleManager::Get().FindConsoleVariable(TEXT("fx.Niagara.QualityLevel"));
			if (!TestNotNull(TEXT("Fixture: fx.Niagara.QualityLevel exists"), QualityLevel))
			{
				return;
			}
			// An override would hide the console variable, so none may be set; the scope above already cleared it.
			FNiagaraPlatformSet::ClearNiagaraQualityLevelOverride();

			TStrongObjectPtr<UNiagaraEffectType> EffectType(NewTwoLevelEffectType());
			TStrongObjectPtr<UNiagaraSystem> System(CreateTransientEmptySystem(0));
			System->SetEffectType(EffectType.Get());

			ON_SCOPE_EXIT
			{
				IConsoleManager::Get().CallAllConsoleVariableSinks();
			};
			FNiagaraScopedConsoleVariable QualityScope(TEXT("fx.Niagara.QualityLevel"), TEXT("0"));
			IConsoleManager::Get().CallAllConsoleVariableSinks();
			if (!TestEqual(TEXT("Fixture: fx.Niagara.QualityLevel takes the value 0"), QualityLevel->GetInt(), LevelA))
			{
				return;
			}
			TestEqual(TEXT("At fx.Niagara.QualityLevel 0 the system resolves the level 0 entry"), System->GetScalabilitySettings().MaxDistance, 1000.0f);

			QualityScope.Set(TEXT("1"));
			IConsoleManager::Get().CallAllConsoleVariableSinks();
			TestEqual(TEXT("Changing fx.Niagara.QualityLevel to 1 re-resolves the system to the level 1 entry"), System->GetScalabilitySettings().MaxDistance, 2000.0f);
			TestEqual(TEXT("Changing fx.Niagara.QualityLevel to 1 re-resolves the instance limit too"), System->GetScalabilitySettings().MaxInstances, 7);

			System->MarkAsGarbage();
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

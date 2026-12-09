// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "NiagaraComponentRendererProperties.h"
#include "NiagaraEffectType.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraPlatformSet.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemRuntimeRequirement.h"
#include "UObject/Package.h"

#define RUNTIME_REQUIREMENT_TEST_ROOT "Niagara.Runtime.SystemRequirements"

/**
 * Coverage for the cull proxy runtime requirement.
 *
 * Unlike the other two requirements, this one is not asked for by a renderer or a data interface - it is read off the
 * effect type's scalability settings, because UNiagaraCullProxyComponent stands in for a UNiagaraComponent and an owner
 * that has no component cannot be culled to one. What is worth pinning is that the scan reaches both sources of the
 * setting, and that it does not depend on which platform set happens to be resolved: the requirement decides which kind
 * of owner a system gets, and that is decided once, while the resolved settings move with quality level.
 */
namespace NiagaraSystemRuntimeRequirementTests
{

/**
 * Marks everything a test created as garbage when the test ends. They are transient and unrooted either way, but until
 * the next GC every TObjectIterator<UNiagaraSystem> - including FNiagaraSystemUpdateContext's - would still see them.
 */
struct FTestObjects
{
	~FTestObjects()
	{
		for (UObject* Object : Objects)
		{
			Object->MarkAsGarbage();
		}
	}

	template<typename TObject>
	TObject* Add(TObject* Object)
	{
		Objects.Add(Object);
		return Object;
	}

	TArray<UObject*> Objects;
};

/**
 * A system that reports its requirements rather than the safe fallback.
 *
 * GetRuntimeRequirements answers "All" until a system is fully loaded, and a freshly constructed one never is.
 * ResetToEmptySystem exists for exactly this - transient systems that have to bypass load-time work - and sets the
 * flag. It also clears the effect type, so it has to run before one is assigned.
 */
static UNiagaraSystem* CreateEmptyLoadedSystem(FTestObjects& TestObjects)
{
	UNiagaraSystem* System = TestObjects.Add(NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient));
	System->ResetToEmptySystem();
	return System;
}

/** An effect type whose single scalability entry either asks for a cull proxy or does not. */
static UNiagaraEffectType* CreateEffectType(FTestObjects& TestObjects, const ENiagaraCullProxyMode CullProxyMode, const FNiagaraPlatformSet& Platforms = FNiagaraPlatformSet())
{
	UNiagaraEffectType* EffectType = TestObjects.Add(NewObject<UNiagaraEffectType>(GetTransientPackage(), NAME_None, RF_Transient));

	FNiagaraSystemScalabilitySettings Settings;
	Settings.Platforms = Platforms;
	Settings.CullProxyMode = CullProxyMode;
	EffectType->SystemScalabilitySettings.Settings.Add(Settings);

	return EffectType;
}

/** A platform set enabled only at a quality level other than the current one, or unset if there is no other. */
static TOptional<FNiagaraPlatformSet> MakeInactivePlatformSet()
{
	// Every bit when the quality levels are unbounded, which is the default; GetMaxQualityLevel is INDEX_NONE then.
	const int32 AvailableQualityLevelMask = FNiagaraPlatformSet::GetAvailableQualityLevelMask();

	for (int32 QualityLevel = 0; QualityLevel < 31; ++QualityLevel)
	{
		const int32 QualityLevelMask = FNiagaraPlatformSet::CreateQualityLevelMask(QualityLevel);
		if ((AvailableQualityLevelMask & QualityLevelMask) == 0)
		{
			continue;
		}

		// Asked of the set rather than compared with GetQualityLevel: in the editor IsActive follows the scalability
		// preview's quality level and device profile overrides, which GetQualityLevel does not see.
		FNiagaraPlatformSet PlatformSet(QualityLevelMask);
		if (!PlatformSet.IsActive())
		{
			return PlatformSet;
		}
	}

	return {};
}

static bool RequiresCullProxy(const UNiagaraSystem& System)
{
	return EnumHasAnyFlags(System.GetRuntimeRequirements(), ENiagaraSystemRuntimeRequirement::CullProxy);
}

static bool RequiresAttachComponent(const UNiagaraSystem& System)
{
	return EnumHasAnyFlags(System.GetRuntimeRequirements(), ENiagaraSystemRuntimeRequirement::AttachComponent);
}

/**
 * An empty standard emitter on the system. Added directly rather than through AddEmitterHandle, which duplicates a
 * parent asset. PostEditChange stands in for the compile that would follow, which is what starts the system watching it.
 */
static UNiagaraEmitter* AddEmptyEmitter(FTestObjects& TestObjects, UNiagaraSystem& System)
{
	UNiagaraEmitter* Emitter = TestObjects.Add(NewObject<UNiagaraEmitter>(&System, NAME_None, RF_Transient));
	FNiagaraEmitterHandle EmitterHandle(*Emitter, Emitter->GetExposedVersion().VersionGuid);
	System.AddEmitterHandleDirect(EmitterHandle);
	System.PostEditChange();
	return Emitter;
}

/** A renderer that asks its owner for an attach component, the requirement a renderer edit can change. */
static UNiagaraComponentRendererProperties* AddComponentRenderer(FTestObjects& TestObjects, UNiagaraEmitter& Emitter)
{
	UNiagaraComponentRendererProperties* Renderer = TestObjects.Add(NewObject<UNiagaraComponentRendererProperties>(&Emitter, NAME_None, RF_Transient));
	Emitter.AddRenderer(Renderer, Emitter.GetExposedVersion().VersionGuid);
	return Renderer;
}

/** Counts OnRuntimeRequirementsChanged broadcasts for as long as it lives. */
struct FRequirementsChangedCounter
{
	explicit FRequirementsChangedCounter(UNiagaraSystem& InSystem)
		: System(InSystem)
	{
		Handle = System.OnRuntimeRequirementsChanged().AddLambda([this](UNiagaraSystem*) { ++Count; });
	}

	~FRequirementsChangedCounter()
	{
		System.OnRuntimeRequirementsChanged().Remove(Handle);
	}

	UNiagaraSystem& System;
	FDelegateHandle Handle;
	int32 Count = 0;
};

// SetEffectType, which is what recomputes the requirements here, is editor only.
constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

} // namespace NiagaraSystemRuntimeRequirementTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraRequirementsEmptySystemTest, RUNTIME_REQUIREMENT_TEST_ROOT ".EmptySystemRequiresNothing", NiagaraSystemRuntimeRequirementTests::TestFlags)
bool FNiagaraRequirementsEmptySystemTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraSystemRuntimeRequirementTests;

	// The baseline the direct host depends on: an asset that asks for nothing is allowed to be hosted without a
	// component at all. If this ever reports something, every asset falls back to the proxy actor.
	FTestObjects TestObjects;
	UNiagaraSystem* System = CreateEmptyLoadedSystem(TestObjects);

	TestEqual(TEXT("An empty system requires nothing of its owner"), System->GetRuntimeRequirements(), ENiagaraSystemRuntimeRequirement::None);
	TestTrue(TEXT("An owner that provides nothing can host it"), System->SupportsRuntimeRequirements(ENiagaraSystemRuntimeRequirement::None));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraRequirementsCullProxyFromEffectTypeTest, RUNTIME_REQUIREMENT_TEST_ROOT ".CullProxyFromEffectType", NiagaraSystemRuntimeRequirementTests::TestFlags)
bool FNiagaraRequirementsCullProxyFromEffectTypeTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraSystemRuntimeRequirementTests;

	FTestObjects TestObjects;
	UNiagaraSystem* System = CreateEmptyLoadedSystem(TestObjects);
	System->SetEffectType(CreateEffectType(TestObjects, ENiagaraCullProxyMode::None));
	TestFalse(TEXT("An effect type with no cull proxy asks for nothing"), RequiresCullProxy(*System));

	UNiagaraSystem* ProxySystem = CreateEmptyLoadedSystem(TestObjects);
	ProxySystem->SetEffectType(CreateEffectType(TestObjects, ENiagaraCullProxyMode::Instanced_Rendered));

	TestTrue(TEXT("An effect type that culls to a proxy requires one"), RequiresCullProxy(*ProxySystem));
	TestFalse(TEXT("An owner that provides nothing can no longer host it"), ProxySystem->SupportsRuntimeRequirements(ENiagaraSystemRuntimeRequirement::None));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraRequirementsCullProxyFromOverrideTest, RUNTIME_REQUIREMENT_TEST_ROOT ".CullProxyFromSystemOverride", NiagaraSystemRuntimeRequirementTests::TestFlags)
bool FNiagaraRequirementsCullProxyFromOverrideTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraSystemRuntimeRequirementTests;

	// A system can turn cull proxies on for itself without the effect type asking, so scanning only the effect type
	// would miss these. The override's platform set is left alone here; CullProxyIgnoresInactivePlatformSet covers an
	// override that is not active.
	FTestObjects TestObjects;
	UNiagaraSystem* System = CreateEmptyLoadedSystem(TestObjects);

	FNiagaraSystemScalabilityOverride Override;
	Override.bOverrideCullProxySettings = true;
	Override.CullProxyMode = ENiagaraCullProxyMode::Instanced_Rendered;

	System->SetOverrideScalabilitySettings(true);
	System->GetSystemScalabilityOverrides().Overrides.Add(Override);

	// Assigning a clean effect type is what triggers the recompute; the requirement has to come from the override.
	System->SetEffectType(CreateEffectType(TestObjects, ENiagaraCullProxyMode::None));

	TestTrue(TEXT("A system level cull proxy override requires a cull proxy"), RequiresCullProxy(*System));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraRequirementsCullProxyInactivePlatformSetTest, RUNTIME_REQUIREMENT_TEST_ROOT ".CullProxyIgnoresInactivePlatformSet", NiagaraSystemRuntimeRequirementTests::TestFlags)
bool FNiagaraRequirementsCullProxyInactivePlatformSetTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraSystemRuntimeRequirementTests;

	// The owner is chosen once, while the resolved settings move with quality level. A cull proxy configured only for a
	// quality level that is not current still has to be required, from either source; a scan of the resolved settings
	// would find nothing here.
	const TOptional<FNiagaraPlatformSet> InactivePlatforms = MakeInactivePlatformSet();
	if (!InactivePlatforms.IsSet())
	{
		AddInfo(TEXT("Only one quality level is available, so no platform set can be inactive; nothing to test."));
		return true;
	}

	if (!TestFalse(TEXT("The platform set is inactive at the current quality level"), InactivePlatforms->IsActive()))
	{
		return false;
	}

	FTestObjects TestObjects;

	UNiagaraSystem* EffectTypeSystem = CreateEmptyLoadedSystem(TestObjects);
	EffectTypeSystem->SetEffectType(CreateEffectType(TestObjects, ENiagaraCullProxyMode::Instanced_Rendered, InactivePlatforms.GetValue()));
	TestTrue(TEXT("An effect type entry for another quality level still requires a cull proxy"), RequiresCullProxy(*EffectTypeSystem));

	UNiagaraSystem* OverrideSystem = CreateEmptyLoadedSystem(TestObjects);

	FNiagaraSystemScalabilityOverride Override;
	Override.Platforms = InactivePlatforms.GetValue();
	Override.bOverrideCullProxySettings = true;
	Override.CullProxyMode = ENiagaraCullProxyMode::Instanced_Rendered;

	OverrideSystem->SetOverrideScalabilitySettings(true);
	OverrideSystem->GetSystemScalabilityOverrides().Overrides.Add(Override);
	OverrideSystem->SetEffectType(CreateEffectType(TestObjects, ENiagaraCullProxyMode::None));
	TestTrue(TEXT("An override for another quality level still requires a cull proxy"), RequiresCullProxy(*OverrideSystem));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraRequirementsLexToStringTest, RUNTIME_REQUIREMENT_TEST_ROOT ".LexToStringNamesCullProxy", NiagaraSystemRuntimeRequirementTests::TestFlags)
bool FNiagaraRequirementsLexToStringTest::RunTest(const FString& Parameters)
{
	// This string is the whole diagnostic for SceneGraph.ParticleSystem.DirectSimulation modes 0 and 1, which is how
	// anyone finds out why an asset fell back to the proxy actor. A requirement missing from it is invisible.
	TestEqual(TEXT("No requirements reads as none"), LexToString(ENiagaraSystemRuntimeRequirement::None), FString(TEXT("none")));
	TestTrue(TEXT("The cull proxy requirement is named"), LexToString(ENiagaraSystemRuntimeRequirement::CullProxy).Contains(TEXT("cull proxy")));

	const FString AllRequirementsString = LexToString(ENiagaraSystemRuntimeRequirement::All);
	TestTrue(TEXT("Every requirement is named when all are set"),
		AllRequirementsString.Contains(LexToString(ENiagaraSystemRuntimeRequirement::AttachComponent))
		&& AllRequirementsString.Contains(LexToString(ENiagaraSystemRuntimeRequirement::ComponentTick))
		&& AllRequirementsString.Contains(LexToString(ENiagaraSystemRuntimeRequirement::CullProxy)));

	return true;
}

/**
 * Renderer edits need no compile, so nothing used to recompute the requirements after one: an owner choosing its host
 * from them (particle_system_component) kept the answer from the last compile. The system now watches its emitters and
 * renderers and says when the requirements change.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraRequirementsRendererAddRemoveTest, RUNTIME_REQUIREMENT_TEST_ROOT ".RendererAddRemove", NiagaraSystemRuntimeRequirementTests::TestFlags)
bool FNiagaraRequirementsRendererAddRemoveTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraSystemRuntimeRequirementTests;

	FTestObjects TestObjects;
	UNiagaraSystem* System = CreateEmptyLoadedSystem(TestObjects);
	UNiagaraEmitter* Emitter = AddEmptyEmitter(TestObjects, *System);
	if (!TestFalse(TEXT("An emitter with no renderers asks for no attach component"), RequiresAttachComponent(*System)))
	{
		return false;
	}

	FRequirementsChangedCounter Counter(*System);

	UNiagaraComponentRendererProperties* Renderer = AddComponentRenderer(TestObjects, *Emitter);
	TestTrue(TEXT("Adding a component renderer requires an attach component"), RequiresAttachComponent(*System));
	TestEqual(TEXT("Adding it is announced once"), Counter.Count, 1);

	Emitter->RemoveRenderer(Renderer, Emitter->GetExposedVersion().VersionGuid);
	TestFalse(TEXT("Removing it drops the requirement"), RequiresAttachComponent(*System));
	TestEqual(TEXT("Removing it is announced once"), Counter.Count, 2);

	// No longer the system's, so its edits are not either.
	Renderer->SetIsEnabled(false);
	Renderer->SetIsEnabled(true);
	TestFalse(TEXT("A removed renderer's edits do not bring the requirement back"), RequiresAttachComponent(*System));
	TestEqual(TEXT("A removed renderer's edits are not announced"), Counter.Count, 2);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraRequirementsRendererEnableTest, RUNTIME_REQUIREMENT_TEST_ROOT ".RendererEnableToggle", NiagaraSystemRuntimeRequirementTests::TestFlags)
bool FNiagaraRequirementsRendererEnableTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraSystemRuntimeRequirementTests;

	// The stack's enable checkbox calls SetIsEnabled, with no PostEditChange behind it; only enabled renderers count.
	FTestObjects TestObjects;
	UNiagaraSystem* System = CreateEmptyLoadedSystem(TestObjects);
	UNiagaraEmitter* Emitter = AddEmptyEmitter(TestObjects, *System);
	UNiagaraComponentRendererProperties* Renderer = AddComponentRenderer(TestObjects, *Emitter);
	if (!TestTrue(TEXT("An enabled component renderer requires an attach component"), RequiresAttachComponent(*System)))
	{
		return false;
	}

	FRequirementsChangedCounter Counter(*System);

	Renderer->SetIsEnabled(false);
	TestFalse(TEXT("Disabling it drops the requirement"), RequiresAttachComponent(*System));
	TestEqual(TEXT("Disabling it is announced once"), Counter.Count, 1);

	// Disabled renderers are watched too, or enabling one would go unseen.
	Renderer->SetIsEnabled(true);
	TestTrue(TEXT("Enabling it again brings the requirement back"), RequiresAttachComponent(*System));
	TestEqual(TEXT("Enabling it is announced once"), Counter.Count, 2);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraRequirementsUnchangedEditTest, RUNTIME_REQUIREMENT_TEST_ROOT ".UnchangedEditIsNotAnnounced", NiagaraSystemRuntimeRequirementTests::TestFlags)
bool FNiagaraRequirementsUnchangedEditTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraSystemRuntimeRequirementTests;

	// Listeners may rebuild what they host on a broadcast, and renderer property edits arrive on every slider tick.
	FTestObjects TestObjects;
	UNiagaraSystem* System = CreateEmptyLoadedSystem(TestObjects);
	UNiagaraEmitter* Emitter = AddEmptyEmitter(TestObjects, *System);
	UNiagaraComponentRendererProperties* Renderer = AddComponentRenderer(TestObjects, *Emitter);

	FRequirementsChangedCounter Counter(*System);

	Renderer->PostEditChange();
	System->PostEditChange();
	TestTrue(TEXT("The requirement is unchanged"), RequiresAttachComponent(*System));
	TestEqual(TEXT("Edits that leave the requirements alone are not announced"), Counter.Count, 0);

	return true;
}

#undef RUNTIME_REQUIREMENT_TEST_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

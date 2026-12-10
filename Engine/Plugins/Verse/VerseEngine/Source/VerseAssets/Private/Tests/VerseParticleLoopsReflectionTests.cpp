// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_VERSE_COMPILER && WITH_EDITORONLY_DATA

#include "Assets/VerseParticleReflectionUtils.h"
#include "AssetRegistry/AssetData.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "ISolarisModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "Misc/ScopeExit.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseParticleLoopsReflectionTest,
	"System.Verse.ParticleSystem.LoopsInternalReflection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseParticleLoopsReflectionTest::RunTest(const FString& Parameters)
{
	UNiagaraSystem* TransientSystem = NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient);
	if (!TestNotNull(TEXT("transient Niagara system"), TransientSystem) || TransientSystem == nullptr)
	{
		return false;
	}

	// Default transient system has no emitters, so Auto resolves to Undefined.
	TransientSystem->SetPlaybackTypeMode(ENiagaraSystemPlaybackTypeMode::Auto);
	TestEqual(TEXT("empty transient system resolves to Undefined"),
		static_cast<uint8>(TransientSystem->GetPlaybackType()),
		static_cast<uint8>(ENiagaraSystemPlaybackType::Undefined));
	TestEqual(TEXT("Undefined playback type emits LoopsInternal = true"),
		FString(UTF8_TO_TCHAR(*verse::ParticleReflection::GetLoopsOverrideString(*TransientSystem))),
		FString(TEXT("LoopsInternal<override>:logic = true")));

	TransientSystem->SetPlaybackTypeMode(ENiagaraSystemPlaybackTypeMode::Continuous);
	TestEqual(TEXT("Continuous playback type emits LoopsInternal = true"),
		FString(UTF8_TO_TCHAR(*verse::ParticleReflection::GetLoopsOverrideString(*TransientSystem))),
		FString(TEXT("LoopsInternal<override>:logic = true")));

	TransientSystem->SetPlaybackTypeMode(ENiagaraSystemPlaybackTypeMode::OneShot);
	TestTrue(TEXT("OneShot playback type omits LoopsInternal override"),
		verse::ParticleReflection::GetLoopsOverrideString(*TransientSystem).IsEmpty());
	TransientSystem->MarkAsGarbage();

	// Also exercise full Solaris asset manifest generation when the VerseAssetTests fixture plugin is enabled.
	if (!IPluginManager::Get().FindEnabledPlugin(TEXT("VerseAssetTests")).IsValid())
	{
		return true;
	}

	FScopedCVar<bool> DisableParticleReflectionCache(TEXT("Verse.ParticleReflection.UseReflectionCache"), false);
	FScopedCVar<bool> DisableManifestDDC(TEXT("Valkyrie.EnableVerseAssetReflectionDDC"), false);

	UNiagaraSystem* System = LoadObject<UNiagaraSystem>(nullptr, TEXT("/VerseAssetTests/VFX/BasicNiagaraSystem.BasicNiagaraSystem"));
	if (!TestNotNull(TEXT("loaded BasicNiagaraSystem asset"), System) || System == nullptr)
	{
		return false;
	}
	System->EnsureFullyLoaded();

	const ENiagaraSystemPlaybackTypeMode SavedMode = System->GetPlaybackTypeMode();
	TArray<bool> SavedHandleEnabled;
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		SavedHandleEnabled.Add(Handle.GetIsEnabled());
	}
	ON_SCOPE_EXIT
	{
		TArray<FNiagaraEmitterHandle>& Handles = System->GetEmitterHandles();
		for (int32 Index = 0; Index < Handles.Num() && Index < SavedHandleEnabled.Num(); ++Index)
		{
			Handles[Index].SetIsEnabled(SavedHandleEnabled[Index], *System, true);
		}
		System->SetPlaybackTypeMode(SavedMode);
	};

	auto&& ReflectManifest = [&System]() -> TOptional<FString>
	{
		const FAssetData AssetData(System, FAssetData::ECreationFlags::SkipAssetRegistryTagsGathering);
		const TOptional<ISolarisModule::FAssetManifestResult> Result = ISolarisModule::Get().GenerateAssetManifest(AssetData);
		if (!Result.IsSet())
		{
			return {};
		}
		return FString(UTF8_TO_TCHAR(Result->Manifest.AsCString()));
	};

	for (FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		Handle.SetIsEnabled(false, *System, false);
	}
	System->SetPlaybackTypeMode(ENiagaraSystemPlaybackTypeMode::Auto);
	const TOptional<FString> UndefinedManifest = ReflectManifest();
	if (TestTrue(TEXT("manifest generated for Undefined system"), UndefinedManifest.IsSet()))
	{
		TestTrue(TEXT("Undefined manifest class derives particle_system_component"), UndefinedManifest->Contains(TEXT("(particle_system_component):")));
		TestTrue(TEXT("Undefined manifest class sets LoopsInternal = true"), UndefinedManifest->Contains(TEXT("LoopsInternal<override>:logic = true")));
	}

	System->SetPlaybackTypeMode(ENiagaraSystemPlaybackTypeMode::Continuous);
	const TOptional<FString> ContinuousManifest = ReflectManifest();
	if (TestTrue(TEXT("manifest generated for Continuous system"), ContinuousManifest.IsSet()))
	{
		TestTrue(TEXT("Continuous manifest class derives particle_system_component"), ContinuousManifest->Contains(TEXT("(particle_system_component):")));
		TestTrue(TEXT("Continuous manifest class sets LoopsInternal = true"), ContinuousManifest->Contains(TEXT("LoopsInternal<override>:logic = true")));
	}

	System->SetPlaybackTypeMode(ENiagaraSystemPlaybackTypeMode::OneShot);
	const TOptional<FString> OneShotManifest = ReflectManifest();
	if (TestTrue(TEXT("manifest generated for OneShot system"), OneShotManifest.IsSet()))
	{
		TestTrue(TEXT("OneShot manifest class derives particle_system_component"), OneShotManifest->Contains(TEXT("(particle_system_component):")));
		TestFalse(TEXT("OneShot manifest class omits LoopsInternal override"), OneShotManifest->Contains(TEXT("LoopsInternal<override>")));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_VERSE_COMPILER && WITH_EDITORONLY_DATA

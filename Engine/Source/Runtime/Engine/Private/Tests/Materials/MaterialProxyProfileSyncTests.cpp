// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/SpecularProfile.h"
#include "Engine/ToonProfile.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterfaceEngineData.h"
#include "Materials/MaterialProfileType.h"
#include "Materials/MaterialRenderProxy.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace MaterialProxyProfileSyncTests
{
	/** Reaches the protected function that sends an instance's profiles to its render proxy. */
	struct FInstanceSync : public UMaterialInstance
	{
		static void Run(UMaterialInstance& Instance)
		{
			(Instance.*(&FInstanceSync::PropagateDataToMaterialProxy))();
		}
	};
}

// One update of an instance sends the specular profiles that the material holds and the toon profiles that Engine's data holds. The render
// thread gets the settings as they were at the update, not as they are when it runs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialProxyProfileSyncTest,
	"System.Engine.Materials.ProxyProfileSync.InstanceSendsSpecularAndToonProfiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialProxyProfileSyncTest::RunTest(const FString& Parameters)
{
	using namespace MaterialProxyProfileSyncTests;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this process cannot render, so material instances have no render proxies."));
		return true;
	}

	TStrongObjectPtr<USpecularProfile> Specular(NewObject<USpecularProfile>(GetTransientPackage(), NAME_None, RF_Transient));
	TStrongObjectPtr<USpecularProfile> SpecularOverride(NewObject<USpecularProfile>(GetTransientPackage(), NAME_None, RF_Transient));
	TStrongObjectPtr<UToonProfile> Toon(NewObject<UToonProfile>(GetTransientPackage(), NAME_None, RF_Transient));
	Specular->Guid = FGuid::NewGuid();
	SpecularOverride->Guid = FGuid::NewGuid();
	Toon->Guid = FGuid::NewGuid();
	Specular->Settings.Format = ESpecularProfileFormat::HalfVector;
	SpecularOverride->Settings.Format = ESpecularProfileFormat::HalfVector;

	const FName ToonParameter(TEXT("TestToonProfile"));
	TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
	Material->SpecularProfiles.Add(Specular.Get());
	FDefaultToonProfileEntry& ToonEntry = Material->GetPartial<FMaterialInterfaceEngineData>().ToonProfiles.AddDefaulted_GetRef();
	ToonEntry.ToonProfile = Toon.Get();
	ToonEntry.ParameterName = ToonParameter;

	TStrongObjectPtr<UMaterialInstanceDynamic> Instance(UMaterialInstanceDynamic::Create(Material.Get(), GetTransientPackage()));
	Instance->bOverrideSpecularProfile = true;
	Instance->SpecularProfileOverride = SpecularOverride.Get();

	// A dynamic instance shares the proxy of its parent until it needs one of its own.
	Instance->InitializeRenderProxy();
	UTEST_TRUE(TEXT("The instance has a render proxy of its own"), Instance->GetInstanceRenderProxy() != nullptr);
	const FMaterialRenderProxy* Proxy = Instance->GetRenderProxy();

	// No frame renders inside this scope, so only the update below sees Substrate enabled.
	IConsoleVariable* Substrate = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Substrate"));
	UTEST_NOT_NULL(TEXT("r.Substrate exists"), Substrate);
	FlushRenderingCommands();
	Substrate->Set(1, ECVF_SetByCode);
	ON_SCOPE_EXIT
	{
		FlushRenderingCommands();
		Substrate->Unset(ECVF_SetByCode);
	};

	// Holds the render thread until the settings have changed. Without a render thread the commands run inside the update.
	FEventRef SettingsChanged(EEventMode::ManualReset);
	if (GIsThreadedRendering)
	{
		ENQUEUE_RENDER_COMMAND(WaitForChangedProfileSettings)(
			[&SettingsChanged](FRHICommandListImmediate&)
			{
				SettingsChanged->Wait();
			});
	}
	else
	{
		AddInfo(TEXT("No render thread: the settings are read during the update, so this run doesn't show that they are copied."));
	}
	FInstanceSync::Run(*Instance);
	Specular->Settings.Format = ESpecularProfileFormat::ViewLightVector;
	SpecularOverride->Settings.Format = ESpecularProfileFormat::ViewLightVector;
	SettingsChanged->Trigger();

	float SpecularId = 0.0f;
	float SpecularOverrideId = 0.0f;
	int32 SpecularSlot = INDEX_NONE;
	int32 SpecularOverrideSlot = INDEX_NONE;
	ENQUEUE_RENDER_COMMAND(ReadSpecularProfileIds)(
		[&, RootProfile = Specular.Get(), OverrideProfile = SpecularOverride.Get()](FRHICommandListImmediate&)
		{
			SpecularId = SpecularProfile::GetSpecularProfileId(RootProfile);
			SpecularOverrideId = SpecularProfile::GetSpecularProfileId(OverrideProfile);
			SpecularSlot = SpecularProfile::GetMaterialProfileType()->FindSlot(RootProfile);
			SpecularOverrideSlot = SpecularProfile::GetMaterialProfileType()->FindSlot(OverrideProfile);
		});
	FlushRenderingCommands();

	UTEST_EQUAL(TEXT("The proxy has the material's specular profile"), int32(Proxy->NumSpecularProfileRT()), 1);
	TestTrue(TEXT("It is the one the material holds"), Proxy->GetSpecularProfileRT(0).Profile == Specular.Get());
	TestTrue(TEXT("The proxy has the instance's specular override"), Proxy->GetSpecularProfileOverrideRT().Profile == SpecularOverride.Get());

	// The id of a half vector profile is negative, but so may be that of a profile without a slot.
	TestTrue(TEXT("The specular profile has a slot"), SpecularSlot > 0);
	TestTrue(TEXT("The specular override has a slot"), SpecularOverrideSlot > 0);
	TestTrue(TEXT("The specular profile has the settings from the update"), SpecularId < 0.0f);
	TestTrue(TEXT("The specular override has the settings from the update"), SpecularOverrideId < 0.0f);

	UTEST_EQUAL(TEXT("The proxy has the toon profile of Engine's data"), int32(Proxy->NumToonProfileRT()), 1);
	TestTrue(TEXT("It is the one the material's Engine data holds"), Proxy->GetToonProfileRT(0).Profile == Toon.Get());
	TestEqual(TEXT("It has the parameter name of the entry"), Proxy->GetToonProfileParameterNameRT(0), ToonParameter);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

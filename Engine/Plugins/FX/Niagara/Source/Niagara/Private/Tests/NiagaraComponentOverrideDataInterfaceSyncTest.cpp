// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/UnrealString.h"
#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"
#include "NiagaraVariant.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace NiagaraComponentPrivate
{
	bool& GetCookBehaviorForTestsOnThisThread();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraComponentOverrideDataInterfaceSyncNameTest, "System.Plugins.Niagara.Component.OverrideDataInterfaceNamedFromParameter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraComponentOverrideDataInterfaceSyncNameTest::RunTest(const FString& Parameters)
{
	UNiagaraSystem* System = NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient);
	System->ResetToEmptySystem();
	const FNiagaraVariable Parameter(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), FName("User.MyCurve"));
	System->GetExposedParameters().AddParameter(Parameter, true);

	// SetAsset runs SynchronizeWithSourceSystem, as the component's PostLoad does in a cook.
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Component->SetAsset(System);
	const FString DataInterfaceName = GetNameSafe(Component->GetOverrideParameters().GetDataInterface(Parameter));

	TestTrue(TEXT("The override data interface is named from its class and parameter"), DataInterfaceName.Equals(TEXT("NiagaraDataInterfaceCurve_User_MyCurve"), ESearchCase::CaseSensitive));
	Component->MarkAsGarbage();
	System->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraComponentOverrideDataInterfaceCookHeldNameTest, "System.Plugins.Niagara.Component.OverrideDataInterfaceTakesStaleHeldNameInCook", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraComponentOverrideDataInterfaceCookHeldNameTest::RunTest(const FString& Parameters)
{
	UNiagaraSystem* System = NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient);
	System->ResetToEmptySystem();
	const FNiagaraVariable Parameter(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), FName("User.MyCurve"));
	System->GetExposedParameters().AddParameter(Parameter, true);

	UNiagaraComponent* Component = NewObject<UNiagaraComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	// A stale data interface from an earlier sync, loaded with the component, holds the name.
	NewObject<UNiagaraDataInterfaceCurve>(Component, FName("NiagaraDataInterfaceCurve_User_MyCurve"));
	{
		TGuardValue<bool> CookBehaviorGuard(NiagaraComponentPrivate::GetCookBehaviorForTestsOnThisThread(), true);
		Component->SetAsset(System);
	}
	const FString DataInterfaceName = GetNameSafe(Component->GetOverrideParameters().GetDataInterface(Parameter));

	TestTrue(TEXT("In a cook the override data interface takes the name from a stale data interface"), DataInterfaceName.Equals(TEXT("NiagaraDataInterfaceCurve_User_MyCurve"), ESearchCase::CaseSensitive));
	Component->MarkAsGarbage();
	System->MarkAsGarbage();
	return true;
}

namespace NiagaraComponentLoadSyncTest
{
	/**
	 * Builds a Blueprint-like component template that overrides User.MyCurve with a single key of 42 and whose store holds a data
	 * interface flagged as loaded under a legacy name, then runs the template's PostLoad. Child templates in other packages resolve
	 * their data interface archetypes by that name, so PostLoad must leave the loaded object in the store holding the override value.
	 */
	static void RunLoadSync(FAutomationTestBase& Test, bool bCook)
	{
		UNiagaraSystem* System = NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient);
		System->ResetToEmptySystem();
		const FNiagaraVariable Parameter(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), FName("User.MyCurve"));
		System->GetExposedParameters().AddParameter(Parameter, true);

		UNiagaraComponent* Template = NewObject<UNiagaraComponent>(GetTransientPackage(), NAME_None, RF_Transient | RF_ArchetypeObject | RF_Public);
		const FName LoadedName("NiagaraDataInterfaceCurve_2");
		UNiagaraDataInterfaceCurve* LoadedDataInterface = NewObject<UNiagaraDataInterfaceCurve>(Template, LoadedName, RF_Public | RF_ArchetypeObject | RF_Transactional | RF_WasLoaded | RF_LoadCompleted);
		Template->SetAsset(System);

		UNiagaraDataInterfaceCurve* OverrideValue = NewObject<UNiagaraDataInterfaceCurve>(Template, FName("NiagaraDataInterfaceCurve_17"), RF_Public | RF_ArchetypeObject | RF_Transactional);
		OverrideValue->Curve.AddKey(0.0f, 42.0f);
		// A loaded curve's saved LUT matches its keys; without this the stale LUT fails the consistency ensure after CopyTo regenerates it.
		OverrideValue->UpdateLUT();
		Template->SetParameterOverride(Parameter, FNiagaraVariant(OverrideValue));
		OverrideValue->CopyTo(LoadedDataInterface);
		Template->GetOverrideParameters().SetDataInterface(LoadedDataInterface, Parameter);

		{
			TGuardValue<bool> CookBehaviorGuard(NiagaraComponentPrivate::GetCookBehaviorForTestsOnThisThread(), bCook);
			Template->SetFlags(RF_NeedPostLoad);
			Template->ConditionalPostLoad();
		}

		const bool bKeptLoadedDataInterface = StaticFindObjectFast(nullptr, Template, LoadedName) == LoadedDataInterface
			&& Template->GetOverrideParameters().GetDataInterface(Parameter) == LoadedDataInterface;
		Test.TestTrue(TEXT("PostLoad keeps the loaded store data interface under its name"), bKeptLoadedDataInterface);
		Test.TestTrue(TEXT("The loaded store data interface holds the override value"), LoadedDataInterface->Curve.GetNumKeys() == 1 && LoadedDataInterface->Curve.Eval(0.0f) == 42.0f);

		Template->MarkAsGarbage();
		System->MarkAsGarbage();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraComponentLoadSyncKeepsLoadedStoreTest, "System.Plugins.Niagara.Component.LoadSyncKeepsLoadedStoreDataInterface", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraComponentLoadSyncKeepsLoadedStoreTest::RunTest(const FString& Parameters)
{
	NiagaraComponentLoadSyncTest::RunLoadSync(*this, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraComponentLoadSyncKeepsLoadedStoreInCookTest, "System.Plugins.Niagara.Component.LoadSyncKeepsLoadedStoreDataInterfaceInCook", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraComponentLoadSyncKeepsLoadedStoreInCookTest::RunTest(const FString& Parameters)
{
	NiagaraComponentLoadSyncTest::RunLoadSync(*this, true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/Guid.h"
#include "NiagaraDeterministicIds.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraTypes.h"
#include "NiagaraVariableMetaData.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectThreadContext.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraScriptVariableGuidDerivedTest, "System.Plugins.Niagara.DeterministicIds.ScriptVariableGuidDerivedWhenUnset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraScriptVariableGuidDerivedTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::DeterministicIds;

	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraScriptVariableIdTest_%s"), *FGuid::NewGuid().ToString()));
	UNiagaraScriptVariable* ScriptVariable = NewObject<UNiagaraScriptVariable>(Package, FName("Variable"));
	{
		FLoadFixupScope LoadFixupScope(ELoadFixupSource::SavedData);
		ScriptVariable->Init(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("Module.Value")), FNiagaraVariableMetaData());
	}

	TestEqual(TEXT("A variable initialized by a load fix-up without a guid gets the stable guid"), ScriptVariable->Metadata.GetVariableGuid(), UNiagaraScriptVariable::GenerateStableGuid(ScriptVariable));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraScriptVariableLoadedChangeIdTest, "System.Plugins.Niagara.DeterministicIds.ScriptVariableLoadedWithoutChangeIdIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraScriptVariableLoadedChangeIdTest::RunTest(const FString& Parameters)
{
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraScriptVariableIdTest_%s"), *FGuid::NewGuid().ToString()));
	UNiagaraScriptVariable* ScriptVariable = NewObject<UNiagaraScriptVariable>(Package, FName("Variable"));
	ScriptVariable->Init(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("Module.Value")), FNiagaraVariableMetaData());
	auto LoadWithoutChangeId = [ScriptVariable]()
	{
		// ConditionalPostLoad does not set IsRoutingPostLoad; the loader's PostLoad loop does.
		TGuardValue<bool> RoutingPostLoadGuard(FUObjectThreadContext::Get().IsRoutingPostLoad, true);
		ScriptVariable->SetChangeId(FGuid());
		ScriptVariable->SetFlags(RF_NeedPostLoad);
		ScriptVariable->ConditionalPostLoad();
		return ScriptVariable->GetChangeId();
	};

	TestEqual(TEXT("A variable loaded without a ChangeId gets the same one every load"), LoadWithoutChangeId(), LoadWithoutChangeId());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

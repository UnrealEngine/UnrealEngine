// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/UnrealString.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraScript.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraScriptDataInterfaceNameTest, "System.Plugins.Niagara.DeterministicIds.ScriptDataInterfaceNameIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraScriptDataInterfaceNameTest::RunTest(const FString& Parameters)
{
	const FName ParameterName("User.MyCurve");
	const FName ExpectedName = UNiagaraDataInterface::MakeObjectNameForParameter(UNiagaraDataInterfaceCurve::StaticClass(), ParameterName);

	UNiagaraScript* Script = NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient);
	UNiagaraScript* OtherScript = NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient);
	UNiagaraDataInterfaceCurve* Source = NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient);

	UNiagaraDataInterface* FirstCopy = UNiagaraScript::CopyDataInterface(Source, Script, ParameterName);
	UNiagaraDataInterface* OtherScriptCopy = UNiagaraScript::CopyDataInterface(Source, OtherScript, ParameterName);
	TestNotNull(TEXT("The first copy was created"), FirstCopy);
	TestNotNull(TEXT("The other script's copy was created"), OtherScriptCopy);
	if (FirstCopy && OtherScriptCopy)
	{
		TestEqual(TEXT("A copy is named from its class and parameter"), FirstCopy->GetFName(), ExpectedName);
		TestEqual(TEXT("Copies of one parameter in different scripts get the same name, whatever was created before them"), OtherScriptCopy->GetFName(), ExpectedName);

		// The first copy stays in the script, as an earlier copy whose parameter sanitizes to the same name would.
		UNiagaraDataInterface* SecondCopy = UNiagaraScript::CopyDataInterface(Source, Script, ParameterName);
		TestNotNull(TEXT("The second copy was created"), SecondCopy);
		if (SecondCopy)
		{
			TestEqual(TEXT("A copy whose name is taken gets the first free numbered suffix"), SecondCopy->GetFName(), FName(*FString::Printf(TEXT("%s_2"), *ExpectedName.ToString())));
			TestEqual(TEXT("The object that held the name keeps it"), FirstCopy->GetFName(), ExpectedName);
			SecondCopy->MarkAsGarbage();
		}
	}

	if (FirstCopy)
	{
		FirstCopy->MarkAsGarbage();
	}
	if (OtherScriptCopy)
	{
		OtherScriptCopy->MarkAsGarbage();
	}
	Source->MarkAsGarbage();
	OtherScript->MarkAsGarbage();
	Script->MarkAsGarbage();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

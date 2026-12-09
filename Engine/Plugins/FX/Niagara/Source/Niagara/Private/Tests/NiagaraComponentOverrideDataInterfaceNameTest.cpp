// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/UnrealString.h"
#include "NiagaraDataInterface.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraOverrideDataInterfaceSanitizedNameTest, "System.Plugins.Niagara.Component.OverrideDataInterfaceNameSanitizingIsUnambiguous", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraOverrideDataInterfaceSanitizedNameTest::RunTest(const FString& Parameters)
{
	const UClass* Class = UObject::StaticClass();
	TestNotEqual(TEXT("Parameters that sanitize to the same characters get different names"), UNiagaraDataInterface::MakeObjectNameForParameter(Class, FName("User.My Mesh")), UNiagaraDataInterface::MakeObjectNameForParameter(Class, FName("User.My_Mesh")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraOverrideDataInterfaceCaseTest, "System.Plugins.Niagara.Component.OverrideDataInterfaceNameHashIgnoresCase", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraOverrideDataInterfaceCaseTest::RunTest(const FString& Parameters)
{
	// FName display case depends on which spelling a process registered first, so the hash must not see it.
	const UClass* Class = UObject::StaticClass();
	const FString Name = UNiagaraDataInterface::MakeObjectNameForParameter(Class, FName("User.My Mesh")).ToString();
	const FString CaseVariantName = UNiagaraDataInterface::MakeObjectNameForParameter(Class, FName("user.my mesh")).ToString();
	TestTrue(TEXT("Case variants get the same hash suffix"), Name.Right(8).Equals(CaseVariantName.Right(8), ESearchCase::CaseSensitive));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

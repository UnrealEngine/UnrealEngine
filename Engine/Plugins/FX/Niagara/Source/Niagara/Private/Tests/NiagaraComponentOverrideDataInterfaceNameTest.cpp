// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

namespace NiagaraComponentPrivate
{
	FName MakeDataInterfaceObjectName(const UClass* DataInterfaceClass, FName ParameterName);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraOverrideDataInterfaceSanitizedNameTest, "System.Plugins.Niagara.Component.OverrideDataInterfaceNameSanitizingIsUnambiguous", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraOverrideDataInterfaceSanitizedNameTest::RunTest(const FString& Parameters)
{
	using NiagaraComponentPrivate::MakeDataInterfaceObjectName;

	const UClass* Class = UObject::StaticClass();
	TestNotEqual(TEXT("Parameters that sanitize to the same characters get different names"), MakeDataInterfaceObjectName(Class, FName("User.My Mesh")), MakeDataInterfaceObjectName(Class, FName("User.My_Mesh")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraOverrideDataInterfaceCaseTest, "System.Plugins.Niagara.Component.OverrideDataInterfaceNameHashIgnoresCase", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraOverrideDataInterfaceCaseTest::RunTest(const FString& Parameters)
{
	using NiagaraComponentPrivate::MakeDataInterfaceObjectName;

	// FName display case depends on which spelling a process registered first, so the hash must not see it.
	const UClass* Class = UObject::StaticClass();
	const FString Name = MakeDataInterfaceObjectName(Class, FName("User.My Mesh")).ToString();
	const FString CaseVariantName = MakeDataInterfaceObjectName(Class, FName("user.my mesh")).ToString();
	TestTrue(TEXT("Case variants get the same hash suffix"), Name.Right(8).Equals(CaseVariantName.Right(8), ESearchCase::CaseSensitive));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

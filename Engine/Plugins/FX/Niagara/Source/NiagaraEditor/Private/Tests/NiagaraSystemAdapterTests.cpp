// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Math/Color.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "SystemAdapter/SystemAdapter.h"
#include "Templates/SharedPointer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace NiagaraSystemAdapterTests
{
	template<typename TValue>
	void TestUserParameterAdapter(
		FAutomationTestBase& Test,
		const TSharedRef<UE::Niagara::FSystemAdapter>& SystemAdapter,
		const TSharedRef<const UE::Niagara::FSystemAdapter>& SystemAdapterConst,
		FName ParameterName,
		const TValue& ExpectedValue)
	{
		const TSharedPtr<UE::Niagara::FUserParameterAdapter> ParameterAdapter = SystemAdapter->GetUserParameterByName(ParameterName);
		if (Test.TestTrue(TEXT("Parameter adapter exists"), ParameterAdapter.IsValid()))
		{
			TValue Value;
			if (Test.TestTrue(TEXT("Parameter adapter value is accessible"), ParameterAdapter->TryGetValue(Value)))
			{
				Test.TestEqual(TEXT("Parameter adapter value"), Value, ExpectedValue);
			}
		}

		const TSharedPtr<const UE::Niagara::FUserParameterAdapter> ParameterAdapterConst = SystemAdapterConst->GetUserParameterByName(ParameterName);
		if (Test.TestTrue(TEXT("Parameter adapter const exists"), ParameterAdapterConst.IsValid()))
		{
			TValue Value;
			if (Test.TestTrue(TEXT("Parameter adapter const value is accessible"), ParameterAdapterConst->TryGetValue(Value)))
			{
				Test.TestEqual(TEXT("Parameter adapter const value"), Value, ExpectedValue);
			}
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraSystemAdapterUserParametersTest, "Niagara.Editor.SystemAdapter.UserParameters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraSystemAdapterUserParametersTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UNiagaraSystem> System(NewObject<UNiagaraSystem>(GetTransientPackage()));
	FNiagaraUserRedirectionParameterStore& Store = System->GetExposedParameters();
	TestTrue(TEXT("Bool parameter added"), Store.SetParameterValue(FNiagaraBool(true), FNiagaraVariable(FNiagaraTypeDefinition::GetBoolDef(), "User.MyBool"), true));
	TestTrue(TEXT("Int parameter added"), Store.SetParameterValue(int32(10), FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), "User.MyInt"), true));
	TestTrue(TEXT("Float parameter added"), Store.SetParameterValue(20.0f, FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), "User.MyFloat"), true));
	TestTrue(TEXT("Vector2 parameter added"), Store.SetParameterValue(FVector2f(30.0f, 40.0f), FNiagaraVariable(FNiagaraTypeDefinition::GetVec2Def(), "User.MyVec2"), true));
	TestTrue(TEXT("Vector3 parameter added"), Store.SetParameterValue(FVector3f(50.0f, 60.0f, 70.0f), FNiagaraVariable(FNiagaraTypeDefinition::GetVec3Def(), "User.MyVec3"), true));
	TestTrue(TEXT("Vector4 parameter added"), Store.SetParameterValue(FVector4f(80.0f, 90.0f, 100.0f, 110.0f), FNiagaraVariable(FNiagaraTypeDefinition::GetVec4Def(), "User.MyVec4"), true));
	TestTrue(TEXT("Position parameter added"), Store.SetPositionParameterValue(FVector(120.0, 130.0, 140.0), "User.MyPosition", true));
	TestTrue(TEXT("Color parameter added"), Store.SetParameterValue(FLinearColor(150.0f, 160.0f, 170.0f, 180.0f), FNiagaraVariable(FNiagaraTypeDefinition::GetColorDef(), "User.MyColor"), true));
	TestTrue(TEXT("Quaternion parameter added"), Store.SetParameterValue(FQuat4f(190.0f, 200.0f, 210.0f, 220.0f), FNiagaraVariable(FNiagaraTypeDefinition::GetQuatDef(), "User.MyQuat"), true));
	if (HasAnyErrors())
	{
		return false;
	}

	const TSharedRef<UE::Niagara::FSystemAdapter> SystemAdapter = UE::Niagara::FSystemAdapter::Create(System.Get());
	const TSharedRef<const UE::Niagara::FSystemAdapter> SystemAdapterConst = UE::Niagara::FSystemAdapter::CreateConst(System.Get());
	using NiagaraSystemAdapterTests::TestUserParameterAdapter;
	TestUserParameterAdapter(*this, SystemAdapter, SystemAdapterConst, "MyBool", true);
	TestUserParameterAdapter(*this, SystemAdapter, SystemAdapterConst, "MyInt", int32(10));
	TestUserParameterAdapter(*this, SystemAdapter, SystemAdapterConst, "MyFloat", 20.0f);
	TestUserParameterAdapter(*this, SystemAdapter, SystemAdapterConst, "MyVec2", FVector2f(30.0f, 40.0f));
	TestUserParameterAdapter(*this, SystemAdapter, SystemAdapterConst, "MyVec3", FVector3f(50.0f, 60.0f, 70.0f));
	TestUserParameterAdapter(*this, SystemAdapter, SystemAdapterConst, "MyVec4", FVector4f(80.0f, 90.0f, 100.0f, 110.0f));
	TestUserParameterAdapter(*this, SystemAdapter, SystemAdapterConst, "MyPosition", FVector(120.0, 130.0, 140.0));
	TestUserParameterAdapter(*this, SystemAdapter, SystemAdapterConst, "MyColor", FLinearColor(150.0f, 160.0f, 170.0f, 180.0f));
	TestUserParameterAdapter(*this, SystemAdapter, SystemAdapterConst, "MyQuat", FQuat4f(190.0f, 200.0f, 210.0f, 220.0f));
	return !HasAnyErrors();
}

#endif

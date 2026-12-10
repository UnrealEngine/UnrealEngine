// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Niagara::ComponentUserParameterTests
{
	static const FName FloatName(TEXT("TestFloat"));
	static const FName IntName(TEXT("TestInt"));
	static const FName BoolName(TEXT("TestBool"));
	static const FName Vec2Name(TEXT("TestVec2"));
	static const FName Vec3Name(TEXT("TestVec3"));
	static const FName Vec4Name(TEXT("TestVec4"));
	static const FName PositionName(TEXT("TestPosition"));
	static const FName ColorName(TEXT("TestColor"));
	static const FName QuatName(TEXT("TestQuat"));
	static const FName MatrixName(TEXT("TestMatrix"));
	static const FName ObjectName(TEXT("TestObject"));
	static const FName UnknownName(TEXT("NotAParameter"));

	static FNiagaraVariable UserVar(const FNiagaraTypeDefinition& Type, FName ShortName)
	{
		return FNiagaraVariable(Type, FName(*(TEXT("User.") + ShortName.ToString())));
	}

	static FMatrix MakeMatrix(float Base)
	{
		FMatrix Value;
		for (int32 Row = 0; Row < 4; ++Row)
		{
			for (int32 Column = 0; Column < 4; ++Column)
			{
				Value.M[Row][Column] = Base + float(Row * 4 + Column);
			}
		}
		return Value;
	}

	/** One value per exposed parameter type. Every value is exact in single precision except the position, which needs double. */
	struct FUserValues
	{
		float Float;
		int32 Int;
		bool bBool;
		FVector2D Vec2;
		FVector Vec3;
		FVector4 Vec4;
		FVector Position;
		FLinearColor Color;
		FQuat Quat;
		FMatrix Matrix;
	};

	static const FUserValues AssetDefaults = { 1.5f, 7, true, FVector2D(1.0, 2.0), FVector(3.0, 4.0, 5.0), FVector4(6.0, 7.0, 8.0, 9.0),
		FVector(123456789.25, -2.5, 0.75), FLinearColor(0.25f, 0.5f, 0.75f, 1.0f), FQuat(0.5, 0.5, 0.5, 0.5), MakeMatrix(10.0f) };

	static const FUserValues SetValues = { -8.25f, -42, false, FVector2D(-1.5, 0.5), FVector(-3.5, 0.125, 99.0), FVector4(-6.0, 0.5, 1.0, -2.0),
		FVector(-987654321.5, 4.0, -0.25), FLinearColor(1.0f, 0.0f, 0.5f, 0.25f), FQuat(0.0, 0.0, 0.0, 1.0), MakeMatrix(-20.0f) };

	/** A transient system exposing one user parameter of each type, seeded with Defaults. */
	static UNiagaraSystem* CreateSystem(const FUserValues& Defaults, UObject* DefaultObject)
	{
		UNiagaraSystem* System = NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient);
		System->ResetToEmptySystem();
		FNiagaraUserRedirectionParameterStore& Exposed = System->GetExposedParameters();
		Exposed.SetParameterValue(Defaults.Float, UserVar(FNiagaraTypeDefinition::GetFloatDef(), FloatName), true);
		Exposed.SetParameterValue(Defaults.Int, UserVar(FNiagaraTypeDefinition::GetIntDef(), IntName), true);
		Exposed.SetParameterValue(FNiagaraBool(Defaults.bBool), UserVar(FNiagaraTypeDefinition::GetBoolDef(), BoolName), true);
		Exposed.SetParameterValue(FVector2f(Defaults.Vec2), UserVar(FNiagaraTypeDefinition::GetVec2Def(), Vec2Name), true);
		Exposed.SetParameterValue(FVector3f(Defaults.Vec3), UserVar(FNiagaraTypeDefinition::GetVec3Def(), Vec3Name), true);
		Exposed.SetParameterValue(FVector4f(Defaults.Vec4), UserVar(FNiagaraTypeDefinition::GetVec4Def(), Vec4Name), true);
		Exposed.SetPositionParameterValue(Defaults.Position, PositionName, true);
		Exposed.SetParameterValue(Defaults.Color, UserVar(FNiagaraTypeDefinition::GetColorDef(), ColorName), true);
		Exposed.SetParameterValue(FQuat4f(Defaults.Quat), UserVar(FNiagaraTypeDefinition::GetQuatDef(), QuatName), true);
		Exposed.SetParameterValue(FMatrix44f(Defaults.Matrix), UserVar(FNiagaraTypeDefinition::GetMatrix4Def(), MatrixName), true);
		const FNiagaraVariable ObjectVar = UserVar(FNiagaraTypeDefinition::GetUObjectDef(), ObjectName);
		Exposed.AddParameter(ObjectVar, false);
		Exposed.SetUObject(DefaultObject, ObjectVar);
		return System;
	}

	static constexpr int32 NumExposedParameters = 11;
}

BEGIN_DEFINE_SPEC(FNiagaraComponentUserParameterSpec, "Niagara.Runtime.Component.UserParameters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UObject> DefaultObject;
	TStrongObjectPtr<UObject> SetObject;
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UNiagaraComponent> Component;

	void TestValues(const FString& What, const UE::Niagara::ComponentUserParameterTests::FUserValues& Expected, UObject* ExpectedObject);
END_DEFINE_SPEC(FNiagaraComponentUserParameterSpec)

void FNiagaraComponentUserParameterSpec::TestValues(const FString& What, const UE::Niagara::ComponentUserParameterTests::FUserValues& Expected, UObject* ExpectedObject)
{
	using namespace UE::Niagara::ComponentUserParameterTests;

	bool bIsValid = false;
	const float Float = Component->GetVariableFloat(FloatName, bIsValid);
	TestTrue(What + TEXT(": float is valid"), bIsValid);
	TestEqual(What + TEXT(": float value"), Float, Expected.Float);

	const int32 Int = Component->GetVariableInt(IntName, bIsValid);
	TestTrue(What + TEXT(": int is valid"), bIsValid);
	TestEqual(What + TEXT(": int value"), Int, Expected.Int);

	const bool bBool = Component->GetVariableBool(BoolName, bIsValid);
	TestTrue(What + TEXT(": bool is valid"), bIsValid);
	TestEqual(What + TEXT(": bool value"), bBool, Expected.bBool);

	const FVector2D Vec2 = Component->GetVariableVec2(Vec2Name, bIsValid);
	TestTrue(What + TEXT(": vec2 is valid"), bIsValid);
	TestEqual(What + TEXT(": vec2 value"), Vec2, Expected.Vec2);

	const FVector Vec3 = Component->GetVariableVec3(Vec3Name, bIsValid);
	TestTrue(What + TEXT(": vec3 is valid"), bIsValid);
	TestEqual(What + TEXT(": vec3 value"), Vec3, Expected.Vec3);

	const FVector4 Vec4 = Component->GetVariableVec4(Vec4Name, bIsValid);
	TestTrue(What + TEXT(": vec4 is valid"), bIsValid);
	TestEqual(What + TEXT(": vec4 value"), Vec4, Expected.Vec4);

	const FVector Position = Component->GetVariablePosition(PositionName, bIsValid);
	TestTrue(What + TEXT(": position is valid"), bIsValid);
	TestTrue(What + TEXT(": position keeps exact double components"), Position.X == Expected.Position.X && Position.Y == Expected.Position.Y && Position.Z == Expected.Position.Z);

	const FLinearColor Color = Component->GetVariableColor(ColorName, bIsValid);
	TestTrue(What + TEXT(": color is valid"), bIsValid);
	TestEqual(What + TEXT(": color value"), Color, Expected.Color);

	const FQuat Quat = Component->GetVariableQuat(QuatName, bIsValid);
	TestTrue(What + TEXT(": quat is valid"), bIsValid);
	TestTrue(What + TEXT(": quat value"), Quat.X == Expected.Quat.X && Quat.Y == Expected.Quat.Y && Quat.Z == Expected.Quat.Z && Quat.W == Expected.Quat.W);

	const FMatrix Matrix = Component->GetVariableMatrix(MatrixName, bIsValid);
	TestTrue(What + TEXT(": matrix is valid"), bIsValid);
	for (int32 Row = 0; Row < 4; ++Row)
	{
		for (int32 Column = 0; Column < 4; ++Column)
		{
			TestTrue(FString::Printf(TEXT("%s: matrix [%d][%d] value"), *What, Row, Column), Matrix.M[Row][Column] == Expected.Matrix.M[Row][Column]);
		}
	}

	const UObject* Object = Component->GetOverrideParameters().GetUObject(UserVar(FNiagaraTypeDefinition::GetUObjectDef(), ObjectName));
	TestTrue(What + TEXT(": object value"), Object == ExpectedObject);
}

void FNiagaraComponentUserParameterSpec::Define()
{
	using namespace UE::Niagara::ComponentUserParameterTests;

	BeforeEach([this]()
	{
		DefaultObject.Reset(NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient));
		SetObject.Reset(NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient));
		System.Reset(CreateSystem(AssetDefaults, DefaultObject.Get()));
		// The component is never registered or activated, so every call goes straight to its override store.
		Component.Reset(NewObject<UNiagaraComponent>(GetTransientPackage(), NAME_None, RF_Transient));
		Component->SetAsset(System.Get());
	});

	AfterEach([this]()
	{
		Component->MarkAsGarbage();
		System->MarkAsGarbage();
		DefaultObject->MarkAsGarbage();
		SetObject->MarkAsGarbage();
		Component.Reset();
		System.Reset();
		DefaultObject.Reset();
		SetObject.Reset();
	});

	Describe(TEXT("Getters"), [this]()
	{
		It(TEXT("read every exposed parameter's asset default"), [this]()
		{
			TestValues(TEXT("Asset defaults"), AssetDefaults, DefaultObject.Get());
			TestEqual(TEXT("The override store holds exactly the exposed parameters"), Component->GetOverrideParameters().Num(), NumExposedParameters);
		});

		It(TEXT("report an unknown name as invalid with the type's default"), [this]()
		{
			bool bIsValid = true;
			TestEqual(TEXT("Unknown float reads zero"), Component->GetVariableFloat(UnknownName, bIsValid), 0.0f);
			TestFalse(TEXT("Unknown float is invalid"), bIsValid);
			bIsValid = true;
			TestEqual(TEXT("Unknown int reads zero"), Component->GetVariableInt(UnknownName, bIsValid), 0);
			TestFalse(TEXT("Unknown int is invalid"), bIsValid);
			bIsValid = true;
			TestFalse(TEXT("Unknown bool reads false"), Component->GetVariableBool(UnknownName, bIsValid));
			TestFalse(TEXT("Unknown bool is invalid"), bIsValid);
			bIsValid = true;
			TestEqual(TEXT("Unknown vec2 reads zero"), Component->GetVariableVec2(UnknownName, bIsValid), FVector2D::ZeroVector);
			TestFalse(TEXT("Unknown vec2 is invalid"), bIsValid);
			bIsValid = true;
			TestEqual(TEXT("Unknown vec3 reads zero"), Component->GetVariableVec3(UnknownName, bIsValid), FVector::ZeroVector);
			TestFalse(TEXT("Unknown vec3 is invalid"), bIsValid);
			bIsValid = true;
			TestEqual(TEXT("Unknown vec4 reads zero"), Component->GetVariableVec4(UnknownName, bIsValid), FVector4(0.0, 0.0, 0.0, 0.0));
			TestFalse(TEXT("Unknown vec4 is invalid"), bIsValid);
			bIsValid = true;
			TestEqual(TEXT("Unknown position reads zero"), Component->GetVariablePosition(UnknownName, bIsValid), FVector::ZeroVector);
			TestFalse(TEXT("Unknown position is invalid"), bIsValid);
			// Colour, quaternion and matrix getters fall back to their identity values rather than zero.
			bIsValid = true;
			TestEqual(TEXT("Unknown color reads white"), Component->GetVariableColor(UnknownName, bIsValid), FLinearColor::White);
			TestFalse(TEXT("Unknown color is invalid"), bIsValid);
			bIsValid = true;
			TestTrue(TEXT("Unknown quat reads identity"), Component->GetVariableQuat(UnknownName, bIsValid).Equals(FQuat::Identity, 0.0));
			TestFalse(TEXT("Unknown quat is invalid"), bIsValid);
			bIsValid = true;
			TestTrue(TEXT("Unknown matrix reads identity"), Component->GetVariableMatrix(UnknownName, bIsValid).Equals(FMatrix::Identity, 0.0));
			TestFalse(TEXT("Unknown matrix is invalid"), bIsValid);
		});

		It(TEXT("do not find a parameter through a getter of another type"), [this]()
		{
			bool bIsValid = true;
			(void)Component->GetVariableInt(FloatName, bIsValid);
			TestFalse(TEXT("The int getter does not read the float parameter"), bIsValid);
			bIsValid = true;
			(void)Component->GetVariableVec4(ColorName, bIsValid);
			TestFalse(TEXT("The vec4 getter does not read the color parameter"), bIsValid);
		});
	});

	Describe(TEXT("Setters"), [this]()
	{
		It(TEXT("write each exposed parameter in place under the User namespace"), [this]()
		{
			Component->SetVariableFloat(FloatName, SetValues.Float);
			Component->SetVariableInt(IntName, SetValues.Int);
			Component->SetVariableBool(BoolName, SetValues.bBool);
			Component->SetVariableVec2(Vec2Name, SetValues.Vec2);
			Component->SetVariableVec3(Vec3Name, SetValues.Vec3);
			Component->SetVariableVec4(Vec4Name, SetValues.Vec4);
			Component->SetVariablePosition(PositionName, SetValues.Position);
			Component->SetVariableLinearColor(ColorName, SetValues.Color);
			Component->SetVariableQuat(QuatName, SetValues.Quat);
			Component->SetVariableMatrix(MatrixName, SetValues.Matrix);
			Component->SetVariableObject(ObjectName, SetObject.Get());

			TestValues(TEXT("After setting"), SetValues, SetObject.Get());
			TestEqual(TEXT("No setter added a parameter of another type or name"), Component->GetOverrideParameters().Num(), NumExposedParameters);
			const FNiagaraUserRedirectionParameterStore& Overrides = Component->GetOverrideParameters();
			TestEqual(TEXT("The float lives under User. with float type"), Overrides.GetParameterValue<float>(UserVar(FNiagaraTypeDefinition::GetFloatDef(), FloatName)), SetValues.Float);
			TestEqual(TEXT("The color lives under User. with color type"), Overrides.GetParameterValue<FLinearColor>(UserVar(FNiagaraTypeDefinition::GetColorDef(), ColorName)), SetValues.Color);
		});

		It(TEXT("add a parameter the asset does not expose"), [this]()
		{
			const FName NewName(TEXT("NewFloat"));
			Component->SetVariableFloat(NewName, 2.75f);
			bool bIsValid = false;
			TestEqual(TEXT("The new float reads back"), Component->GetVariableFloat(NewName, bIsValid), 2.75f);
			TestTrue(TEXT("The new float is valid"), bIsValid);
			TestNotEqual(TEXT("The new float is stored under User."), Component->GetOverrideParameters().IndexOf(UserVar(FNiagaraTypeDefinition::GetFloatDef(), NewName)), (int32)INDEX_NONE);
		});
	});

	Describe(TEXT("PositionAndVec3"), [this]()
	{
		It(TEXT("Vec3 setter on a position parameter writes the position at full precision"), [this]()
		{
			Component->SetVariableVec3(PositionName, SetValues.Position);
			bool bIsValid = false;
			TestEqual(TEXT("The position holds the written value"), Component->GetVariablePosition(PositionName, bIsValid), SetValues.Position);
			TestTrue(TEXT("The position is valid"), bIsValid);
			bIsValid = true;
			(void)Component->GetVariableVec3(PositionName, bIsValid);
			TestFalse(TEXT("No vec3 shadow parameter was created"), bIsValid);
			TestEqual(TEXT("Parameter count is unchanged"), Component->GetOverrideParameters().Num(), NumExposedParameters);
		});

		It(TEXT("Position setter on a vec3 parameter writes the vec3"), [this]()
		{
			Component->SetVariablePosition(Vec3Name, SetValues.Vec3);
			bool bIsValid = false;
			TestEqual(TEXT("The vec3 holds the written value"), Component->GetVariableVec3(Vec3Name, bIsValid), SetValues.Vec3);
			TestTrue(TEXT("The vec3 is valid"), bIsValid);
			bIsValid = true;
			(void)Component->GetVariablePosition(Vec3Name, bIsValid);
			TestFalse(TEXT("No position shadow parameter was created"), bIsValid);
			TestEqual(TEXT("Parameter count is unchanged"), Component->GetOverrideParameters().Num(), NumExposedParameters);
		});

		It(TEXT("each setter creates its own type when neither parameter exists"), [this]()
		{
			const FName NewVec3(TEXT("NewVec3"));
			const FName NewPosition(TEXT("NewPosition"));
			Component->SetVariableVec3(NewVec3, FVector(1.0, 2.0, 3.0));
			Component->SetVariablePosition(NewPosition, FVector(4.0, 5.0, 6.0));

			bool bIsValid = false;
			TestEqual(TEXT("The new vec3 reads back as a vec3"), Component->GetVariableVec3(NewVec3, bIsValid), FVector(1.0, 2.0, 3.0));
			TestTrue(TEXT("The new vec3 is valid"), bIsValid);
			bIsValid = true;
			(void)Component->GetVariablePosition(NewVec3, bIsValid);
			TestFalse(TEXT("The new vec3 is not a position"), bIsValid);

			bIsValid = false;
			TestEqual(TEXT("The new position reads back as a position"), Component->GetVariablePosition(NewPosition, bIsValid), FVector(4.0, 5.0, 6.0));
			TestTrue(TEXT("The new position is valid"), bIsValid);
			bIsValid = true;
			(void)Component->GetVariableVec3(NewPosition, bIsValid);
			TestFalse(TEXT("The new position is not a vec3"), bIsValid);
		});
	});

	Describe(TEXT("SetAsset"), [this]()
	{
		It(TEXT("with reset re-seeds every value from the new asset"), [this]()
		{
			Component->SetVariableFloat(FloatName, SetValues.Float);
			Component->SetVariablePosition(PositionName, SetValues.Position);

			FUserValues OtherDefaults = AssetDefaults;
			OtherDefaults = SetValues;
			OtherDefaults.Float = 64.5f;
			OtherDefaults.Position = FVector(-5.0, 6.0, 223344556.75);
			TStrongObjectPtr<UNiagaraSystem> OtherSystem(CreateSystem(OtherDefaults, SetObject.Get()));
			Component->SetAsset(OtherSystem.Get(), true);

			TestValues(TEXT("After SetAsset with reset"), OtherDefaults, SetObject.Get());
			TestEqual(TEXT("The override store holds exactly the new asset's parameters"), Component->GetOverrideParameters().Num(), NumExposedParameters);
			Component->SetAsset(nullptr);
			OtherSystem->MarkAsGarbage();
		});

		It(TEXT("without reset keeps the component's own values"), [this]()
		{
			Component->SetVariableFloat(FloatName, SetValues.Float);

			FUserValues OtherDefaults = AssetDefaults;
			OtherDefaults.Float = 64.5f;
			OtherDefaults.Int = 1000;
			TStrongObjectPtr<UNiagaraSystem> OtherSystem(CreateSystem(OtherDefaults, DefaultObject.Get()));
			Component->SetAsset(OtherSystem.Get(), false);

			bool bIsValid = false;
			TestEqual(TEXT("The component's float override survives"), Component->GetVariableFloat(FloatName, bIsValid), SetValues.Float);
			TestTrue(TEXT("The float is valid"), bIsValid);
			TestEqual(TEXT("A value the component never set comes from the new asset"), Component->GetVariableInt(IntName, bIsValid), OtherDefaults.Int);
			Component->SetAsset(nullptr);
			OtherSystem->MarkAsGarbage();
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

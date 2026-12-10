// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EditApi/NiagaraEditApiLiterals.h"
#include "NiagaraDataInterfaceCurve.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraLiteralPayloadTest, "Niagara.Editor.EditApi.Literals.PayloadValidation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraLiteralPayloadTest::RunTest(const FString& Parameters)
{
	const float Float = 1.25f;
	const FNiagaraVariant Bytes(&Float, sizeof(Float));
	TestTrue(TEXT("Matching scalar payload"), Bytes.IsValidLiteral(FNiagaraTypeDefinition::GetFloatDef()));
	TestFalse(TEXT("Truncated vector payload"), Bytes.IsValidLiteral(FNiagaraTypeDefinition::GetVec3Def()));
	TestFalse(TEXT("Missing scalar payload"), FNiagaraVariant().IsValidLiteral(FNiagaraTypeDefinition::GetFloatDef()));
	TestFalse(TEXT("Generic numeric has no concrete value"), Bytes.IsValidLiteral(FNiagaraTypeDefinition::GetGenericNumericDef()));
	TestFalse(TEXT("Parameter maps have no literal value"), Bytes.IsValidLiteral(FNiagaraTypeDefinition::GetParameterMapDef()));
	const FNiagaraWildcard Wildcard;
	TestFalse(TEXT("Wildcard has no concrete literal value"), FNiagaraVariant(&Wildcard, sizeof(Wildcard)).IsValidLiteral(FNiagaraTypeDefinition::GetWildcardDef()));
	const FNiagaraTypeDefinition ObjectType(UObject::StaticClass());
	TestTrue(TEXT("Typed null object"), FNiagaraVariant(TObjectPtr<UObject>(nullptr)).IsValidLiteral(ObjectType));
	TestFalse(TEXT("Bytes cannot represent an object"), Bytes.IsValidLiteral(ObjectType));
	const FNiagaraTypeDefinition DIType(UNiagaraDataInterfaceCurve::StaticClass());
	const FNiagaraVariant NullDI(static_cast<UNiagaraDataInterface*>(nullptr));
	TestTrue(TEXT("Null DI still has a storage mode"), NullDI.IsValid());
	TestTrue(TEXT("Typed storage check accepts a null DI"), NullDI.IsValid(DIType));
	TestFalse(TEXT("Literal validation rejects a null DI"), NullDI.IsValidLiteral(DIType));
	TestFalse(TEXT("Object storage cannot represent a data interface"), FNiagaraVariant(TObjectPtr<UObject>(nullptr)).IsValidLiteral(DIType));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraLiteralPositionTest, "Niagara.Editor.EditApi.Literals.PositionPrecision", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraLiteralPositionTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UNiagaraEditApiLiterals> Literals(NewObject<UNiagaraEditApiLiterals>());
	const FVector Position(1000000000.125, -2000000000.25, 3000000000.5);
	const FNiagaraApiLiteral Literal = Literals->MakePosition(Position);
	TestTrue(TEXT("Authored position retains double precision"), Literals->GetPosition(Literal) == Position);
	FNiagaraTypeDefinition Type;
	FNiagaraVariant Value;
	FString Error;
	TestTrue(TEXT("Position converts to native storage"), Literal.ToNative(Type, Value, Error));
	TestTrue(TEXT("Position keeps semantic type"), Type == FNiagaraTypeDefinition::GetPositionDef());
	TestEqual(TEXT("Position payload retains authored size"), Value.GetNumBytes(), static_cast<int32>(sizeof(FVector)));
	TestFalse(TEXT("Authored position is not native-sized storage"), Value.IsValid(Type));
	TestFalse(TEXT("Generic validation requires native position storage"), Value.IsValidLiteral(Type));
	TestFalse(TEXT("Default literal is invalid"), FNiagaraApiLiteral().ToNative(Type, Value, Error));
	const FNiagaraPosition StoredPosition(1.0f, 2.0f, 3.0f);
	TestTrue(TEXT("Native float position payload remains valid"), FNiagaraVariant(&StoredPosition, sizeof(StoredPosition)).IsValidLiteral(FNiagaraTypeDefinition::GetPositionDef()));
	const FNiagaraApiLiteral Promoted(FNiagaraTypeDefinition::GetPositionDef(), FNiagaraVariant(&StoredPosition, sizeof(StoredPosition)));
	TestEqual(TEXT("Native float position becomes an extractable double literal"), Literals->GetPosition(Promoted), FVector(StoredPosition));
	TestTrue(TEXT("Promoted position returns a native payload"), Promoted.ToNative(Type, Value, Error));
	TestTrue(TEXT("Promotion preserves position semantics"), Type == FNiagaraTypeDefinition::GetPositionDef());
	TestEqual(TEXT("Promoted position uses canonical double storage"), Value.GetNumBytes(), static_cast<int32>(sizeof(FVector)));
	const float Truncated = 1.0f;
	const FNiagaraApiLiteral Malformed(FNiagaraTypeDefinition::GetPositionDef(), FNiagaraVariant(&Truncated, sizeof(Truncated)));
	TestFalse(TEXT("Malformed position payload is rejected"), Malformed.ToNative(Type, Value, Error));
	return true;
}

#endif

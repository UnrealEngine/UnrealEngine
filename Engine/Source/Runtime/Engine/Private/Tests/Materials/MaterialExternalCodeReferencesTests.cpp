// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Hash/xxhash.h"
#include "MaterialCachedData.h"
#include "Materials/MaterialExpressionBounds.h"
#include "Materials/MaterialExpressionDeltaTime.h"
#include "Materials/MaterialExpressionExternalCodeBase.h"
#include "Materials/MaterialExternalCodeRegistry.h"
#include "UObject/UnrealType.h"

namespace UE::Materials::Private
{
// Defined in MaterialCachedDataBuild.cpp, in this module. The Engine build host returns it for shader map ids.
extern uint64 ComputeExternalCodeReferencesHash(const FMaterialCachedExpressionData& CachedData);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMaterialExternalCodeReferencesHashTest,
	"System.Engine.Materials.ExternalCodeReferences.Hash",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialExternalCodeReferencesHashTest::RunTest(const FString& Parameters)
{
	// The class list names editor-only expression classes. Cooked games must not import them, while cooked editors that
	// compile shaders on demand still need the list, so it lives in the editor-only data the optional packages carry.
	TestNull(TEXT("FMaterialCachedExpressionData has no class list"),
		FindFProperty<FProperty>(FMaterialCachedExpressionData::StaticStruct(), TEXT("ReferencedExternalCodeExpressionClasses")));
	TestNotNull(TEXT("FMaterialCachedExpressionEditorOnlyData has the class list"),
		FindFProperty<FProperty>(FMaterialCachedExpressionEditorOnlyData::StaticStruct(),
			GET_MEMBER_NAME_CHECKED(FMaterialCachedExpressionEditorOnlyData, ReferencedExternalCodeExpressionClasses)));

	// Bounds has several identifiers and DeltaTime one, so the hash covers class order and identifier order
	FMaterialCachedExpressionData CachedData;
	if (!TestTrue(TEXT("Cached data has editor-only data"), CachedData.EditorOnlyData.IsValid()))
	{
		return false;
	}
	TArray<TObjectPtr<UClass>>& Classes = CachedData.EditorOnlyData->ReferencedExternalCodeExpressionClasses;
	Classes.Add(UMaterialExpressionBounds::StaticClass());
	Classes.Add(UMaterialExpressionDeltaTime::StaticClass());

	// Reference computation: each class's identifiers in order, hashed through their registry declarations. The shader map
	// id stores this value, so it must not change for the same material.
	FXxHash64Builder ExpectedHasher;
	int32 NumDeclarations = 0;
	for (const TObjectPtr<UClass>& ExpressionClass : Classes)
	{
		const UMaterialExpressionExternalCodeBase* DefaultExpression = CastChecked<UMaterialExpressionExternalCodeBase>(ExpressionClass->GetDefaultObject());
		for (const FName& Identifier : DefaultExpression->ExternalCodeIdentifiers)
		{
			if (const FMaterialExternalCodeDeclaration* Declaration = MaterialExternalCodeRegistry::Get().FindExternalCode(Identifier))
			{
				Declaration->UpdateHash(ExpectedHasher);
				++NumDeclarations;
			}
		}
	}
	TestTrue(TEXT("Bounds and DeltaTime have registered declarations"), NumDeclarations > 1);

	const uint64 Hash = UE::Materials::Private::ComputeExternalCodeReferencesHash(CachedData);
	TestEqual(TEXT("External code references hash"), Hash, ExpectedHasher.Finalize().Hash);

	FMaterialCachedExpressionData EmptyData;
	TestNotEqual(TEXT("Hash depends on the referenced classes"), Hash, UE::Materials::Private::ComputeExternalCodeReferencesHash(EmptyData));

	// Cooked editors without the optional editor-only data can't compile the material and hash no classes
	FMaterialCachedExpressionData NoEditorOnlyData;
	NoEditorOnlyData.EditorOnlyData.Reset();
	TestEqual(TEXT("Hash without editor-only data"), UE::Materials::Private::ComputeExternalCodeReferencesHash(NoEditorOnlyData),
		UE::Materials::Private::ComputeExternalCodeReferencesHash(EmptyData));

	// Builds with editor-only data but no editor load the WITH_EDITOR expression classes as null; the hash skips them
	FMaterialCachedExpressionData WithNullClass;
	TArray<TObjectPtr<UClass>>& ClassesWithNull = WithNullClass.EditorOnlyData->ReferencedExternalCodeExpressionClasses;
	ClassesWithNull.Add(nullptr);
	ClassesWithNull.Append(Classes);
	ClassesWithNull.Add(nullptr);
	TestEqual(TEXT("Hash skips null classes"), UE::Materials::Private::ComputeExternalCodeReferencesHash(WithNullClass), Hash);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

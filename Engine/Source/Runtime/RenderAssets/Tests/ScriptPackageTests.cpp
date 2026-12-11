// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Engine/Texture.h"
#include "ScriptPackageTestTypes.h"
#include "TestHarness.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::RenderAssets::Tests
{

// Without Engine, RenderAssets constructs /Script/Engine on its own and its types are found at their old paths
TEST_CASE("RenderAssets::ScriptPackage::TypesKeepEnginePath", "[RenderAssets][ScriptPackage]")
{
	UClass* Class = FindObject<UClass>(nullptr, TEXT("/Script/Engine.ScriptPackageTestObject"));
	REQUIRE(Class == UScriptPackageTestObject::StaticClass());
	CHECK(Class->GetPathName() == TEXT("/Script/Engine.ScriptPackageTestObject"));
	CHECK(FindObject<UClass>(nullptr, TEXT("/Script/RenderAssets.ScriptPackageTestObject")) == nullptr);

	UPackage* Package = Class->GetOutermost();
	CHECK(Package->GetFName() == FName(TEXT("/Script/Engine")));
	CHECK(Package->HasAnyPackageFlags(PKG_CompiledIn));
	// A module that shares the package never gives it a kind; only Engine's own construction would, and Engine is runtime
	CHECK(!Package->HasAnyPackageFlags(PKG_EditorOnly | PKG_Developer | PKG_UncookedOnly));

	// The module's own types stay in its own package
	CHECK(UTexture::StaticClass()->GetOutermost()->GetFName() == FName(TEXT("/Script/RenderAssets")));

	CHECK(FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.ScriptPackageTestStruct")) == FScriptPackageTestStruct::StaticStruct());
	CHECK(FindObject<UEnum>(nullptr, TEXT("/Script/Engine.EScriptPackageTestEnum")) == StaticEnum<EScriptPackageTestEnum>());
	UClass* InterfaceClass = FindObject<UClass>(nullptr, TEXT("/Script/Engine.ScriptPackageTestInterface"));
	REQUIRE(InterfaceClass == UScriptPackageTestInterface::StaticClass());
	CHECK(Class->ImplementsInterface(InterfaceClass));

	// Properties and functions are bound to the types at the old path
	const FStructProperty* StructProperty = CastField<FStructProperty>(Class->FindPropertyByName(TEXT("Struct")));
	REQUIRE(StructProperty);
	CHECK(StructProperty->Struct == FScriptPackageTestStruct::StaticStruct());
	const FObjectPropertyBase* OtherProperty = CastField<FObjectPropertyBase>(Class->FindPropertyByName(TEXT("Other")));
	REQUIRE(OtherProperty);
	CHECK(OtherProperty->PropertyClass == Class);
	CHECK(Class->FindFunctionByName(TEXT("Twice")) != nullptr);

	UScriptPackageTestObject* Default = Class->GetDefaultObject<UScriptPackageTestObject>();
	REQUIRE(Default);
	CHECK(Default->GetPathName() == TEXT("/Script/Engine.Default__ScriptPackageTestObject"));

	// Loading by path finds the type without an Engine module to load
	CHECK(LoadObject<UClass>(nullptr, TEXT("/Script/Engine.ScriptPackageTestObject")) == Class);
	CHECK(StaticLoadClass(UObject::StaticClass(), nullptr, TEXT("/Script/Engine.ScriptPackageTestObject")) == Class);

#if WITH_EDITORONLY_DATA
	// The GUID is UHT's hash, not a random one: Engine's (D zero) when Engine is in the target, otherwise the sharing
	// modules' combined hash (D one)
	CHECK(Package->GetPersistentGuid().C == 0u);
	CHECK(Package->GetPersistentGuid().D <= 1u);
#endif
}

} // namespace UE::RenderAssets::Tests

#endif // WITH_LOW_LEVEL_TESTS

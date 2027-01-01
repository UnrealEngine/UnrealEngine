// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The toon profiles of materials and instances without Engine: the entry type is under /Script/Engine and the property in
// UMaterialInterface, and an instance renders with the profiles of its parent, each replaced by the instance's own parameter of that name.

#if WITH_LOW_LEVEL_TESTS

#include "Engine/ToonProfile.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialToonProfiles.h"
#include "TestHarness.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

namespace UE::RenderAssets::Tests::MaterialToonProfiles
{

template<typename ObjectType>
static TStrongObjectPtr<ObjectType> NewTransient()
{
	return TStrongObjectPtr<ObjectType>(NewObject<ObjectType>(GetTransientPackage(), NAME_None, RF_Transient));
}

static void AddEntry(UMaterial& Material, FName ParameterName, UToonProfile* Profile)
{
	FDefaultToonProfileEntry& Entry = Material.GetPartial<FMaterialInterfaceEffectiveToonProfiles>().ToonProfiles.AddDefaulted_GetRef();
	Entry.ParameterName = ParameterName;
	Entry.ToonProfile = Profile;
}

static TConstArrayView<FDefaultToonProfileEntry> GetResolved(const UMaterialInterface& Material)
{
	return Material.GetPartial<FMaterialInterfaceEffectiveToonProfiles>().GetResolvedProfiles();
}

static void Update(UMaterialInstance& Instance)
{
	Instance.GetPartial<FMaterialInstanceToonProfiles>().UpdateFromParent();
}

TEST_CASE("RenderAssets::MaterialToonProfiles::Reflection", "[RenderAssets][Material][ToonProfile]")
{
	CHECK(FDefaultToonProfileEntry::StaticStruct()->GetPathName() == TEXT("/Script/Engine.DefaultToonProfileEntry"));

	const FArrayProperty* Property = FindFProperty<FArrayProperty>(UMaterialInterface::StaticClass(), TEXT("ToonProfiles"));
	REQUIRE(Property);
	CHECK(Property->GetOwnerClass() == UMaterialInterface::StaticClass());
	const FStructProperty* Inner = CastField<FStructProperty>(Property->Inner);
	REQUIRE(Inner);
	CHECK(Inner->Struct == FDefaultToonProfileEntry::StaticStruct());

	// The resolved profiles of an instance are never saved.
	CHECK(FindFProperty<FProperty>(UMaterialInstance::StaticClass(), TEXT("MaterialInstanceToonProfiles")) == nullptr);
}

TEST_CASE("RenderAssets::MaterialToonProfiles::Resolve", "[RenderAssets][Material][ToonProfile]")
{
	const FName NameOne(TEXT("ToonOne"));
	const FName NameTwo(TEXT("ToonTwo"));
	const FName NameEmpty(TEXT("ToonEmpty"));
	TStrongObjectPtr<UToonProfile> One = NewTransient<UToonProfile>();
	TStrongObjectPtr<UToonProfile> Two = NewTransient<UToonProfile>();
	TStrongObjectPtr<UToonProfile> Override = NewTransient<UToonProfile>();

	TStrongObjectPtr<UMaterial> Material = NewTransient<UMaterial>();
	AddEntry(*Material, NameOne, One.Get());
	AddEntry(*Material, NameTwo, Two.Get());
	AddEntry(*Material, NameEmpty, nullptr);

	TStrongObjectPtr<UMaterialInstanceConstant> Parent = NewTransient<UMaterialInstanceConstant>();
	Parent->Parent = Material.Get();
	TStrongObjectPtr<UMaterialInstanceConstant> Child = NewTransient<UMaterialInstanceConstant>();
	Child->Parent = Parent.Get();

	SECTION("A material resolves to its own profiles")
	{
		REQUIRE(GetResolved(*Material).Num() == 3);
		CHECK(GetResolved(*Material)[0].ToonProfile == One.Get());
		CHECK(GetResolved(*Material)[1].ToonProfile == Two.Get());
		CHECK(GetResolved(*Material)[2].ToonProfile == nullptr);
	}

	SECTION("An instance has nothing until it is updated, then the entries of its parent, empty ones too")
	{
		CHECK(GetResolved(*Parent).IsEmpty());
		Update(*Parent);
		REQUIRE(GetResolved(*Parent).Num() == 3);
		CHECK(GetResolved(*Parent)[0].ToonProfile == One.Get());
		CHECK(GetResolved(*Parent)[0].ParameterName == NameOne);
		CHECK(GetResolved(*Parent)[1].ToonProfile == Two.Get());
		CHECK(GetResolved(*Parent)[2].ToonProfile == nullptr);
		CHECK(GetResolved(*Parent)[2].ParameterName == NameEmpty);
	}

	SECTION("An override replaces only the profile of its name, and reaches the instances below")
	{
		Parent->ToonProfileParameterValues.Emplace(FMaterialParameterInfo(NameTwo), Override.Get());
		Update(*Parent);
		Update(*Child);
		for (const UMaterialInstanceConstant* Instance : { Parent.Get(), Child.Get() })
		{
			REQUIRE(GetResolved(*Instance).Num() == 3);
			CHECK(GetResolved(*Instance)[0].ToonProfile == One.Get());
			CHECK(GetResolved(*Instance)[1].ToonProfile == Override.Get());
			CHECK(GetResolved(*Instance)[1].ParameterName == NameTwo);
		}
		CHECK(GetResolved(*Material)[1].ToonProfile == Two.Get());
	}

	SECTION("An override without a profile keeps the one of the parent")
	{
		Parent->ToonProfileParameterValues.Emplace(FMaterialParameterInfo(NameOne), nullptr);
		Update(*Parent);
		REQUIRE(GetResolved(*Parent).Num() == 3);
		CHECK(GetResolved(*Parent)[0].ToonProfile == One.Get());
	}

	SECTION("An instance that loses its parent loses the profiles")
	{
		Update(*Parent);
		REQUIRE(GetResolved(*Parent).Num() == 3);
		Parent->Parent = nullptr;
		Update(*Parent);
		CHECK(GetResolved(*Parent).IsEmpty());
	}
}

} // namespace UE::RenderAssets::Tests::MaterialToonProfiles

#endif // WITH_LOW_LEVEL_TESTS

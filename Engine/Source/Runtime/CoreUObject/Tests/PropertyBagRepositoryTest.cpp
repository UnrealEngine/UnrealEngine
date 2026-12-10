// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Runs both as a low-level test in FoundationTests and as a UE automation test in the editor, via
// TestHarnessAdapter. WITH_EDITORONLY_DATA because the placeholder type API of FPropertyBagRepository is.
#include "Misc/CoreMiscDefines.h"

#if WITH_TESTS && WITH_EDITORONLY_DATA

#include "Tests/TestHarnessAdapter.h"

#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/ScopedCVar.h"
#include "Tests/EnsureScope.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Package.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

namespace UE::PropertyBagRepositoryTest
{

// A rooted transient package that owns the test types for the duration of one case.
struct FScopedTestPackage
{
	UPackage* Package = nullptr;

	explicit FScopedTestPackage(const TCHAR* BaseName)
	{
		const FName PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName(BaseName));
		Package = NewObject<UPackage>(nullptr, PackageName, RF_Transient);
		Package->AddToRoot();
	}

	~FScopedTestPackage()
	{
		Package->RemoveFromRoot();
	}
};

} // namespace UE::PropertyBagRepositoryTest

TEST_CASE_NAMED(FPropertyBagRepositoryFindOrCreatePlaceholderTypeReturnsExistingPlaceholderTest, "CoreUObject::PropertyBagRepository::FindOrCreatePlaceholderType::ReturnsExistingPlaceholder", "[CoreUObject][PropertyBagRepository][EngineFilter]")
{
	using namespace UE;
	using namespace UE::PropertyBagRepositoryTest;

	FScopedTestPackage TestPackage(TEXT("/Engine/Test/PropertyBagRepository/ReturnsExistingPlaceholder"));
	const FName TypeName(TEXT("ExistingPlaceholder"));

	UStruct* FirstType = FPropertyBagRepository::FindOrCreatePropertyBagPlaceholderType(TestPackage.Package, UClass::StaticClass(), TypeName, RF_NoFlags, UObject::StaticClass());
	REQUIRE(FirstType != nullptr);
	CHECK(FPropertyBagRepository::IsPropertyBagPlaceholderType(FirstType));
	CHECK(FirstType->GetSuperStruct() == UObject::StaticClass());

	// A second request for the same name returns the same object; the type is not rebuilt.
	UStruct* SecondType = FPropertyBagRepository::FindOrCreatePropertyBagPlaceholderType(TestPackage.Package, UClass::StaticClass(), TypeName, RF_NoFlags, UObject::StaticClass());
	CHECK(SecondType == FirstType);
	CHECK(FPropertyBagRepository::IsPropertyBagPlaceholderType(FirstType));

	// A differing super is ignored and never applied to an existing type that may already have instances.
	FLogScopedVerbosityOverride SilenceWarning(&LogPropertyBagRepository, ELogVerbosity::Error);
	UStruct* ThirdType = FPropertyBagRepository::FindOrCreatePropertyBagPlaceholderType(TestPackage.Package, UClass::StaticClass(), TypeName, RF_NoFlags, UPackage::StaticClass());
	CHECK(ThirdType == FirstType);
	CHECK(FirstType->GetSuperStruct() == UObject::StaticClass());
}

TEST_CASE_NAMED(FPropertyBagRepositoryFindOrCreatePlaceholderTypeNeverReplacesNonPlaceholderTypeTest, "CoreUObject::PropertyBagRepository::FindOrCreatePlaceholderType::NeverReplacesNonPlaceholderType", "[CoreUObject][PropertyBagRepository][EngineFilter]")
{
	using namespace UE;
	using namespace UE::PropertyBagRepositoryTest;

	FScopedTestPackage TestPackage(TEXT("/Engine/Test/PropertyBagRepository/NeverReplacesNonPlaceholderType"));
	const FName TypeName(TEXT("NonPlaceholderClass"));

	// A non-placeholder class with one property, so the property chain can be checked afterwards.
	UClass* NonPlaceholderClass = NewObject<UClass>(TestPackage.Package, TypeName, RF_Public | RF_Transient);
	NonPlaceholderClass->SetSuperStruct(UObject::StaticClass());
	FIntProperty* IntProperty = new FIntProperty(NonPlaceholderClass, TEXT("IntProperty"));
	NonPlaceholderClass->AddCppProperty(IntProperty);
	NonPlaceholderClass->Bind();
	NonPlaceholderClass->StaticLink(/*bRelinkExistingProperties =*/ true);
	NonPlaceholderClass->AssembleReferenceTokenStream();
	REQUIRE(NonPlaceholderClass->PropertyLink == IntProperty);
	REQUIRE(!FPropertyBagRepository::IsPropertyBagPlaceholderType(NonPlaceholderClass));

	// Requesting a placeholder type under a non-placeholder type's name is a bug at the callsite;
	// it ensures but it should still return the existing type unmodified.
	UStruct* Result = nullptr;
	{
		FScopedCVar<bool> EnsureBreakDisabled(TEXT("core.EnsureBreakEnabled"), false, TEXT("PropertyBagRepositoryTest"));
		FEnsureScope EnsureScope; // Swallow the ensure if it fires (once per process so it won't fire on a repeat run).
		Result = FPropertyBagRepository::FindOrCreatePropertyBagPlaceholderType(TestPackage.Package, UClass::StaticClass(), TypeName, RF_NoFlags, UObject::StaticClass());
	}

	CHECK(Result == NonPlaceholderClass);
	CHECK(!FPropertyBagRepository::IsPropertyBagPlaceholderType(NonPlaceholderClass));
	// StaticAllocateObject destroys the object and rebuilds it in place, at the same address, so check the property chain in addition to the pointer.
	CHECK(NonPlaceholderClass->PropertyLink == IntProperty);
	CHECK(NonPlaceholderClass->GetSuperStruct() == UObject::StaticClass());
}

TEST_CASE_NAMED(FPropertyBagRepositoryFindOrCreatePlaceholderTypeWithoutNameAlwaysCreatesTest, "CoreUObject::PropertyBagRepository::FindOrCreatePlaceholderType::WithoutNameAlwaysCreates", "[CoreUObject][PropertyBagRepository][EngineFilter]")
{
	using namespace UE;
	using namespace UE::PropertyBagRepositoryTest;

	FScopedTestPackage TestPackage(TEXT("/Engine/Test/PropertyBagRepository/WithoutNameAlwaysCreates"));

	UStruct* FirstType = FPropertyBagRepository::FindOrCreatePropertyBagPlaceholderType(TestPackage.Package, UClass::StaticClass(), NAME_None, RF_NoFlags, UObject::StaticClass());
	REQUIRE(FirstType != nullptr);
	CHECK(FPropertyBagRepository::IsPropertyBagPlaceholderType(FirstType));

	UStruct* SecondType = FPropertyBagRepository::FindOrCreatePropertyBagPlaceholderType(TestPackage.Package, UClass::StaticClass(), NAME_None, RF_NoFlags, UObject::StaticClass());
	REQUIRE(SecondType != nullptr);
	CHECK(FPropertyBagRepository::IsPropertyBagPlaceholderType(SecondType));

	CHECK(FirstType != SecondType);
}

#endif // WITH_TESTS && WITH_EDITORONLY_DATA

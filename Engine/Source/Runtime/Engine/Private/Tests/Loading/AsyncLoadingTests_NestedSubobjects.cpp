// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AsyncLoadingTests_NestedSubobjects.h"
#include "Tests/Loading/AsyncLoadingTests_Shared.h"
#include "Misc/AutomationTest.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AsyncLoadingTests_NestedSubobjects)

#if WITH_DEV_AUTOMATION_TESTS

/**
 * The default object of a class that is not native is constructed from the default object of its super class, and constructing it
 * instances the whole tree of subobjects the super default object owns: its own subobjects, then the subobjects those own.
 * Every object of that tree has to be serialized by then, the nested ones included. An object instanced from an archetype that
 * still has RF_NeedLoad receives constructor defaults instead of the saved values, which FObjectInitializer reports with an ensure.
 */
namespace UE::LoadingTests::NestedSubobjects
{
	const TCHAR* const BaseClassName = TEXT("NestedSubobjects_Base");
	const TCHAR* const MidClassName = TEXT("NestedSubobjects_Mid");
	const TCHAR* const TopClassName = TEXT("NestedSubobjects_Top");
	const TCHAR* const ChildName = TEXT("Child");
	const TCHAR* const GrandChildName = TEXT("GrandChild");

	/** The value the base class gives to the nested subobject. No derived class changes it, so it is never saved by them. */
	constexpr int32 GrandChildValue = 1234;

	/** Creates a class that is not native in a package that gets saved, so that loading it goes through the linker like a class compiled from an asset. */
	UClass* CreateClass(UPackage* Package, const TCHAR* Name, UClass* SuperClass)
	{
		// Not a plain UClass: the loader only accepts a class object whose own class is found through an import, as the class of a Blueprint is.
		UClass* Class = NewObject<UAsyncLoadingTests_SharedClass>(Package, Name, RF_Public | RF_Standalone);
		Class->ClassFlags |= SuperClass->ClassFlags & CLASS_Inherit;
		Class->ClassWithin = SuperClass->ClassWithin;
		Class->ClassConfigName = SuperClass->ClassConfigName;
		Class->SetSuperStruct(SuperClass);
		Class->Bind();
		Class->StaticLink(/*bRelinkExistingProperties*/ true);
		Class->AssembleReferenceTokenStream();
		return Class;
	}

	/** Verifies the default object of a class owns a copy of both subobjects, that all three are serialized, and that the nested subobject has the value of the base class. */
	bool VerifyDefaultObject(FAutomationTestBase& Test, UClass* Class)
	{
		const FString ClassName = Class->GetName();

		const UAsyncLoadingTests_NestedSubobjects* Defaults = Cast<UAsyncLoadingTests_NestedSubobjects>(Class->GetDefaultObject(/*bCreateIfNeeded*/ false));
		if (!Test.TestNotNull(*FString::Printf(TEXT("%s should have a default object"), *ClassName), Defaults))
		{
			return false;
		}

		const UAsyncLoadingTests_NestedSubobjects* Child = Defaults->Child.Get();
		if (!Test.TestNotNull(*FString::Printf(TEXT("The default object of %s should have a subobject"), *ClassName), Child))
		{
			return false;
		}

		const UAsyncLoadingTests_NestedSubobjects* GrandChild = Child->Child.Get();
		if (!Test.TestNotNull(*FString::Printf(TEXT("The subobject of %s should have a nested subobject"), *ClassName), GrandChild))
		{
			return false;
		}

		const bool bIsOwned = Test.TestTrue(*FString::Printf(TEXT("The default object of %s should own its subobject and that subobject its nested one"), *ClassName), Child->GetOuter() == Defaults && GrandChild->GetOuter() == Child);
		const bool bIsSerialized = Test.TestFalse(*FString::Printf(TEXT("The default object of %s and its subobjects should be serialized"), *ClassName), Defaults->HasAnyFlags(RF_NeedLoad) || Child->HasAnyFlags(RF_NeedLoad) || GrandChild->HasAnyFlags(RF_NeedLoad));
		const bool bHasValue = Test.TestEqual(*FString::Printf(TEXT("The nested subobject of %s should have the value of the base class"), *ClassName), GrandChild->Value, GrandChildValue);
		return bIsOwned && bIsSerialized && bHasValue;
	}

	/**
	 * Puts one class in each of the first three packages: the most derived one in the first package, the one it derives from in the
	 * second and the base of the chain in the third. Only the default object of the base class is given subobjects, the default
	 * objects of the two derived classes get their copies when they are constructed.
	 */
	void CreateClassChain(FAutomationTestBase& Test, FLoadingTestsScope& Scope)
	{
		UClass* NativeClass = UAsyncLoadingTests_NestedSubobjects::StaticClass();
		Test.TestTrue(TEXT("The native class should instance its subobjects"), NativeClass->HasAnyClassFlags(CLASS_HasInstancedReference));

		// The subobjects are templates like the default object that owns them, and public so that the derived classes can import them as archetypes.
		UClass* BaseClass = CreateClass(Scope.Package3, BaseClassName, NativeClass);
		UAsyncLoadingTests_NestedSubobjects* BaseDefaults = BaseClass->GetDefaultObject<UAsyncLoadingTests_NestedSubobjects>();
		BaseDefaults->Child = NewObject<UAsyncLoadingTests_NestedSubobjects>(BaseDefaults, ChildName, RF_Public | RF_ArchetypeObject);
		BaseDefaults->Child->Child = NewObject<UAsyncLoadingTests_NestedSubobjects>(BaseDefaults->Child, GrandChildName, RF_Public | RF_ArchetypeObject);
		BaseDefaults->Child->Child->Value = GrandChildValue;

		// Each default object has to exist before the class deriving from it creates its own.
		UClass* MidClass = CreateClass(Scope.Package2, MidClassName, BaseClass);
		MidClass->GetDefaultObject();
		UClass* TopClass = CreateClass(Scope.Package1, TopClassName, MidClass);
		TopClass->GetDefaultObject();

		// Only what the asset of the package references gets saved.
		Scope.Object1->HardReference = TopClass;
		Scope.Object2->HardReference = MidClass;
		Scope.Object3->HardReference = BaseClass;

		// What gets saved has to be what the load is expected to give back.
		for (UClass* Class : { BaseClass, MidClass, TopClass })
		{
			VerifyDefaultObject(Test, Class);
		}
	}
}

/**
 * This test validates that loading the most derived class of a chain of three classes that are not native, while none of them is in
 * memory, serializes the nested subobjects of the default objects it is constructed from before instancing them.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FLoadingTests_NestedSubobjects_ThreeLevelClassChainColdLoad, FLoadingTests_ZenLoaderOnly_Base, TEXT("System.Engine.Loading.NestedSubobjects.ThreeLevelClassChainColdLoad"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoadingTests_NestedSubobjects_ThreeLevelClassChainColdLoad::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::NestedSubobjects;

	// The editor may restrict saving to /Engine (e.g. UEFN); the test packages are temporary, so allow saving them.
	TGuardValue<FCoreUObjectDelegates::FIsPackageOKToSaveDelegate> AllowTestPackageSave(FCoreUObjectDelegates::IsPackageOKToSaveDelegate, FCoreUObjectDelegates::FIsPackageOKToSaveDelegate());

	// The scope saves the packages then garbage collects them, which fails the test if any of the classes stays in memory.
	FLoadingTestsScope LoadingTestScope(this, [this](FLoadingTestsScope& Scope) { CreateClassChain(*this, Scope); });
	if (HasAnyErrors())
	{
		return false;
	}

	// Only the package of the most derived class is requested, the two classes it derives from are loaded as its imports.
	LoadingTestScope.LoadObjects();

	const UAsyncLoadingTests_Shared* Object1 = FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1);
	UClass* TopClass = Object1 ? Cast<UClass>(Object1->HardReference) : nullptr;
	if (!TestNotNull(TEXT("The most derived class should have been loaded"), TopClass))
	{
		return false;
	}

	UClass* MidClass = TopClass->GetSuperClass();
	UClass* BaseClass = MidClass ? MidClass->GetSuperClass() : nullptr;
	if (!TestTrue(TEXT("The most derived class should have been loaded with the two classes it derives from"), TopClass->GetName() == TopClassName && MidClass && MidClass->GetName() == MidClassName && BaseClass && BaseClass->GetName() == BaseClassName))
	{
		return false;
	}

	// A loaded class has no reference schema until one is assembled, and garbage collection needs it to see what the default objects reference.
	TopClass->AssembleReferenceTokenStream();

	bool bAreDefaultObjectsLoaded = true;
	for (UClass* Class : { BaseClass, MidClass, TopClass })
	{
		bAreDefaultObjectsLoaded &= VerifyDefaultObject(*this, Class);
	}
	return bAreDefaultObjectsLoaded;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "AssetRegistry/AssetData.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "RigVMCore/RigVMRegistry.h"
#include "RigVMModel/RigVMSchema.h"
#include "RigVMRegistryTestTypes.h"
#include "UObject/Package.h"

namespace UE::RigVM::Registry::NonNativeClassTests
{
	/**
	 * Registers the test class root (RigVMRegistryTestTypes.h) with ClassAndChildrenIncludingNonNative. Registering again is a no-op,
	 * and no other system registers these classes, so the shared editor registry is otherwise unchanged.
	 */
	static void RegisterTestClassRoot()
	{
		FRigVMRegistry_RWLock::Get().RegisterObjectTypes({
			{ URigVMRegistryTestRootObject::StaticClass(), FRigVMRegistry_NoLock::ERegisterObjectOperation::ClassAndChildrenIncludingNonNative }
		});
	}

	/** Creates a Blueprint class in the transient package, as the editor does when a user makes one */
	static UBlueprint* MakeBlueprint(UClass* InParentClass, const TCHAR* InName)
	{
		UPackage* Package = GetTransientPackage();
		return FKismetEditorUtilities::CreateBlueprint(InParentClass, Package, MakeUniqueObjectName(Package, UBlueprint::StaticClass(), InName),
			BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	}

	/** Creates a Blueprint class with exactly the given name in a package of its own, as two folders with the same asset name have */
	static UBlueprint* MakeBlueprintInOwnPackage(UClass* InParentClass, const TCHAR* InName)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/RigVMRegistryTest_%s"), *FGuid::NewGuid().ToString()));
		Package->SetFlags(RF_Transient);
		return FKismetEditorUtilities::CreateBlueprint(InParentClass, Package, InName, BPTYPE_Normal, UBlueprint::StaticClass(),
			UBlueprintGeneratedClass::StaticClass());
	}

	/** Lets the garbage collector take a Blueprint made by MakeBlueprint */
	static void DiscardBlueprint(UBlueprint* InBlueprint)
	{
		if (InBlueprint)
		{
			InBlueprint->ClearFlags(RF_Standalone);
			InBlueprint->MarkAsGarbage();
		}
	}

	static TRigVMTypeIndex GetClassTypeIndex(UClass* InClass)
	{
		return FRigVMRegistry_RWLock::Get().GetTypeIndex(FRigVMTemplateArgumentType(InClass, RigVMTypeUtils::EClassArgType::AsClass));
	}

	static TRigVMTypeIndex GetObjectTypeIndex(UClass* InClass)
	{
		return FRigVMRegistry_RWLock::Get().GetTypeIndex(FRigVMTemplateArgumentType(InClass, RigVMTypeUtils::EClassArgType::AsObject));
	}

	/** Adds the class and object types of a class, as a pin or variable of that class does */
	static void AddClassTypes(UClass* InClass)
	{
		FRigVMRegistry_RWLock::Get().FindOrAddType(FRigVMTemplateArgumentType(InClass, RigVMTypeUtils::EClassArgType::AsClass));
		FRigVMRegistry_RWLock::Get().FindOrAddType(FRigVMTemplateArgumentType(InClass, RigVMTypeUtils::EClassArgType::AsObject));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMRegistryNonNativeClasses_RootAndNativeChildAreAllowedTest,
	"RigVM.Editor.Registry.NonNativeClasses.RootAndNativeChildAreAllowed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMRegistryNonNativeClasses_RootAndNativeChildAreAllowedTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::Registry::NonNativeClassTests;

	RegisterTestClassRoot();
	FRigVMRegistry_RWLock& Registry = FRigVMRegistry_RWLock::Get();
	TestTrue(TEXT("The class root is allowed"), Registry.IsAllowedType(URigVMRegistryTestRootObject::StaticClass()));
	TestTrue(TEXT("A native child of the root is allowed"), Registry.IsAllowedType(URigVMRegistryTestNativeChildObject::StaticClass()));
	TestFalse(TEXT("The parent of the root is not allowed"), Registry.IsAllowedType(URigVMRegistryTestParentObject::StaticClass()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMRegistryNonNativeClasses_BlueprintChildIsAllowedTest,
	"RigVM.Editor.Registry.NonNativeClasses.BlueprintChildIsAllowed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMRegistryNonNativeClasses_BlueprintChildIsAllowedTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::Registry::NonNativeClassTests;

	RegisterTestClassRoot();
	UBlueprint* Blueprint = MakeBlueprint(URigVMRegistryTestRootObject::StaticClass(), TEXT("BP_RigVMRegistryTestChild"));
	ON_SCOPE_EXIT
	{
		DiscardBlueprint(Blueprint);
	};
	if (!TestNotNull(TEXT("Blueprint"), Blueprint) || !TestNotNull(TEXT("Blueprint class"), Blueprint->GeneratedClass.Get()))
	{
		return false;
	}

	FRigVMRegistry_RWLock& Registry = FRigVMRegistry_RWLock::Get();
	TestTrue(TEXT("A Blueprint child of the root is allowed"), Registry.IsAllowedType(Blueprint->GeneratedClass));
	TestFalse(TEXT("The skeleton class a compile makes is not allowed"), Registry.IsAllowedType(Blueprint->SkeletonGeneratedClass));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMRegistryNonNativeClasses_BlueprintOfRootParentIsNotAllowedTest,
	"RigVM.Editor.Registry.NonNativeClasses.BlueprintOfRootParentIsNotAllowed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMRegistryNonNativeClasses_BlueprintOfRootParentIsNotAllowedTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::Registry::NonNativeClassTests;

	RegisterTestClassRoot();
	UBlueprint* Blueprint = MakeBlueprint(URigVMRegistryTestParentObject::StaticClass(), TEXT("BP_RigVMRegistryTestParentChild"));
	ON_SCOPE_EXIT
	{
		DiscardBlueprint(Blueprint);
	};
	if (!TestNotNull(TEXT("Blueprint"), Blueprint) || !TestNotNull(TEXT("Blueprint class"), Blueprint->GeneratedClass.Get()))
	{
		return false;
	}

	TestFalse(TEXT("A Blueprint of the root's parent is not allowed"), FRigVMRegistry_RWLock::Get().IsAllowedType(Blueprint->GeneratedClass));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMRegistryNonNativeClasses_TypesAreRemovedOnUnloadTest,
	"RigVM.Editor.Registry.NonNativeClasses.TypesAreRemovedOnUnload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMRegistryNonNativeClasses_TypesAreRemovedOnUnloadTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::Registry::NonNativeClassTests;

	RegisterTestClassRoot();
	UBlueprint* Blueprint = MakeBlueprint(URigVMRegistryTestRootObject::StaticClass(), TEXT("BP_RigVMRegistryTestUnloaded"));
	ON_SCOPE_EXIT
	{
		DiscardBlueprint(Blueprint);
	};
	if (!TestNotNull(TEXT("Blueprint"), Blueprint) || !TestNotNull(TEXT("Blueprint class"), Blueprint->GeneratedClass.Get()))
	{
		return false;
	}
	UClass* Class = Blueprint->GeneratedClass;
	FRigVMRegistry_RWLock& Registry = FRigVMRegistry_RWLock::Get();

	AddClassTypes(Class);
	if (!TestTrue(TEXT("The Blueprint class becomes a class type and an object type"), GetClassTypeIndex(Class) != INDEX_NONE && GetObjectTypeIndex(Class) != INDEX_NONE))
	{
		return false;
	}
	TestTrue(TEXT("A localized registry can copy the Blueprint class"), Registry.IsSpecificallyAllowedType(Class));

	// A Blueprint class has no soft path entry, so unloading must find both of its types by object
	TArray<UObject*> UnloadingObjects = { Class };
	Registry.OnCleanupUnloadingObjects(UnloadingObjects);
	TestTrue(TEXT("The class type is removed"), GetClassTypeIndex(Class) == INDEX_NONE);
	TestTrue(TEXT("The object type is removed"), GetObjectTypeIndex(Class) == INDEX_NONE);
	TestFalse(TEXT("The Blueprint class leaves the allowed classes"), Registry.IsSpecificallyAllowedType(Class));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMRegistryNonNativeClasses_TypesAreRemovedWithTheirAssetTest,
	"RigVM.Editor.Registry.NonNativeClasses.TypesAreRemovedWithTheirAsset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMRegistryNonNativeClasses_TypesAreRemovedWithTheirAssetTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::Registry::NonNativeClassTests;

	RegisterTestClassRoot();
	UBlueprint* Blueprint = MakeBlueprint(URigVMRegistryTestRootObject::StaticClass(), TEXT("BP_RigVMRegistryTestDeleted"));
	ON_SCOPE_EXIT
	{
		DiscardBlueprint(Blueprint);
	};
	if (!TestNotNull(TEXT("Blueprint"), Blueprint) || !TestNotNull(TEXT("Blueprint class"), Blueprint->GeneratedClass.Get()))
	{
		return false;
	}
	UClass* Class = Blueprint->GeneratedClass;
	FRigVMRegistry_RWLock& Registry = FRigVMRegistry_RWLock::Get();

	AddClassTypes(Class);
	if (!TestTrue(TEXT("The Blueprint class becomes a class type and an object type"), GetClassTypeIndex(Class) != INDEX_NONE && GetObjectTypeIndex(Class) != INDEX_NONE))
	{
		return false;
	}

	// The asset registry reports the Blueprint, not its generated class
	Registry.OnAssetRemoved(FAssetData(Blueprint));
	TestTrue(TEXT("The class type is removed"), GetClassTypeIndex(Class) == INDEX_NONE);
	TestTrue(TEXT("The object type is removed"), GetObjectTypeIndex(Class) == INDEX_NONE);
	TestFalse(TEXT("The Blueprint class leaves the allowed classes"), Registry.IsSpecificallyAllowedType(Class));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMRegistryNonNativeClasses_BlueprintVariableIsSupportedTest,
	"RigVM.Editor.Registry.NonNativeClasses.BlueprintVariableIsSupported",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMRegistryNonNativeClasses_BlueprintVariableIsSupportedTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::Registry::NonNativeClassTests;

	RegisterTestClassRoot();
	UBlueprint* Blueprint = MakeBlueprint(URigVMRegistryTestRootObject::StaticClass(), TEXT("BP_RigVMRegistryTestVariable"));
	FObjectProperty* Property = new FObjectProperty(FFieldVariant(), TEXT("Value"));
	ON_SCOPE_EXIT
	{
		if (Blueprint && Blueprint->GeneratedClass)
		{
			TArray<UObject*> UnloadingObjects = { Blueprint->GeneratedClass };
			FRigVMRegistry_RWLock::Get().OnCleanupUnloadingObjects(UnloadingObjects);
		}
		DiscardBlueprint(Blueprint);
		delete Property;
	};
	if (!TestNotNull(TEXT("Blueprint"), Blueprint) || !TestNotNull(TEXT("Blueprint class"), Blueprint->GeneratedClass.Get()))
	{
		return false;
	}

	// Adding a variable node checks the variable's type this way, before any pin of that type exists
	Property->PropertyClass = Blueprint->GeneratedClass;
	const FRigVMExternalVariable Variable = FRigVMExternalVariable::Make(FGuid::NewGuid(), Property, nullptr);
	TestTrue(TEXT("A variable of a Blueprint class is supported"), GetDefault<URigVMSchema>()->SupportsExternalVariable(nullptr, &Variable));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMRegistryNonNativeClasses_SameNamedBlueprintIsRefusedTest,
	"RigVM.Editor.Registry.NonNativeClasses.SameNamedBlueprintIsRefused",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMRegistryNonNativeClasses_SameNamedBlueprintIsRefusedTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::Registry::NonNativeClassTests;

	RegisterTestClassRoot();
	UBlueprint* First = MakeBlueprintInOwnPackage(URigVMRegistryTestRootObject::StaticClass(), TEXT("BP_RigVMRegistryTestSameName"));
	UBlueprint* Second = MakeBlueprintInOwnPackage(URigVMRegistryTestRootObject::StaticClass(), TEXT("BP_RigVMRegistryTestSameName"));
	FRigVMRegistry_RWLock& Registry = FRigVMRegistry_RWLock::Get();
	ON_SCOPE_EXIT
	{
		if (First && First->GeneratedClass)
		{
			TArray<UObject*> UnloadingObjects = { First->GeneratedClass };
			Registry.OnCleanupUnloadingObjects(UnloadingObjects);
		}
		DiscardBlueprint(First);
		DiscardBlueprint(Second);
	};
	if (!TestNotNull(TEXT("First Blueprint class"), First ? First->GeneratedClass.Get() : nullptr)
		|| !TestNotNull(TEXT("Second Blueprint class"), Second ? Second->GeneratedClass.Get() : nullptr))
	{
		return false;
	}
	UClass* FirstClass = First->GeneratedClass;
	UClass* SecondClass = Second->GeneratedClass;
	if (!TestEqual(TEXT("Both Blueprint classes have the same name"), FirstClass->GetName(), SecondClass->GetName()))
	{
		return false;
	}

	const TRigVMTypeIndex FirstIndex = Registry.FindOrAddType(FRigVMTemplateArgumentType(FirstClass));
	if (!TestTrue(TEXT("The first Blueprint class becomes a type"), FirstIndex != INDEX_NONE))
	{
		return false;
	}

	AddExpectedMessage(TEXT("already has the same name"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	TestTrue(TEXT("The second Blueprint class does not get the first one's type"), Registry.FindOrAddType(FRigVMTemplateArgumentType(SecondClass)) == INDEX_NONE);
	TestTrue(TEXT("The type still belongs to the first Blueprint class"), Registry.GetType(FirstIndex).CPPTypeObject == FirstClass);
	TestFalse(TEXT("The second Blueprint class does not enter the allowed classes"), Registry.IsSpecificallyAllowedType(SecondClass));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

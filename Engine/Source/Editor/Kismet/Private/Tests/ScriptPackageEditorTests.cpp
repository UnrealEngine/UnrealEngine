// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Editor checks for types that are compiled into one module but live in another module's /Script/ package
// (the UHT ScriptPackage specifier). The RenderAssets test types (RenderAssets/Private/ScriptPackageTestTypes.h)
// are compiled into RenderAssets but are in /Script/Engine.

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "HAL/FileManager.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PackageTools.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ScriptPackageEditorTests
{
	static constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	static UClass* FindTestClass()
	{
		return FindObject<UClass>(nullptr, TEXT("/Script/Engine.ScriptPackageTestObject"));
	}

	static UScriptStruct* FindTestStruct()
	{
		return FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.ScriptPackageTestStruct"));
	}

	static UEnum* FindTestEnum()
	{
		return FindObject<UEnum>(nullptr, TEXT("/Script/Engine.EScriptPackageTestEnum"));
	}

	static FString GetFilename(const FString& PackageName)
	{
		return FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	}

	static bool Save(UPackage* Package, UObject* Asset)
	{
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.Error = GWarn;
		return UPackage::SavePackage(Package, Asset, *GetFilename(Package->GetName()), SaveArgs);
	}

	static void Unload(const FString& PackageName)
	{
		if (UPackage* Package = FindPackage(nullptr, *PackageName))
		{
			UPackageTools::UnloadPackages({ Package });
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	/** The /Script/ paths of the class imports of a loaded package, e.g. "/Script/Engine.ScriptPackageTestObject" */
	static TArray<FString> GetScriptImports(UPackage* Package)
	{
		TArray<FString> Imports;
		FLinkerLoad* Linker = FLinkerLoad::FindExistingLinkerForPackage(Package);
		if (!Linker)
		{
			return Imports;
		}
		for (const FObjectImport& Import : Linker->ImportMap)
		{
			if (Import.OuterIndex.IsImport())
			{
				const FObjectImport& Outer = Linker->Imp(Import.OuterIndex);
				const FString OuterName = Outer.ObjectName.ToString();
				if (Outer.OuterIndex.IsNull() && OuterName.StartsWith(TEXT("/Script/")))
				{
					Imports.Add(OuterName + TEXT(".") + Import.ObjectName.ToString());
				}
			}
		}
		return Imports;
	}
}

// Saves an instance of a moved class with moved struct and enum values, and a Blueprint that derives from the moved
// class, has variables of the moved struct and enum and calls a function of the moved class. Then loads both again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptPackageSaveLoadTest, "Editor.ScriptPackage.SaveAndLoad", UE::ScriptPackageEditorTests::TestFlags)
bool FScriptPackageSaveLoadTest::RunTest(const FString& Parameters)
{
	using namespace UE::ScriptPackageEditorTests;

	UClass* TestClass = FindTestClass();
	UScriptStruct* TestStruct = FindTestStruct();
	UEnum* TestEnum = FindTestEnum();
	if (!TestNotNull(TEXT("The test class is at its Engine path"), TestClass)
		|| !TestNotNull(TEXT("The test struct is at its Engine path"), TestStruct)
		|| !TestNotNull(TEXT("The test enum is at its Engine path"), TestEnum))
	{
		return false;
	}

	FStructProperty* StructProperty = CastField<FStructProperty>(TestClass->FindPropertyByName(TEXT("Struct")));
	FIntProperty* ValueProperty = CastField<FIntProperty>(TestStruct->FindPropertyByName(TEXT("Value")));
	FEnumProperty* EnumProperty = CastField<FEnumProperty>(TestStruct->FindPropertyByName(TEXT("Enum")));
	if (!TestNotNull(TEXT("The test class has its struct property"), StructProperty)
		|| !TestNotNull(TEXT("The test struct has its value property"), ValueProperty)
		|| !TestNotNull(TEXT("The test struct has its enum property"), EnumProperty))
	{
		return false;
	}

	const FString InstancePackageName = TEXT("/Game/ScriptPackageTest/SPT_Instance");
	const FString BlueprintPackageName = TEXT("/Game/ScriptPackageTest/SPT_Blueprint");
	ON_SCOPE_EXIT
	{
		Unload(InstancePackageName);
		Unload(BlueprintPackageName);
		IFileManager::Get().Delete(*GetFilename(InstancePackageName));
		IFileManager::Get().Delete(*GetFilename(BlueprintPackageName));
		IFileManager::Get().DeleteDirectory(*FPaths::GetPath(GetFilename(InstancePackageName)));
	};

	{
		UPackage* Package = CreatePackage(*InstancePackageName);
		UObject* Instance = NewObject<UObject>(Package, TestClass, TEXT("SPT_Instance"), RF_Public | RF_Standalone);
		void* StructData = StructProperty->ContainerPtrToValuePtr<void>(Instance);
		ValueProperty->SetPropertyValue_InContainer(StructData, 42);
		EnumProperty->GetUnderlyingProperty()->SetIntPropertyValue(EnumProperty->ContainerPtrToValuePtr<void>(StructData), (int64)1);
		TestTrue(TEXT("The instance saves"), Save(Package, Instance));
	}

	{
		UPackage* Package = CreatePackage(*BlueprintPackageName);
		UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(TestClass, Package, TEXT("SPT_Blueprint"), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
		if (!TestNotNull(TEXT("A Blueprint of the moved class is created"), Blueprint))
		{
			return false;
		}

		FEdGraphPinType StructPinType;
		StructPinType.PinCategory = UEdGraphSchema_K2::PC_Struct;
		StructPinType.PinSubCategoryObject = TestStruct;
		TestTrue(TEXT("A variable of the moved struct is added"), FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("StructVariable"), StructPinType));

		FEdGraphPinType EnumPinType;
		EnumPinType.PinCategory = UEdGraphSchema_K2::PC_Byte;
		EnumPinType.PinSubCategoryObject = TestEnum;
		TestTrue(TEXT("A variable of the moved enum is added"), FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("EnumVariable"), EnumPinType));

		UEdGraph* EventGraph = Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0].Get() : nullptr;
		if (TestNotNull(TEXT("The Blueprint has an event graph"), EventGraph))
		{
			FGraphNodeCreator<UK2Node_CallFunction> NodeCreator(*EventGraph);
			UK2Node_CallFunction* CallNode = NodeCreator.CreateNode();
			CallNode->SetFromFunction(TestClass->FindFunctionByName(TEXT("Twice")));
			NodeCreator.Finalize();
		}

		FKismetEditorUtilities::CompileBlueprint(Blueprint);
		TestTrue(TEXT("The Blueprint compiles"), Blueprint->Status != BS_Error);
		TestTrue(TEXT("The Blueprint saves"), Save(Package, Blueprint));
	}

	Unload(InstancePackageName);
	Unload(BlueprintPackageName);
	TestNull(TEXT("The instance is unloaded"), FindPackage(nullptr, *InstancePackageName));

	{
		UPackage* Package = LoadPackage(nullptr, *InstancePackageName, LOAD_None);
		UObject* Instance = Package ? FindObject<UObject>(Package, TEXT("SPT_Instance")) : nullptr;
		if (TestNotNull(TEXT("The instance loads"), Instance))
		{
			TestTrue(TEXT("The instance has the moved class"), Instance->GetClass() == TestClass);
			const void* StructData = StructProperty->ContainerPtrToValuePtr<void>(Instance);
			TestEqual(TEXT("The moved struct value loads"), ValueProperty->GetPropertyValue_InContainer(StructData), 42);
			TestEqual(TEXT("The moved enum value loads"), EnumProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(EnumProperty->ContainerPtrToValuePtr<void>(StructData)), (int64)1);
			const TArray<FString> Imports = GetScriptImports(Package);
			AddInfo(FString::Printf(TEXT("Instance script imports: %s"), *FString::Join(Imports, TEXT(", "))));
			TestTrue(TEXT("The instance imports the class from /Script/Engine"), Imports.Contains(TEXT("/Script/Engine.ScriptPackageTestObject")));
		}
	}

	{
		UPackage* Package = LoadPackage(nullptr, *BlueprintPackageName, LOAD_None);
		UBlueprint* Blueprint = Package ? FindObject<UBlueprint>(Package, TEXT("SPT_Blueprint")) : nullptr;
		if (TestNotNull(TEXT("The Blueprint loads"), Blueprint))
		{
			TestTrue(TEXT("The Blueprint's parent is the moved class"), Blueprint->ParentClass == TestClass);
			UClass* GeneratedClass = Blueprint->GeneratedClass;
			FStructProperty* StructVariable = GeneratedClass ? CastField<FStructProperty>(GeneratedClass->FindPropertyByName(TEXT("StructVariable"))) : nullptr;
			// An enum class variable is an FEnumProperty, an old style byte enum variable an FByteProperty
			FProperty* EnumVariable = GeneratedClass ? GeneratedClass->FindPropertyByName(TEXT("EnumVariable")) : nullptr;
			const UEnum* EnumVariableEnum = nullptr;
			if (const FEnumProperty* EnumVariableProperty = CastField<FEnumProperty>(EnumVariable))
			{
				EnumVariableEnum = EnumVariableProperty->GetEnum();
			}
			else if (const FByteProperty* ByteVariableProperty = CastField<FByteProperty>(EnumVariable))
			{
				EnumVariableEnum = ByteVariableProperty->Enum;
			}
			AddInfo(FString::Printf(TEXT("Enum variable: %s"), EnumVariable ? *EnumVariable->GetClass()->GetName() : TEXT("missing")));
			TestTrue(TEXT("The struct variable has the moved struct"), StructVariable && StructVariable->Struct == TestStruct);
			TestTrue(TEXT("The enum variable has the moved enum"), EnumVariableEnum == TestEnum);

			bool bHasCallNode = false;
			for (UEdGraph* Graph : Blueprint->UbergraphPages)
			{
				for (UEdGraphNode* Node : Graph->Nodes)
				{
					if (UK2Node_CallFunction* CallNode = Cast<UK2Node_CallFunction>(Node))
					{
						bHasCallNode |= CallNode->GetTargetFunction() == TestClass->FindFunctionByName(TEXT("Twice"));
					}
				}
			}
			TestTrue(TEXT("The call to the moved class's function resolves"), bHasCallNode);

			FKismetEditorUtilities::CompileBlueprint(Blueprint);
			TestTrue(TEXT("The loaded Blueprint compiles"), Blueprint->Status != BS_Error);
			const TArray<FString> Imports = GetScriptImports(Package);
			AddInfo(FString::Printf(TEXT("Blueprint script imports: %s"), *FString::Join(Imports, TEXT(", "))));
			TestTrue(TEXT("The Blueprint imports the class from /Script/Engine"), Imports.Contains(TEXT("/Script/Engine.ScriptPackageTestObject")));
			TestFalse(TEXT("The Blueprint imports nothing from /Script/RenderAssets"), Imports.ContainsByPredicate([](const FString& Import) { return Import.StartsWith(TEXT("/Script/RenderAssets.ScriptPackageTest")); }));
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessTestAssets.h"

#if WITH_TESTS && !defined(PLATFORM_COMPILER_IWYU)

#include "NessTestTypes.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Internationalization/StringTableRegistry.h"
#include "Misc/DateTime.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/Paths.h"
#include "Serialization/LargeMemoryReader.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectGlobalsInternal.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectThreadContext.h"

#if WITH_EDITOR
#include "Blueprint/BlueprintSupport.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/StructureEditorUtils.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UObject/UnrealType.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"
#endif

namespace Ness::UE
{

static FString GetTestMountpoint()
{
	static FString TestMountpoint = TEXT("/Test/");
	return TestMountpoint;
}

template<typename T>
T* CreateTestAsset(const FString& AssetName, T* Template = nullptr)
{
	const FString PackageName = GetTestMountpoint() / AssetName;
	UPackage* Package = CreatePackage(*PackageName);

	T* Asset = NewObject<T>(Package, T::StaticClass(), *AssetName, RF_Public | RF_Standalone, Template);
	check(Asset);
	FAssetRegistryModule::AssetCreated(Asset);

	Package->ClearPackageFlags(PKG_NewlyCreated);
	Package->SetFlags(RF_Public | RF_WasLoaded);

	return Asset;
}

#if WITH_EDITOR
static UUserDefinedStruct* CreateUserDefinedStruct()
{
	// Fixed GUIDs — must not change between runs (UDS identity is GUID-based).
	static constexpr FGuid UDSGuid         { 0xA1B2C3D4, 0x11223344, 0x55667788, 0x99AABBCC };
	static constexpr FGuid VarGuid_X       { 0x00000001, 0x00000000, 0x00000000, 0x00000000 };
	static constexpr FGuid VarGuid_bFlag   { 0x00000002, 0x00000000, 0x00000000, 0x00000000 };
	static constexpr FGuid VarGuid_Label   { 0x00000003, 0x00000000, 0x00000000, 0x00000000 };

	const FString PackageName = GetTestMountpoint() / "NessTestUDS";
	UPackage* Package = CreatePackage(*PackageName);

	UUserDefinedStruct* UDS = NewObject<UUserDefinedStruct>(Package, TEXT("NessTestUDS"), RF_Public | RF_Standalone);
	UUserDefinedStructEditorData* EditorData = NewObject<UUserDefinedStructEditorData>(UDS, NAME_None, RF_Transactional);
	UDS->EditorData = EditorData;
	EditorData->MetaData.Add(FBlueprintTags::BlueprintType, TEXT("true"));

	{
		FStructVariableDescription& Var = EditorData->VariablesDescriptions.AddDefaulted_GetRef();
		Var.VarGuid      = VarGuid_X;
		Var.VarName      = FName("X");
		Var.FriendlyName = TEXT("X");
		Var.Category     = FName("int");
		Var.DefaultValue = TEXT("0");
	}

	{
		FStructVariableDescription& Var = EditorData->VariablesDescriptions.AddDefaulted_GetRef();
		Var.VarGuid      = VarGuid_bFlag;
		Var.VarName      = FName("bFlag");
		Var.FriendlyName = TEXT("bFlag");
		Var.Category     = FName("bool");
		Var.DefaultValue = TEXT("false");
	}

	{
		FStructVariableDescription& Var = EditorData->VariablesDescriptions.AddDefaulted_GetRef();
		Var.VarGuid      = VarGuid_Label;
		Var.VarName      = FName("Label");
		Var.FriendlyName = TEXT("Label");
		Var.Category     = FName("name");
		Var.DefaultValue = TEXT("RandomUDSName");
	}

	UDS->Guid = UDSGuid;
	UDS->Bind();
	UDS->StaticLink(true);
	UDS->Status = UDSS_UpToDate;
	FStructureEditorUtils::CompileStructure(UDS);

	FAssetRegistryModule::AssetCreated(UDS);
	Package->ClearPackageFlags(PKG_NewlyCreated);
	Package->SetFlags(RF_Public | RF_WasLoaded);

	return UDS;
}

static UBlueprint* CreateUDSTestClass(UUserDefinedStruct* UDS)
{
	const FString PackageName = GetTestMountpoint() / "NessUDSTestClass";
	UPackage* Package = CreatePackage(*PackageName);

	UBlueprintGeneratedClass* BPGC = NewObject<UBlueprintGeneratedClass>(Package, FName("NessUDSTestClass_C"), RF_Public | RF_Standalone);
	BPGC->ClassFlags = CLASS_CompiledFromBlueprint;
	BPGC->ClassWithin = UObject::StaticClass();
	BPGC->ClassConstructor = UObject::StaticClass()->ClassConstructor;
	BPGC->CppClassStaticFunctions = UObject::StaticClass()->CppClassStaticFunctions;
	BPGC->SetSuperStruct(UObject::StaticClass());

	UBlueprint* Blueprint = NewObject<UBlueprint>(Package, FName("NessUDSTestClass"), RF_Public | RF_Standalone);
	Blueprint->ParentClass      = UObject::StaticClass();
	Blueprint->BlueprintType    = BPTYPE_Normal;
	Blueprint->Status              = BS_UpToDate;
	Blueprint->bHasBeenRegenerated = true;
	Blueprint->GeneratedClass   = BPGC;
	BPGC->ClassGeneratedBy      = Blueprint;

	static const FName PinCategoryStruct("struct");
	static const FName PinCategoryString("string");

	{
		FBPVariableDescription& Var = Blueprint->NewVariables.AddDefaulted_GetRef();
		Var.VarName                      = FName("UDSField");
		Var.VarGuid                      = FGuid(0xBBBB0001, 0, 0, 0);
		Var.FriendlyName                 = TEXT("UDS Field");
		Var.VarType.PinCategory          = PinCategoryStruct;
		Var.VarType.PinSubCategoryObject = UDS;
		Var.VarType.ContainerType        = EPinContainerType::None;
		Var.PropertyFlags                = CPF_Edit | CPF_BlueprintVisible;
	}

	{
		FBPVariableDescription& Var = Blueprint->NewVariables.AddDefaulted_GetRef();
		Var.VarName                      = FName("UDSArray");
		Var.VarGuid                      = FGuid(0xBBBB0002, 0, 0, 0);
		Var.FriendlyName                 = TEXT("UDS Array");
		Var.VarType.PinCategory          = PinCategoryStruct;
		Var.VarType.PinSubCategoryObject = UDS;
		Var.VarType.ContainerType        = EPinContainerType::Array;
		Var.PropertyFlags                = CPF_Edit | CPF_BlueprintVisible;
	}

	{
		FBPVariableDescription& Var = Blueprint->NewVariables.AddDefaulted_GetRef();
		Var.VarName                                          = FName("UDSMap");
		Var.VarGuid                                          = FGuid(0xBBBB0003, 0, 0, 0);
		Var.FriendlyName                                     = TEXT("UDS Map");
		Var.VarType.PinCategory                              = PinCategoryString;
		Var.VarType.ContainerType                            = EPinContainerType::Map;
		Var.VarType.PinValueType.TerminalCategory            = PinCategoryStruct;
		Var.VarType.PinValueType.TerminalSubCategoryObject   = UDS;
		Var.PropertyFlags                                    = CPF_Edit | CPF_BlueprintVisible;
	}

	// Direct inline UDS struct member (no FInstancedStruct wrapper — mirrors a real Blueprint variable)
	FStructProperty* UDSFieldProp = new FStructProperty(BPGC, FName("UDSField"));
	UDSFieldProp->Struct = UDS;
	UDSFieldProp->ArrayDim = 1;
	UDSFieldProp->PropertyFlags = CPF_Edit | CPF_BlueprintVisible;

	// Array of inline UDS structs
	FArrayProperty* UDSArrayProp = new FArrayProperty(BPGC, FName("UDSArray"));
	UDSArrayProp->ArrayDim = 1;
	UDSArrayProp->PropertyFlags = CPF_Edit | CPF_BlueprintVisible;
	FStructProperty* UDSArrayInner = new FStructProperty(UDSArrayProp, NAME_None);
	UDSArrayInner->Struct = UDS;
	UDSArrayInner->ArrayDim = 1;
	UDSArrayProp->Inner = UDSArrayInner;

	// Map from FString key to inline UDS struct value
	FMapProperty* UDSMapProp = new FMapProperty(BPGC, FName("UDSMap"));
	UDSMapProp->ArrayDim = 1;
	UDSMapProp->PropertyFlags = CPF_Edit | CPF_BlueprintVisible;
	FStrProperty* UDSMapKeyProp = new FStrProperty(UDSMapProp, NAME_None);
	UDSMapKeyProp->ArrayDim = 1;
	UDSMapKeyProp->SetPropertyFlags(CPF_HasGetValueTypeHash);
	UDSMapProp->KeyProp = UDSMapKeyProp;
	FStructProperty* UDSMapValueProp = new FStructProperty(UDSMapProp, FName("UDSMap_Value"));
	UDSMapValueProp->Struct = UDS;
	UDSMapValueProp->ArrayDim = 1;
	UDSMapProp->ValueProp = UDSMapValueProp;

	// AddCppProperty prepends, so add in reverse order to get UDSFieldProp first
	BPGC->AddCppProperty(UDSMapProp);
	BPGC->AddCppProperty(UDSArrayProp);
	BPGC->AddCppProperty(UDSFieldProp);
	BPGC->StaticLink(true);
	BPGC->GetDefaultObject(true);
	BPGC->UpdateCustomPropertyListForPostConstruction();

	FAssetRegistryModule::AssetCreated(Blueprint);
	Package->ClearPackageFlags(PKG_NewlyCreated);
	Package->SetFlags(RF_Public | RF_WasLoaded);

	return Blueprint;
}
#endif // WITH_EDITOR

TArray<UObject*> CreateTestAssets()
{
	FPackageName::RegisterMountPoint(GetTestMountpoint(), FPaths::ProjectContentDir() / GetTestMountpoint());

	TArray<UObject*> Assets;

	UNessTestEmptyDataAsset* EmptyAsset = CreateTestAsset<UNessTestEmptyDataAsset>(TEXT("NessTestEmptyDataAsset"));
	Assets.Add(EmptyAsset);

	{
		UNessInstancedStructTestAsset* TestAsset = CreateTestAsset<UNessInstancedStructTestAsset>(TEXT("NessInstancedStructTestAssetModified"));
		{
			FNessInstancedStructTestSchemaA& InstancedStruct = TestAsset->StructA.GetMutable<FNessInstancedStructTestSchemaA>();
			InstancedStruct.bValue = true;
			InstancedStruct.X++;
		}
		
		{
			FNessInstancedStructTestSchemaB& InstancedStruct = TestAsset->StructB.GetMutable<FNessInstancedStructTestSchemaB>();
			InstancedStruct.Count++;
			InstancedStruct.Label = FName("Modified");
		}

		{
			FNessInstancedStructTestCustomBound& InstancedStruct = TestAsset->StructC.GetMutable<FNessInstancedStructTestCustomBound>();
			InstancedStruct.bValue = true;
			InstancedStruct.Id++;
		}

		{
			FNessInstancedStructTestSchemaA& InstancedStruct = TestAsset->MixedArray[0].GetMutable<FNessInstancedStructTestSchemaA>();
			InstancedStruct.X+=1;
			InstancedStruct.Y+=2;
			InstancedStruct.Z+=3;
		}
		
		{
			FNessInstancedStructTestSchemaB& InstancedStruct = TestAsset->MixedArray[1].GetMutable<FNessInstancedStructTestSchemaB>();
			InstancedStruct = FNessInstancedStructTestSchemaB();

			InstancedStruct.Label = FName("Modified2");
		}
		
		{
			FNessInstancedStructTestCustomBound& InstancedStruct = TestAsset->MixedArray[2].GetMutable<FNessInstancedStructTestCustomBound>();
			InstancedStruct.bValue = true;
			InstancedStruct.Id++;
		}

		{
			TestAsset->MixedArray[3].InitializeAs<FNessInstancedStructTestSchemaB>();
			FNessInstancedStructTestSchemaB& InstancedStruct = TestAsset->MixedArray[3].GetMutable<FNessInstancedStructTestSchemaB>();
			InstancedStruct.Label = FName("Modified3");
		}

		{
			TestAsset->MixedArray.Add(FInstancedStruct::Make<FNessInstancedStructTestSchemaA>(FNessInstancedStructTestSchemaA({ {true}, 20.f, 21.f, 22.f })));
		}
		
		{
			FNessInstancedStructTestSchemaA& InstancedStruct = TestAsset->BaseStruct.GetMutable<FNessInstancedStructTestSchemaA>();
			InstancedStruct.X+=2;
			InstancedStruct.Y+=3;
			InstancedStruct.Z+=4;
		}

		{
			TestAsset->EmptyStruct.InitializeAs<FNessInstancedStructTestCustomBound>(FNessInstancedStructTestCustomBound{ { true }, 12 });
		}

		{
			FNessInstancedStructTestSchemaA& InstancedStruct = TestAsset->StructContainer[0].Get<FNessInstancedStructTestSchemaA>();
			InstancedStruct.X += 1;
			InstancedStruct.Y += 2;
			InstancedStruct.Z += 3;
		}

		{
			FNessInstancedStructTestSchemaB& InstancedStruct = TestAsset->StructContainer[1].Get<FNessInstancedStructTestSchemaB>();
			InstancedStruct = FNessInstancedStructTestSchemaB();
			InstancedStruct.Label = FName("ModifiedContainer");
		}

		{
			FNessInstancedStructTestCustomBound& InstancedStruct = TestAsset->StructContainer[2].Get<FNessInstancedStructTestCustomBound>();
			InstancedStruct.bValue = false;
			InstancedStruct.Id++;
		}

		{
			TestAsset->StructContainer.RemoveAt(3, 1);
			TestAsset->StructContainer.InsertAt(3, TArray<FInstancedStruct>{
				FInstancedStruct::Make<FNessInstancedStructTestSchemaB>(FNessInstancedStructTestSchemaB{ { false }, 22, FName("ModifiedContainer2") }),
			});
		}

		{
			FNessInstancedStructTestSchemaWithRef& InstancedStruct = TestAsset->StructContainer[4].Get<FNessInstancedStructTestSchemaWithRef>();
			InstancedStruct.AssetRef = EmptyAsset;
		}

		Assets.Add(TestAsset);

		TestAsset = CreateTestAsset<UNessInstancedStructTestAsset>(TEXT("NessInstancedStructTestAssetNotModified"));

		Assets.Add(TestAsset);
	}

	{
		UNessPropertyBagTestAsset* BagTestAsset = CreateTestAsset<UNessPropertyBagTestAsset>(TEXT("NessPropertyBagTestAssetModified"));

		BagTestAsset->Bag.SetValueBool(UNessPropertyBagTestAsset::IsActiveName, false);
		BagTestAsset->Bag.SetValueFloat(UNessPropertyBagTestAsset::TemperatureName, 451.0f);
		BagTestAsset->Bag.SetValueInt32(UNessPropertyBagTestAsset::CountName, 99);
		BagTestAsset->Bag.SetValueName(UNessPropertyBagTestAsset::LabelName, FName("Modified"));

		BagTestAsset->EmptyBag.AddProperties({
			{ FName("bEnabled"), EPropertyBagPropertyType::Bool   },
			{ FName("Score"),    EPropertyBagPropertyType::Double },
		});
		BagTestAsset->EmptyBag.SetValueBool(FName("bEnabled"), true);
		BagTestAsset->EmptyBag.SetValueDouble(FName("Score"), 3.14);

		Assets.Add(BagTestAsset);

		BagTestAsset = CreateTestAsset<UNessPropertyBagTestAsset>(TEXT("NessPropertyBagTestAssetNotModified"));
		Assets.Add(BagTestAsset);
	}

	{
		// Register a string table so the StringTableEntry case resolves on load.
		const FName StringTableId = TEXT("NessTextTestStringTable");
		if (!FStringTableRegistry::Get().FindStringTable(StringTableId))
		{
			FStringTableRegistry::Get().Internal_NewLocTable(StringTableId, TEXT("NessTextTest"));
			FStringTableRegistry::Get().Internal_SetLocTableEntry(StringTableId, TEXT("TableKey"), TEXT("String table entry value"));
		}

		UNessTextTestAsset* TestAsset = CreateTestAsset<UNessTextTestAsset>(TEXT("NessTextTestAssetModified"));

		// Initialize every FText differently from the CDO so the saved instance carries a delta.
		TestAsset->EmptyOverrideText = FText::GetEmpty();
		TestAsset->CultureInvariantText = INVTEXT("ModifiedInvariant");
		TestAsset->LocalizedText = NSLOCTEXT("NessTextTest", "ModifiedKey", "Modified localized source");
		TestAsset->StringTableText = FText::FromStringTable(StringTableId, TEXT("TableKey"));
		TestAsset->NamedFormatText = FText::Format(NSLOCTEXT("NessTextTest", "ModifiedNamedFormat", "Modified {Name} has {Count}"), FFormatNamedArguments{ { TEXT("Name"), FText::FromString(TEXT("Modified")) }, { TEXT("Count"), FText::AsNumber(42) } });
		TestAsset->OrderedFormatText = FText::Format(NSLOCTEXT("NessTextTest", "ModifiedOrderedFormat", "Modified {0} of {1}"), FText::FromString(TEXT("seven")), FText::AsNumber(11));
		TestAsset->NumberText = FText::AsNumber(1234567);
		TestAsset->PercentText = FText::AsPercent(0.42);
		TestAsset->CurrencyText = FText::AsCurrencyBase(650, TEXT("EUR"));
		TestAsset->DateText = FText::AsDate(FDateTime(2024, 6, 12), EDateTimeStyle::Default, TEXT(""));
		TestAsset->TimeText = FText::AsTime(FDateTime(2024, 6, 12, 13, 45, 30), EDateTimeStyle::Default, TEXT(""));
		TestAsset->DateTimeText = FText::AsDateTime(FDateTime(2024, 6, 12, 13, 45, 30), EDateTimeStyle::Default, EDateTimeStyle::Default, TEXT(""));
		TestAsset->TransformText = FText::FromString(TEXT("MODIFIED")).ToLower();

		// Mirror every kind set above so range elements reconstruct through each per-kind binding.
		TestAsset->TextArray = {
			TestAsset->EmptyText,
			TestAsset->CultureInvariantText,
			TestAsset->LocalizedText,
			TestAsset->StringTableText,
			TestAsset->NamedFormatText,
			TestAsset->OrderedFormatText,
			TestAsset->NumberText,
			TestAsset->PercentText,
			TestAsset->CurrencyText,
			TestAsset->DateText,
			TestAsset->TimeText,
			TestAsset->DateTimeText,
			TestAsset->TransformText
		};

		const FTopLevelAssetPath SoftAssetPath(TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"));
		const FSoftObjectPath SoftPath(SoftAssetPath);
		const FSoftObjectPath SoftPathWithSubPath(SoftAssetPath, TEXT("Outer.Inner"));

		TestAsset->SoftPath = SoftPath;
		TestAsset->SoftPathWithSubPath = SoftPathWithSubPath;
		TestAsset->ClearedSoftPath.Reset();
		TestAsset->SoftPtr = SoftPath;
		TestAsset->ClearedSoftPtr.Reset();
		TestAsset->SoftPathArray = { SoftPath, FSoftObjectPath(), SoftPathWithSubPath };
		TestAsset->SoftPtrArray = { TSoftObjectPtr<UObject>(SoftPath), TSoftObjectPtr<UObject>(), TSoftObjectPtr<UObject>(SoftPathWithSubPath) };

		Assets.Add(TestAsset);

		TestAsset = CreateTestAsset<UNessTextTestAsset>(TEXT("NessTextTestAssetNotModified"));
		Assets.Add(TestAsset);
	}

#if WITH_EDITOR
	{
		UUserDefinedStruct* UDS = CreateUserDefinedStruct();
		Assets.Add(UDS);

		UBlueprint* Blueprint = CreateUDSTestClass(UDS);
		Assets.Add(Blueprint);
		UBlueprintGeneratedClass* BPGC = CastChecked<UBlueprintGeneratedClass>(Blueprint->GeneratedClass);

		FStructProperty* UDSFieldProp = CastField<FStructProperty>(BPGC->FindPropertyByName(FName("UDSField")));
		FArrayProperty*  UDSArrayProp = CastField<FArrayProperty>(BPGC->FindPropertyByName(FName("UDSArray")));
		FMapProperty*    UDSMapProp   = CastField<FMapProperty>(BPGC->FindPropertyByName(FName("UDSMap")));
		check(UDSFieldProp && UDSArrayProp && UDSMapProp);

		auto CreateBPGCInstance = [&](const FString& AssetName) -> UObject*
		{
			UPackage* Package = CreatePackage(*(GetTestMountpoint() / AssetName));
			UObject* Instance = NewObject<UObject>(Package, BPGC, *AssetName, RF_Public | RF_Standalone);
			FAssetRegistryModule::AssetCreated(Instance);
			Package->ClearPackageFlags(PKG_NewlyCreated);
			Package->SetFlags(RF_Public | RF_WasLoaded);
			return Instance;
		};

		// Not-modified: default UDS values — exercises the Ness::UE UDS binding path with no overrides.
		Assets.Add(CreateBPGCInstance(TEXT("NessUDSTestNotModified")));

		// Modified: non-default field values and one array entry with bool set.
		{
			UObject* Instance = CreateBPGCInstance(TEXT("NessUDSTestModified"));

			// Modify the single inline UDS field
			uint8* FieldMemory = UDSFieldProp->ContainerPtrToValuePtr<uint8>(Instance);
			for (TFieldIterator<FProperty> PropIt(UDS); PropIt; ++PropIt)
			{
				if (FIntProperty* IntProp = CastField<FIntProperty>(*PropIt))
				{
					IntProp->SetPropertyValue(IntProp->ContainerPtrToValuePtr<void>(FieldMemory), 42);
				}
				else if (FBoolProperty* BoolProp = CastField<FBoolProperty>(*PropIt))
				{
					BoolProp->SetPropertyValue(BoolProp->ContainerPtrToValuePtr<void>(FieldMemory), true);
				}
			}

			// Add one array entry and set its bool property
			FScriptArrayHelper ArrayHelper(UDSArrayProp, UDSArrayProp->ContainerPtrToValuePtr<void>(Instance));
			ArrayHelper.AddValue();
			uint8* EntryMemory = static_cast<uint8*>(ArrayHelper.GetRawPtr(0));
			for (TFieldIterator<FProperty> PropIt(UDS); PropIt; ++PropIt)
			{
				if (FBoolProperty* BoolProp = CastField<FBoolProperty>(*PropIt))
				{
					BoolProp->SetPropertyValue(BoolProp->ContainerPtrToValuePtr<void>(EntryMemory), true);
					break;
				}
			}

			// Add one map entry: key = "TestKey", value with bool set to true
			{
				FScriptMapHelper MapHelper(UDSMapProp, UDSMapProp->ContainerPtrToValuePtr<void>(Instance));
				const int32 Idx = MapHelper.AddDefaultValue_Invalid_NeedsRehash();

				CastFieldChecked<FStrProperty>(UDSMapProp->KeyProp)->SetPropertyValue(MapHelper.GetKeyPtr(Idx), TEXT("TestKey"));

				uint8* MapEntryMemory = MapHelper.GetValuePtr(Idx);
				for (TFieldIterator<FProperty> PropIt(UDS); PropIt; ++PropIt)
				{
					if (FBoolProperty* BoolProp = CastField<FBoolProperty>(*PropIt))
					{
						BoolProp->SetPropertyValue(BoolProp->ContainerPtrToValuePtr<void>(MapEntryMemory), true);
						break;
					}
				}

				MapHelper.Rehash();
			}

			Assets.Add(Instance);
		}
	}
#endif // WITH_EDITOR

	return Assets;
}

} // namespace Ness::UE

#else

namespace Ness::UE
{

TArray<UObject*> CreateTestAssets()
{
	return {};
}

}

#endif // WITH_TESTS && !defined(PLATFORM_COMPILER_IWYU)

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Assets/VerseMaterialReflection.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseMaterialAccessorStorageNameTest,
	"System.Verse.Material.AccessorStorageNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FVerseMaterialAccessorStorageNameTest::RunTest(const FString& Parameters)
{
	// The getter/setter backing store generated for a public var: "<mangled public name>__Internal".
	const auto StorageName = [](FStringView VerseName)
	{
		return FName(Verse::Names::VersePropToUEName(VerseName) + TEXT("__Internal"));
	};
	// Heap allocated, as FField's class pointer is only set by its operator new: a stack-constructed property reads garbage
	// from GetClass(), so any IsA check on it is unreliable.
	const auto NewProperty = [](FName PropertyName)
	{
		return TUniquePtr<FFloatProperty>(new FFloatProperty(FFieldVariant(), PropertyName));
	};
	const auto PublicName = [&NewProperty](FName PropertyName)
	{
		return verse::MaterialReflection::GetAccessorStoragePublicName(NewProperty(PropertyName).Get()).ToString();
	};
	const auto QualifiedName = [&NewProperty](FName PropertyName)
	{
		return verse::MaterialReflection::GetAccessorStorageQualifiedName(NewProperty(PropertyName).Get()).ToString();
	};

	// Only full paths are encoded, so a plain name must come back exactly as authored.  Each of these has an underscore that
	// DecodeName would read as an escape code:  _R ")", _M ",", _N ":", _P "^", _ab a hex byte, and __ a single underscore.
	const TCHAR* PlainNames[] = { TEXT("Roughness"), TEXT("Base_Roughness"), TEXT("Emissive_Mask"), TEXT("Detail_Normal"),
		TEXT("Tint_Power"), TEXT("Layer_ab"), TEXT("A__B") };
	for (const TCHAR* Name : PlainNames)
	{
		TestEqual(*FString::Printf(TEXT("Public name of plain '%s'"), Name), PublicName(StorageName(Name)), FString(Name));
		TestEqual(*FString::Printf(TEXT("Qualified name of plain '%s'"), Name), QualifiedName(StorageName(Name)), FString(Name));
	}

	// An interface member is stored under its encoded, interface-qualified name.
	const FString InterfaceField = TEXT("(/some.com/Module/my_interface:)MyField");
	TestEqual(TEXT("Public name of an interface field drops the qualifier"), PublicName(StorageName(InterfaceField)), FString(TEXT("MyField")));
	TestEqual(TEXT("Qualified name of an interface field keeps it"), QualifiedName(StorageName(InterfaceField)), InterfaceField);
	TestEqual(TEXT("Public name of an underscored interface field"),
		PublicName(StorageName(TEXT("(/some.com/Module/my_interface:)Base_Roughness"))), FString(TEXT("Base_Roughness")));

	/**
	* A material parameter must be declared on a reflected material class.  This stand-in is only ever an owner, never
	* linked or instantiated, and is only parented to verse::material for the duration of the test, so class lookups that
	* walk verse::material's subclasses never see it outside the test.
	*/
	UClass* ReflectedMaterialClass = NewObject<UClass>(GetTransientPackage(), NAME_None, RF_Transient);
	ReflectedMaterialClass->SetSuperStruct(verse::material::StaticClass());
	ON_SCOPE_EXIT
	{
		ReflectedMaterialClass->SetSuperStruct(UObject::StaticClass());
		ReflectedMaterialClass->MarkAsGarbage();
	};

	const auto MaterialParamName = [](UStruct* Owner, FName PropertyName, EPropertyFlags Flags, bool bQualified)
	{
		const TUniquePtr<FFloatProperty> Property(new FFloatProperty(Owner ? FFieldVariant(Owner) : FFieldVariant(), PropertyName));
		Property->SetPropertyFlags(Flags);
		return (bQualified ? verse::MaterialReflection::GetMaterialParamQualifiedName(Property.Get())
						   : verse::MaterialReflection::GetMaterialParamPublicName(Property.Get())).ToString();
	};
	const FName AccessorParam = StorageName(TEXT("Base_Roughness"));
	const FName InterfaceAccessorParam = StorageName(InterfaceField);
	const FName PlainParam(TEXT("Base_Roughness"));

	// Getter/setter reflection uses the backing store's name, plain var reflection the editable var's.
	TestEqual(TEXT("Accessor param on a reflected material class"),
		MaterialParamName(ReflectedMaterialClass, AccessorParam, CPF_None, false), FString(TEXT("Base_Roughness")));
	TestEqual(TEXT("Plain param on a reflected material class"),
		MaterialParamName(ReflectedMaterialClass, PlainParam, CPF_Edit, false), FString(TEXT("Base_Roughness")));
	TestEqual(TEXT("Qualified name of an interface accessor param"),
		MaterialParamName(ReflectedMaterialClass, InterfaceAccessorParam, CPF_None, true), InterfaceField);
	TestEqual(TEXT("Qualified name of a plain param"),
		MaterialParamName(ReflectedMaterialClass, PlainParam, CPF_Edit, true), FString(TEXT("Base_Roughness")));

	// A backing store emitted as @editable keeps its accessor names.
	TestEqual(TEXT("Editable accessor param on a reflected material class"),
		MaterialParamName(ReflectedMaterialClass, AccessorParam, CPF_Edit, false), FString(TEXT("Base_Roughness")));
	TestEqual(TEXT("Public name of an editable interface accessor param"),
		MaterialParamName(ReflectedMaterialClass, InterfaceAccessorParam, CPF_Edit, false), FString(TEXT("MyField")));
	TestEqual(TEXT("Qualified name of an editable interface accessor param"),
		MaterialParamName(ReflectedMaterialClass, InterfaceAccessorParam, CPF_Edit, true), InterfaceField);
	TestEqual(TEXT("Non-editable plain property on a reflected material class"),
		MaterialParamName(ReflectedMaterialClass, PlainParam, CPF_None, false), FString(TEXT("None")));

	// The same properties declared anywhere else aren't params.
	TestEqual(TEXT("Accessor param on verse::material itself"),
		MaterialParamName(verse::material::StaticClass(), AccessorParam, CPF_None, false), FString(TEXT("None")));
	TestEqual(TEXT("Plain param on verse::material itself"),
		MaterialParamName(verse::material::StaticClass(), PlainParam, CPF_Edit, false), FString(TEXT("None")));
	TestEqual(TEXT("Accessor param on a non-material class"),
		MaterialParamName(UObject::StaticClass(), AccessorParam, CPF_None, false), FString(TEXT("None")));
	TestEqual(TEXT("Qualified name of an interface accessor param on a non-material class"),
		MaterialParamName(UObject::StaticClass(), InterfaceAccessorParam, CPF_None, true), FString(TEXT("None")));
	TestEqual(TEXT("Accessor param with no owner"),
		MaterialParamName(nullptr, AccessorParam, CPF_None, false), FString(TEXT("None")));

	// Anything that isn't a mangled "__Internal" backing store has no accessor name.
	TestEqual(TEXT("A plain property"), PublicName(FName(TEXT("Roughness"))), FString(TEXT("None")));
	TestEqual(TEXT("A mangled property without the __Internal suffix"), PublicName(FName(Verse::Names::VersePropToUEName(TEXT("Roughness")))), FString(TEXT("None")));
	TestEqual(TEXT("An unmangled property with the __Internal suffix"), PublicName(FName(TEXT("Roughness__Internal"))), FString(TEXT("None")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

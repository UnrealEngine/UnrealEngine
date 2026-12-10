// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReferenceViewerReferencingPropertiesTest.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/EngineTypes.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Engine/WorldInitializationValues.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Misc/Guid.h"
#include "ModularTestSuite.h"
#include "ReferenceViewer/EdGraph_ReferenceViewer.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ReferenceViewerReferencingPropertiesTest)

namespace UE::AssetManagerEditor::ReferenceViewerTest
{
	/** Names of the test parameters, returned by GetParameterNames and checked in RunTest */
	const FName TestParameterTObjectPtrProperty("TObjectPtrProperty");
	const FName TestParameterSubObjectOfReferencedAsset("SubObjectOfReferencedAsset");
	const FName TestParameterTWeakObjectPtrProperty("TWeakObjectPtrProperty");
	const FName TestParameterTSoftObjectPtrProperty("TSoftObjectPtrProperty");
	const FName TestParameterFSoftObjectPathProperty("FSoftObjectPathProperty");
	const FName TestParameterTSubclassOfProperty("TSubclassOfProperty");
	const FName TestParameterTSoftClassPtrProperty("TSoftClassPtrProperty");
	const FName TestParameterTransientTObjectPtrProperty("TransientTObjectPtrProperty");
	const FName TestParameterTransientSubObjectProperty("TransientSubObjectProperty");
	const FName TestParameterSkipSerializationTObjectPtrProperty("SkipSerializationTObjectPtrProperty");
	const FName TestParameterDeprecatedTObjectPtrProperty("DeprecatedTObjectPtrProperty");
	const FName TestParameterTArrayProperty("TArrayProperty");
	const FName TestParameterTArrayOfTScriptInterfaceProperty("TArrayOfTScriptInterfaceProperty");
	const FName TestParameterFixedSizeArrayProperty("FixedSizeArrayProperty");
	const FName TestParameterTSetProperty("TSetProperty");
	const FName TestParameterTMapWithObjectValueProperty("TMapWithObjectValueProperty");
	const FName TestParameterTMapWithStructKeyProperty("TMapWithStructKeyProperty");
	const FName TestParameterTMapWithFloatKeyProperty("TMapWithFloatKeyProperty");
	const FName TestParameterTOptionalProperty("TOptionalProperty");
	const FName TestParameterStructProperty("StructProperty");
	const FName TestParameterCustomSerializedStructProperty("CustomSerializedStructProperty");
	const FName TestParameterStructWithCustomSerializedStructProperty("StructWithCustomSerializedStructProperty");
	const FName TestParameterNonTransientCustomSerializedStructProperty("NonTransientCustomSerializedStructProperty");
	const FName TestParameterPartlyTransientCustomSerializedStructProperty("PartlyTransientCustomSerializedStructProperty");
	const FName TestParameterTOptionalCustomSerializedStructProperty("TOptionalCustomSerializedStructProperty");
	const FName TestParameterFInstancedStructProperty("FInstancedStructProperty");
	const FName TestParameterInstancedTObjectPtrProperty("InstancedTObjectPtrProperty");
	const FName TestParameterInstancedTArrayProperty("InstancedTArrayProperty");
	const FName TestParameterInstancedTArrayTransientSubObjects("InstancedTArrayTransientSubObjects");
	const FName TestParameterInstancedTArrayGarbageSubObject("InstancedTArrayGarbageSubObject");
	const FName TestParameterInstancedTMapProperty("InstancedTMapProperty");
	const FName TestParameterInstancedTObjectPtrSoftMesh("InstancedTObjectPtrSoftMesh");
	const FName TestParameterInstancedTObjectPtrCustomSerializedStruct("InstancedTObjectPtrCustomSerializedStruct");
	const FName TestParameterBlueprintDefaultsTObjectPtrProperty("BlueprintDefaultsTObjectPtrProperty");
	const FName TestParameterBlueprintDefaultsTransientTObjectPtrProperty("BlueprintDefaultsTransientTObjectPtrProperty");
	const FName TestParameterBlueprintDefaultsTSoftObjectPtrProperty("BlueprintDefaultsTSoftObjectPtrProperty");
	const FName TestParameterBlueprintDefaultsStructProperty("BlueprintDefaultsStructProperty");
	const FName TestParameterBlueprintDefaultsInstancedTArrayProperty("BlueprintDefaultsInstancedTArrayProperty");
	const FName TestParameterBlueprintDefaultsTMapWithObjectKeyProperty("BlueprintDefaultsTMapWithObjectKeyProperty");
	const FName TestParameterBlueprintDefaultsComponent("BlueprintDefaultsComponent");
	const FName TestParameterBlueprintVariableType("BlueprintVariableType");
	const FName TestParameterBlueprintVariableMapValueType("BlueprintVariableMapValueType");
	const FName TestParameterBlueprintVariableStructDefault("BlueprintVariableStructDefault");
	const FName TestParameterBlueprintVariableCustomSerializedStruct("BlueprintVariableCustomSerializedStruct");
	const FName TestParameterBlueprintComponentClass("BlueprintComponentClass");
	const FName TestParameterBlueprintComponentTemplate("BlueprintComponentTemplate");
	const FName TestParameterBlueprintParentClass("BlueprintParentClass");
	const FName TestParameterLevelActorsWithSameLabel("LevelActorsWithSameLabel");
	const FName TestParameterMaterialExpression("MaterialExpression");
	const FName TestParameterNoReference("NoReference");
	const FName TestParameterNullReferencer("NullReferencer");

	UPackage* MakeTestPackage(const FString& AssetName)
	{
		const FString PackageName = FString::Printf(TEXT("/Temp/ReferenceViewerTests/%s_%s"), *AssetName, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		UPackage* const Package = CreatePackage(*PackageName);
		Package->SetFlags(RF_Transient);
		return Package;
	}

	/** Make an asset of class T named AssetName, in a new transient package */
	template<typename T>
	T* MakeTestAsset(const TCHAR* AssetName)
	{
		// The asset has no RF_Transient, as MakeSubObject copies RF_Transient from its outer to each sub-object, and the search skips a sub-object with RF_Transient
		return NewObject<T>(MakeTestPackage(AssetName), AssetName, RF_Public);
	}

	/**
	 * Return the text of Key written between the brackets of a path through the map MapPropertyName of UReferenceViewerTestReferencer.
	 * The text of a key with SM_Referenced contains its package name, which changes on each run
	 */
	FString ExportMapKeyText(FName MapPropertyName, const void* Key)
	{
		const FMapProperty* const MapProperty = FindFProperty<FMapProperty>(UReferenceViewerTestReferencer::StaticClass(), MapPropertyName);
		FString KeyText;
		MapProperty->KeyProp->ExportTextItem_Direct(KeyText, Key, /*DefaultValue=*/ nullptr, /*Parent=*/ nullptr, PPF_None);
		return KeyText;
	}

	/** Format a referencing property for a failure message, such as 'Instanced TMap Property[Rock].Mesh' [InstancedTMapProperty[Rock].Mesh] (Value, indirect) */
	FString FormatReferencingProperty(
		const FString& Label,
		const FString& Path,
		bool bIsIndirect,
		FReferencingPropertyDescription::EAssetReferenceType Type)
	{
		const TCHAR* TypeName = nullptr;
		switch (Type)
		{
		case FReferencingPropertyDescription::EAssetReferenceType::Component:
			TypeName = TEXT("Component");
			break;
		case FReferencingPropertyDescription::EAssetReferenceType::Property:
			TypeName = TEXT("Property");
			break;
		case FReferencingPropertyDescription::EAssetReferenceType::Value:
			TypeName = TEXT("Value");
			break;
		default:
			TypeName = TEXT("None");
			break;
		}

		const FString LabelText = Label.IsEmpty() ? FString() : FString::Printf(TEXT("'%s' "), *Label);
		const FString PathText = Path.IsEmpty() ? FString() : FString::Printf(TEXT("[%s] "), *Path);
		return FString::Printf(TEXT("%s%s(%s%s)"), *LabelText, *PathText, TypeName, bIsIndirect ? TEXT(", indirect") : TEXT(""));
	}
}

TSubclassOf<UModularTestSuite> UReferenceViewerReferencingPropertiesTest::GetTestSuite_Implementation() const
{
	return UEditorTestSuite::StaticClass();
}

FString UReferenceViewerReferencingPropertiesTest::GetTags_Implementation() const
{
	return TEXT("[ReferenceViewer]");
}

void UReferenceViewerReferencingPropertiesTest::Setup_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::AssetManagerEditor::ReferenceViewerTest;

	ReferencedMesh = MakeTestAsset<UStaticMesh>(TEXT("SM_Referenced"));
	CreatedObjects.Add(ReferencedMesh);
}

void UReferenceViewerReferencingPropertiesTest::Teardown_Implementation(UModularTestSuite* Suite)
{
	for (UWorld* World : CreatedWorlds)
	{
		if (World)
		{
			World->DestroyWorld(/*bInformEngineOfWorld=*/ false);
			World->GetPackage()->MarkAsGarbage();
		}
	}
	CreatedWorlds.Reset();

	for (UObject* Object : CreatedObjects)
	{
		if (!IsValid(Object))
		{
			continue;
		}

		if (UBlueprint* const Blueprint = Cast<UBlueprint>(Object))
		{
			if (UClass* const GeneratedClass = Blueprint->GeneratedClass)
			{
				GeneratedClass->ClearFlags(RF_Public | RF_Standalone);
				GeneratedClass->MarkAsGarbage();
			}
		}

		Object->ClearFlags(RF_Public | RF_Standalone);
		Object->MarkAsGarbage();
		Object->GetPackage()->MarkAsGarbage();
	}
	CreatedObjects.Reset();

	ReferencedMesh = nullptr;
}

UReferenceViewerTestReferencer* UReferenceViewerReferencingPropertiesTest::MakeReferencingObject()
{
	using namespace UE::AssetManagerEditor::ReferenceViewerTest;

	UReferenceViewerTestReferencer* const Referencer = MakeTestAsset<UReferenceViewerTestReferencer>(TEXT("ReferencingObject"));
	CreatedObjects.Add(Referencer);
	return Referencer;
}

UReferenceViewerTestSubObject* UReferenceViewerReferencingPropertiesTest::MakeSubObject(UObject* Outer, UStaticMesh* Mesh)
{
	UReferenceViewerTestSubObject* const SubObject = NewObject<UReferenceViewerTestSubObject>(
		Outer,
		NAME_None,
		Outer->GetMaskedFlags(RF_PropagateToSubObjects));
	SubObject->Mesh = Mesh;
	return SubObject;
}

UBlueprint* UReferenceViewerReferencingPropertiesTest::MakeBlueprint(UClass* ParentClass, FName BlueprintName)
{
	UPackage* const Package = UE::AssetManagerEditor::ReferenceViewerTest::MakeTestPackage(BlueprintName.ToString());
	UBlueprint* const Blueprint = FKismetEditorUtilities::CreateBlueprint(
		ParentClass,
		Package,
		BlueprintName,
		BPTYPE_Normal,
		UBlueprint::StaticClass(),
		UBlueprintGeneratedClass::StaticClass());
	if (!Blueprint)
	{
		AddError(FString::Printf(TEXT("Could not create the Blueprint %s"), *BlueprintName.ToString()));
		return nullptr;
	}

	CreatedObjects.Add(Blueprint);
	return Blueprint;
}

UWorld* UReferenceViewerReferencingPropertiesTest::MakeWorld()
{
	const FWorldInitializationValues InitializationValues = FWorldInitializationValues()
		.InitializeScenes(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.CreateFXSystem(false)
		.AllowAudioPlayback(false);

	UWorld* const World = UWorld::CreateWorld(
		EWorldType::Inactive,
		/*bInformEngineOfWorld=*/ false,
		/*WorldName=*/ NAME_None,
		/*InWorldPackage=*/ nullptr,
		/*bAddToRoot=*/ true,
		/*InShaderPlatform=*/ SP_NumPlatforms,
		&InitializationValues);
	CreatedWorlds.Add(World);
	return World;
}

void UReferenceViewerReferencingPropertiesTest::ExpectReferencingProperties(
	UObject* Referencer,
	UObject* ReferencedAsset,
	const TArray<UE::AssetManagerEditor::ReferenceViewerTest::FExpectedProperty>& ExpectedProperties)
{
	using namespace UE::AssetManagerEditor::ReferenceViewerTest;

	const TArray<FReferencingPropertyDescription> Descriptions = UEdGraph_ReferenceViewer::RetrieveReferencingProperties(Referencer, ReferencedAsset);

	TArray<FString> ActualTexts;
	for (const FReferencingPropertyDescription& Description : Descriptions)
	{
		ActualTexts.Add(FormatReferencingProperty(Description.GetName(), Description.GetPropertyPath(), Description.IsIndirect(), Description.GetType()));
	}
	const FString ActualText = ActualTexts.IsEmpty() ? TEXT("none") : FString::Join(ActualTexts, TEXT(", "));

	TEST_ASSERT_EQUAL_INT(
		*FString::Printf(TEXT("Number of referencing properties (found: %s)"), *ActualText),
		Descriptions.Num(),
		ExpectedProperties.Num());
	for (const FExpectedProperty& ExpectedProperty : ExpectedProperties)
	{
		const bool bFound = Descriptions.ContainsByPredicate([&ExpectedProperty](const FReferencingPropertyDescription& Description)
		{
			return (ExpectedProperty.Label.IsEmpty() || Description.GetName() == ExpectedProperty.Label)
				&& Description.GetPropertyPath() == ExpectedProperty.Path
				&& Description.IsIndirect() == ExpectedProperty.bIsIndirect
				&& Description.GetType() == ExpectedProperty.Type;
		});
		const FString ExpectedText = FormatReferencingProperty(
			ExpectedProperty.Label,
			ExpectedProperty.Path,
			ExpectedProperty.bIsIndirect,
			ExpectedProperty.Type);
		TEST_ASSERT_TRUE(*FString::Printf(TEXT("Referencing property %s (found: %s)"), *ExpectedText, *ActualText), bFound);
	}
}

TArray<FName> UReferenceViewerReferencingPropertiesTest::GetParameterNames_Implementation() const
{
	using namespace UE::AssetManagerEditor::ReferenceViewerTest;

	return {
		TestParameterTObjectPtrProperty,
		TestParameterSubObjectOfReferencedAsset,
		TestParameterTWeakObjectPtrProperty,
		TestParameterTSoftObjectPtrProperty,
		TestParameterFSoftObjectPathProperty,
		TestParameterTSubclassOfProperty,
		TestParameterTSoftClassPtrProperty,
		TestParameterTransientTObjectPtrProperty,
		TestParameterTransientSubObjectProperty,
		TestParameterSkipSerializationTObjectPtrProperty,
		TestParameterDeprecatedTObjectPtrProperty,
		TestParameterTArrayProperty,
		TestParameterTArrayOfTScriptInterfaceProperty,
		TestParameterFixedSizeArrayProperty,
		TestParameterTSetProperty,
		TestParameterTMapWithObjectValueProperty,
		TestParameterTMapWithStructKeyProperty,
		TestParameterTMapWithFloatKeyProperty,
		TestParameterTOptionalProperty,
		TestParameterStructProperty,
		TestParameterCustomSerializedStructProperty,
		TestParameterStructWithCustomSerializedStructProperty,
		TestParameterNonTransientCustomSerializedStructProperty,
		TestParameterPartlyTransientCustomSerializedStructProperty,
		TestParameterTOptionalCustomSerializedStructProperty,
		TestParameterFInstancedStructProperty,
		TestParameterInstancedTObjectPtrProperty,
		TestParameterInstancedTArrayProperty,
		TestParameterInstancedTArrayTransientSubObjects,
		TestParameterInstancedTArrayGarbageSubObject,
		TestParameterInstancedTMapProperty,
		TestParameterInstancedTObjectPtrSoftMesh,
		TestParameterInstancedTObjectPtrCustomSerializedStruct,
		TestParameterBlueprintDefaultsTObjectPtrProperty,
		TestParameterBlueprintDefaultsTransientTObjectPtrProperty,
		TestParameterBlueprintDefaultsTSoftObjectPtrProperty,
		TestParameterBlueprintDefaultsStructProperty,
		TestParameterBlueprintDefaultsInstancedTArrayProperty,
		TestParameterBlueprintDefaultsTMapWithObjectKeyProperty,
		TestParameterBlueprintDefaultsComponent,
		TestParameterBlueprintVariableType,
		TestParameterBlueprintVariableMapValueType,
		TestParameterBlueprintVariableStructDefault,
		TestParameterBlueprintVariableCustomSerializedStruct,
		TestParameterBlueprintComponentClass,
		TestParameterBlueprintComponentTemplate,
		TestParameterBlueprintParentClass,
		TestParameterLevelActorsWithSameLabel,
		TestParameterMaterialExpression,
		TestParameterNoReference,
		TestParameterNullReferencer
	};
}

void UReferenceViewerReferencingPropertiesTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::AssetManagerEditor::ReferenceViewerTest;
	using EAssetReferenceType = FReferencingPropertyDescription::EAssetReferenceType;

	// The label of each reference is the path with the display name of each property.
	// We check the label only where it differs from the path with spaces: a DisplayName metadata, an actor label and a component without a path

	const FName Parameter = GetParameterName();
	if (Parameter == TestParameterTObjectPtrProperty)
	{
		// TObjectPtrProperty has the DisplayName "Custom Display Name" in UReferenceViewerTestReferencer, so the label differs from the name in code
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TObjectPtrProperty = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{
				TEXT("TObjectPtrProperty"),
				/*bIsIndirect=*/ false,
				EAssetReferenceType::Value,
				/*Label=*/ TEXT("Custom Display Name")
			}
		});
	}
	else if (Parameter == TestParameterSubObjectOfReferencedAsset)
	{
		// A sub-object of the referenced asset is saved in its package, so a reference to the sub-object is a reference to the asset.
		// The referencer holds both properties itself, so the references are not indirect
		UReferenceViewerTestSubObject* const SubObject = NewObject<UReferenceViewerTestSubObject>(ReferencedMesh, "SubObject", RF_Public);
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TObjectPtrProperty = SubObject;
		Referencer->FSoftObjectPathProperty = FSoftObjectPath(SubObject);
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("TObjectPtrProperty") },
			FExpectedProperty{ TEXT("FSoftObjectPathProperty") }
		});
	}
	else if (Parameter == TestParameterTWeakObjectPtrProperty)
	{
		// A weak object pointer is a reference, like an object pointer
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TWeakObjectPtrProperty = TWeakObjectPtr<UStaticMesh>(ReferencedMesh);
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("TWeakObjectPtrProperty") }
		});
	}
	else if (Parameter == TestParameterTSoftObjectPtrProperty)
	{
		// A soft object pointer holds the path of the mesh, which is a reference to the package of the mesh
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TSoftObjectPtrProperty = TSoftObjectPtr<UStaticMesh>(ReferencedMesh);
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("TSoftObjectPtrProperty") }
		});
	}
	else if (Parameter == TestParameterFSoftObjectPathProperty)
	{
		// An FSoftObjectPath holds the path of the mesh, like a soft object pointer
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->FSoftObjectPathProperty = FSoftObjectPath(ReferencedMesh);
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("FSoftObjectPathProperty") }
		});
	}
	else if (Parameter == TestParameterTSubclassOfProperty)
	{
		// The property points to the class generated by the Blueprint, which is in the package of the Blueprint
		if (UBlueprint* const ReferencedBlueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referenced"))
		{
			UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
			Referencer->TSubclassOfProperty = TSubclassOf<UObject>(ReferencedBlueprint->GeneratedClass.Get());
			ExpectReferencingProperties(Referencer, ReferencedBlueprint, {
				FExpectedProperty{ TEXT("TSubclassOfProperty") }
			});
		}
	}
	else if (Parameter == TestParameterTSoftClassPtrProperty)
	{
		// The soft path points to the class generated by the Blueprint, which is in the package of the Blueprint
		if (UBlueprint* const ReferencedBlueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referenced"))
		{
			UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
			Referencer->TSoftClassPtrProperty = TSoftClassPtr<UObject>(ReferencedBlueprint->GeneratedClass.Get());
			ExpectReferencingProperties(Referencer, ReferencedBlueprint, {
				FExpectedProperty{ TEXT("TSoftClassPtrProperty") }
			});
		}
	}
	else if (Parameter == TestParameterTransientTObjectPtrProperty)
	{
		// A transient property is not saved, so it is not a reason for the reference
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TransientTObjectPtrProperty = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {});
	}
	else if (Parameter == TestParameterTransientSubObjectProperty)
	{
		// The save skips a transient property, so it does not save a sub-object reached only through TransientSubObjectProperty.
		// The Mesh property of that sub-object is not a reason for the reference
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TransientSubObjectProperty = MakeSubObject(Referencer, ReferencedMesh);
		ExpectReferencingProperties(Referencer, ReferencedMesh, {});
	}
	else if (Parameter == TestParameterSkipSerializationTObjectPtrProperty)
	{
		// A SkipSerialization property is not saved, so it is not a reason for the reference
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->SkipSerializationTObjectPtrProperty = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {});
	}
	else if (Parameter == TestParameterDeprecatedTObjectPtrProperty)
	{
		// A deprecated property is not saved, so it is not a reason for the reference
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->DeprecatedTObjectPtrProperty_DEPRECATED = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {});
	}
	else if (Parameter == TestParameterTArrayProperty)
	{
		// The first item references nothing, so the path must hold the index of the second item
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TArrayProperty.Add(nullptr);
		Referencer->TArrayProperty.Add(ReferencedMesh);
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("TArrayProperty[1]") }
		});
	}
	else if (Parameter == TestParameterTArrayOfTScriptInterfaceProperty)
	{
		// Both items point to the mesh through its interface IInterface_AssetUserData, so each path must hold the index of its item
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TArrayOfTScriptInterfaceProperty.Add(TScriptInterface<IInterface_AssetUserData>(ReferencedMesh.Get()));
		Referencer->TArrayOfTScriptInterfaceProperty.Add(TScriptInterface<IInterface_AssetUserData>(ReferencedMesh.Get()));
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("TArrayOfTScriptInterfaceProperty[0]") },
			FExpectedProperty{ TEXT("TArrayOfTScriptInterfaceProperty[1]") }
		});
	}
	else if (Parameter == TestParameterFixedSizeArrayProperty)
	{
		// FixedSizeArrayProperty is a C++ array of fixed size, and the path holds the index, the same as for a TArray
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->FixedSizeArrayProperty[1] = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("FixedSizeArrayProperty[1]") }
		});
	}
	else if (Parameter == TestParameterTSetProperty)
	{
		// The path holds the index of the item in the set
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TSetProperty.Add(ReferencedMesh);
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("TSetProperty[0]") }
		});
	}
	else if (Parameter == TestParameterTMapWithObjectValueProperty)
	{
		// The path holds the key of the entry, Rock
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TMapWithObjectValueProperty.Add(FName("Rock"), ReferencedMesh);
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("TMapWithObjectValueProperty[Rock]") }
		});
	}
	else if (Parameter == TestParameterTMapWithStructKeyProperty)
	{
		// The key is a struct which holds the mesh, so the path holds the key between brackets, then Key and the property of the struct
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		FReferenceViewerTestEntry Key;
		Key.Mesh = ReferencedMesh;
		Referencer->TMapWithStructKeyProperty.Add(Key, 1);

		const FString KeyText = ExportMapKeyText(GET_MEMBER_NAME_CHECKED(UReferenceViewerTestReferencer, TMapWithStructKeyProperty), &Key);

		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ FString::Printf(TEXT("TMapWithStructKeyProperty[%s].Key.Mesh"), *KeyText) }
		});
	}
	else if (Parameter == TestParameterTMapWithFloatKeyProperty)
	{
		// The path holds the key text, and a float key is written with six decimals, so both keys give the path TMapWithFloatKeyProperty[1.000000].
		// The two references are then listed as one. We do not plan to fix this, so this test fails as long as two keys can have the same text.
		// We check the number of references, not their paths, so a key text with more decimals makes this test pass
		MarkExpectedFailure(TEXT("Two map keys with the same text are listed as one reference"));
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TMapWithFloatKeyProperty.Add(1.0f, ReferencedMesh);
		Referencer->TMapWithFloatKeyProperty.Add(1.0000001f, ReferencedMesh);
		const TArray<FReferencingPropertyDescription> Descriptions = UEdGraph_ReferenceViewer::RetrieveReferencingProperties(Referencer, ReferencedMesh);
		TEST_ASSERT_EQUAL_INT(TEXT("Number of referencing properties"), Descriptions.Num(), /*Expected=*/ 2);
	}
	else if (Parameter == TestParameterTOptionalProperty)
	{
		// The path of a set optional is the name of the optional property followed by ?
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TOptionalProperty = TObjectPtr<UStaticMesh>(ReferencedMesh);
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("TOptionalProperty?") }
		});
	}
	else if (Parameter == TestParameterStructProperty)
	{
		// The struct is part of the referencer itself, not another object, so the reference is not indirect
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->StructProperty.Mesh = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("StructProperty.Mesh") }
		});
	}
	else if (Parameter == TestParameterCustomSerializedStructProperty)
	{
		// FReferenceViewerTestCustomSerializedEntry saves Mesh with its own Serialize function, so no property path reaches Mesh.
		// The description therefore names only CustomSerializedStructProperty, although UReferenceViewerTestReferencer declares it in C++
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->CustomSerializedStructProperty.Mesh = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("CustomSerializedStructProperty") }
		});
	}
	else if (Parameter == TestParameterStructWithCustomSerializedStructProperty)
	{
		// FReferenceViewerTestCustomSerializedEntry saves Mesh with its own Serialize function, so the path ends at CustomSerializedStructProperty.
		// The path still starts at StructWithCustomSerializedStructProperty, to show which struct holds CustomSerializedStructProperty
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->StructWithCustomSerializedStructProperty.CustomSerializedStructProperty.Mesh = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("StructWithCustomSerializedStructProperty.CustomSerializedStructProperty") }
		});
	}
	else if (Parameter == TestParameterNonTransientCustomSerializedStructProperty)
	{
		// FReferenceViewerTestNonTransientCustomSerializedEntry saves Mesh with its own Serialize function, but the path still reaches Mesh as Mesh is not transient.
		// The description NonTransientCustomSerializedStructProperty for that Serialize function is not added, as the path to Mesh names the same reference
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->NonTransientCustomSerializedStructProperty.Mesh = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("NonTransientCustomSerializedStructProperty.Mesh") }
		});
	}
	else if (Parameter == TestParameterPartlyTransientCustomSerializedStructProperty)
	{
		// FReferenceViewerTestPartlyTransientCustomSerializedEntry saves Mesh and the Transient HandSavedMesh with its own Serialize function.
		// The path PartlyTransientCustomSerializedStructProperty should name the reference in HandSavedMesh, next to the path to Mesh.
		// The search skips that path after the path to Mesh is found, so this test fails until that limitation is fixed
		MarkExpectedFailure(
			TEXT("The reference saved by hand in a struct is not listed when the struct also holds a UPROPERTY reference to the same asset"));
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->PartlyTransientCustomSerializedStructProperty.Mesh = ReferencedMesh;
		Referencer->PartlyTransientCustomSerializedStructProperty.HandSavedMesh = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("PartlyTransientCustomSerializedStructProperty.Mesh") },
			FExpectedProperty{ TEXT("PartlyTransientCustomSerializedStructProperty") }
		});
	}
	else if (Parameter == TestParameterTOptionalCustomSerializedStructProperty)
	{
		// FReferenceViewerTestCustomSerializedEntry saves Mesh with its own Serialize function, so the path ends at TOptionalCustomSerializedStructProperty.
		// The path leaves out the value property of the optional, the same as the inner property of an array
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->TOptionalCustomSerializedStructProperty.Emplace().Mesh = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("TOptionalCustomSerializedStructProperty") }
		});
	}
	else if (Parameter == TestParameterFInstancedStructProperty)
	{
		// The path goes into the struct held by the instanced struct, the same as into a plain struct
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->FInstancedStructProperty.InitializeAs<FReferenceViewerTestEntry>();
		Referencer->FInstancedStructProperty.GetMutable<FReferenceViewerTestEntry>().Mesh = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("FInstancedStructProperty.Mesh") }
		});
	}
	else if (Parameter == TestParameterInstancedTObjectPtrProperty)
	{
		// Mesh is a property of the object in InstancedTObjectPtrProperty, which is inside the referencer, so the reference is indirect
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->InstancedTObjectPtrProperty = MakeSubObject(Referencer, ReferencedMesh);
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("InstancedTObjectPtrProperty.Mesh"), /*bIsIndirect=*/ true }
		});
	}
	else if (Parameter == TestParameterInstancedTArrayProperty)
	{
		// The first item references nothing, so the path must hold the index of the second item.
		// Mesh is a property of an object inside the referencer, so the reference is indirect
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->InstancedTArrayProperty.Add(MakeSubObject(Referencer, nullptr));
		Referencer->InstancedTArrayProperty.Add(MakeSubObject(Referencer, ReferencedMesh));
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("InstancedTArrayProperty[1].Mesh"), /*bIsIndirect=*/ true }
		});
	}
	else if (Parameter == TestParameterInstancedTArrayTransientSubObjects)
	{
		// The save skips an object with RF_Transient and each object inside it, so the Mesh property of each item is not a reason for the reference.
		// The first item has RF_Transient. The second item comes from NewObject, not MakeSubObject, so it has no RF_Transient, but its outer is the first item
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		UReferenceViewerTestSubObject* const TransientSubObject = MakeSubObject(Referencer, ReferencedMesh);
		TransientSubObject->SetFlags(RF_Transient);
		UReferenceViewerTestSubObject* const SubObjectInsideTransientSubObject = NewObject<UReferenceViewerTestSubObject>(TransientSubObject);
		SubObjectInsideTransientSubObject->Mesh = ReferencedMesh;
		Referencer->InstancedTArrayProperty.Add(TransientSubObject);
		Referencer->InstancedTArrayProperty.Add(SubObjectInsideTransientSubObject);
		ExpectReferencingProperties(Referencer, ReferencedMesh, {});
	}
	else if (Parameter == TestParameterInstancedTArrayGarbageSubObject)
	{
		// The save skips a garbage object, such as a deleted actor before the next garbage collection, so the Mesh property of the item is not a reason for the reference
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		UReferenceViewerTestSubObject* const GarbageSubObject = MakeSubObject(Referencer, ReferencedMesh);
		GarbageSubObject->MarkAsGarbage();
		Referencer->InstancedTArrayProperty.Add(GarbageSubObject);
		ExpectReferencingProperties(Referencer, ReferencedMesh, {});
	}
	else if (Parameter == TestParameterInstancedTMapProperty)
	{
		// The path holds the key of the entry, Rock. Mesh is a property of an object inside the referencer, so the reference is indirect
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->InstancedTMapProperty.Add(FName("Rock"), MakeSubObject(Referencer, ReferencedMesh));
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("InstancedTMapProperty[Rock].Mesh"), /*bIsIndirect=*/ true }
		});
	}
	else if (Parameter == TestParameterInstancedTObjectPtrSoftMesh)
	{
		// SoftMesh is a property of the object in InstancedTObjectPtrProperty, which is inside the referencer, so the reference is indirect
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->InstancedTObjectPtrProperty = MakeSubObject(Referencer, nullptr);
		Referencer->InstancedTObjectPtrProperty->SoftMesh = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("InstancedTObjectPtrProperty.SoftMesh"), /*bIsIndirect=*/ true }
		});
	}
	else if (Parameter == TestParameterInstancedTObjectPtrCustomSerializedStruct)
	{
		// FReferenceViewerTestCustomSerializedEntry saves Mesh with its own Serialize function, so the path ends at CustomSerializedStructProperty.
		// The path still starts at InstancedTObjectPtrProperty, to show which sub-object holds the struct
		UReferenceViewerTestReferencer* const Referencer = MakeReferencingObject();
		Referencer->InstancedTObjectPtrProperty = MakeSubObject(Referencer, nullptr);
		Referencer->InstancedTObjectPtrProperty->CustomSerializedStructProperty.Mesh = ReferencedMesh;
		ExpectReferencingProperties(Referencer, ReferencedMesh, {
			FExpectedProperty{ TEXT("InstancedTObjectPtrProperty.CustomSerializedStructProperty"), /*bIsIndirect=*/ true }
		});
	}
	else if (Parameter == TestParameterBlueprintDefaultsTObjectPtrProperty)
	{
		// The value is in the class default object of the Blueprint, so the path starts at its property, as in the test parameter TObjectPtrProperty
		if (UBlueprint* const Blueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referencer"))
		{
			CastChecked<UReferenceViewerTestReferencer>(Blueprint->GeneratedClass->GetDefaultObject())->TObjectPtrProperty = ReferencedMesh;
			ExpectReferencingProperties(Blueprint, ReferencedMesh, {
				FExpectedProperty{ TEXT("TObjectPtrProperty") }
			});
		}
	}
	else if (Parameter == TestParameterBlueprintDefaultsTransientTObjectPtrProperty)
	{
		// The editor saves a transient property in a class default object, so the transient property is a reason for the reference
		if (UBlueprint* const Blueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referencer"))
		{
			CastChecked<UReferenceViewerTestReferencer>(Blueprint->GeneratedClass->GetDefaultObject())->TransientTObjectPtrProperty = ReferencedMesh;
			ExpectReferencingProperties(Blueprint, ReferencedMesh, {
				FExpectedProperty{ TEXT("TransientTObjectPtrProperty") }
			});
		}
	}
	else if (Parameter == TestParameterBlueprintDefaultsTSoftObjectPtrProperty)
	{
		// The value is in the class default object of the Blueprint, so the path starts at its property
		if (UBlueprint* const Blueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referencer"))
		{
			UReferenceViewerTestReferencer* const DefaultObject = CastChecked<UReferenceViewerTestReferencer>(Blueprint->GeneratedClass->GetDefaultObject());
			DefaultObject->TSoftObjectPtrProperty = TSoftObjectPtr<UStaticMesh>(ReferencedMesh);
			ExpectReferencingProperties(Blueprint, ReferencedMesh, {
				FExpectedProperty{ TEXT("TSoftObjectPtrProperty") }
			});
		}
	}
	else if (Parameter == TestParameterBlueprintDefaultsStructProperty)
	{
		// The value is in the class default object of the Blueprint, so the path starts at its property
		if (UBlueprint* const Blueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referencer"))
		{
			CastChecked<UReferenceViewerTestReferencer>(Blueprint->GeneratedClass->GetDefaultObject())->StructProperty.Mesh = ReferencedMesh;
			ExpectReferencingProperties(Blueprint, ReferencedMesh, {
				FExpectedProperty{ TEXT("StructProperty.Mesh") }
			});
		}
	}
	else if (Parameter == TestParameterBlueprintDefaultsInstancedTArrayProperty)
	{
		// Mesh is a property of an object inside the class default object, so the reference is indirect
		if (UBlueprint* const Blueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referencer"))
		{
			UReferenceViewerTestReferencer* const DefaultObject = CastChecked<UReferenceViewerTestReferencer>(Blueprint->GeneratedClass->GetDefaultObject());
			DefaultObject->InstancedTArrayProperty.Add(MakeSubObject(DefaultObject, ReferencedMesh));
			ExpectReferencingProperties(Blueprint, ReferencedMesh, {
				FExpectedProperty{ TEXT("InstancedTArrayProperty[0].Mesh"), /*bIsIndirect=*/ true }
			});
		}
	}
	else if (Parameter == TestParameterBlueprintDefaultsTMapWithObjectKeyProperty)
	{
		// The key is the referenced mesh, so the path holds the mesh between brackets, then Key. The label holds the mesh name instead of its class and path
		if (UBlueprint* const Blueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referencer"))
		{
			CastChecked<UReferenceViewerTestReferencer>(Blueprint->GeneratedClass->GetDefaultObject())->TMapWithObjectKeyProperty.Add(ReferencedMesh, 1);
			const FString KeyText = ExportMapKeyText(
				GET_MEMBER_NAME_CHECKED(UReferenceViewerTestReferencer, TMapWithObjectKeyProperty),
				&ReferencedMesh);

			ExpectReferencingProperties(Blueprint, ReferencedMesh, {
				FExpectedProperty{
					FString::Printf(TEXT("TMapWithObjectKeyProperty[%s].Key"), *KeyText),
					/*bIsIndirect=*/ false,
					EAssetReferenceType::Value,
					/*Label=*/ TEXT("TMap With Object Key Property[SM_Referenced].Key")
				}
			});
		}
	}
	else if (Parameter == TestParameterBlueprintDefaultsComponent)
	{
		// The component is a default sub-object of the class default object, and two properties point to it: StaticMeshComponent and RootComponent.
		// The path starts at StaticMeshComponent, as it is declared in the most derived class. The component is inside the class default object, so the reference is indirect
		if (UBlueprint* const Blueprint = MakeBlueprint(AStaticMeshActor::StaticClass(), "BP_Referencer"))
		{
			CastChecked<AStaticMeshActor>(Blueprint->GeneratedClass->GetDefaultObject())->GetStaticMeshComponent()->SetStaticMesh(ReferencedMesh);
			ExpectReferencingProperties(Blueprint, ReferencedMesh, {
				FExpectedProperty{ TEXT("StaticMeshComponent.StaticMesh"), /*bIsIndirect=*/ true }
			});
		}
	}
	else if (Parameter == TestParameterBlueprintVariableType)
	{
		// The type of MyVariable is the class generated by BP_Referenced, so the description has the type Property.
		// The compiled class of BP_Referencer saves this type by hand, without a property, so the type gives no other description
		UBlueprint* const ReferencedBlueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referenced");
		UBlueprint* const Blueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referencer");
		if (ReferencedBlueprint && Blueprint)
		{
			FEdGraphPinType VariableType;
			VariableType.PinCategory = UEdGraphSchema_K2::PC_Object;
			VariableType.PinSubCategoryObject = ReferencedBlueprint->GeneratedClass.Get();
			FBlueprintEditorUtils::AddMemberVariable(Blueprint, "MyVariable", VariableType);
			FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);

			ExpectReferencingProperties(Blueprint, ReferencedBlueprint, {
				FExpectedProperty{ TEXT("MyVariable"), /*bIsIndirect=*/ false, EAssetReferenceType::Property }
			});
		}
	}
	else if (Parameter == TestParameterBlueprintVariableMapValueType)
	{
		// The key type of a map variable is in PinSubCategoryObject, and its value type is in PinValueType.
		// The value type of MyMap is the class generated by BP_Referenced, so the description has the type Property
		UBlueprint* const ReferencedBlueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referenced");
		UBlueprint* const Blueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referencer");
		if (ReferencedBlueprint && Blueprint)
		{
			FEdGraphPinType VariableType;
			VariableType.PinCategory = UEdGraphSchema_K2::PC_Name;
			VariableType.ContainerType = EPinContainerType::Map;
			VariableType.PinValueType.TerminalCategory = UEdGraphSchema_K2::PC_Object;
			VariableType.PinValueType.TerminalSubCategoryObject = ReferencedBlueprint->GeneratedClass.Get();
			FBlueprintEditorUtils::AddMemberVariable(Blueprint, "MyMap", VariableType);

			ExpectReferencingProperties(Blueprint, ReferencedBlueprint, {
				FExpectedProperty{ TEXT("MyMap"), /*bIsIndirect=*/ false, EAssetReferenceType::Property }
			});
		}
	}
	else if (Parameter == TestParameterBlueprintVariableStructDefault)
	{
		// MyEntry is a Blueprint variable, and the value is in its struct in the class default object
		if (UBlueprint* const Blueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referencer"))
		{
			FEdGraphPinType VariableType;
			VariableType.PinCategory = UEdGraphSchema_K2::PC_Struct;
			VariableType.PinSubCategoryObject = FReferenceViewerTestEntry::StaticStruct();
			FBlueprintEditorUtils::AddMemberVariable(Blueprint, "MyEntry", VariableType);
			FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);

			const FStructProperty* const EntryProperty = FindFProperty<FStructProperty>(Blueprint->GeneratedClass, "MyEntry");
			if (!EntryProperty)
			{
				AddError(TEXT("The compiled Blueprint has no property MyEntry"));
				return;
			}
			UObject* const DefaultObject = Blueprint->GeneratedClass->GetDefaultObject();
			EntryProperty->ContainerPtrToValuePtr<FReferenceViewerTestEntry>(DefaultObject)->Mesh = ReferencedMesh;

			ExpectReferencingProperties(Blueprint, ReferencedMesh, {
				FExpectedProperty{ TEXT("MyEntry.Mesh") }
			});
		}
	}
	else if (Parameter == TestParameterBlueprintVariableCustomSerializedStruct)
	{
		// The editor saves the transient Mesh in a class default object, so the path reaches Mesh.
		// The description MyEntry for the Serialize function of FReferenceViewerTestCustomSerializedEntry is not added, as MyEntry.Mesh names the same reference
		if (UBlueprint* const Blueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referencer"))
		{
			FEdGraphPinType VariableType;
			VariableType.PinCategory = UEdGraphSchema_K2::PC_Struct;
			VariableType.PinSubCategoryObject = FReferenceViewerTestCustomSerializedEntry::StaticStruct();
			FBlueprintEditorUtils::AddMemberVariable(Blueprint, "MyEntry", VariableType);
			FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);

			const FStructProperty* const EntryProperty = FindFProperty<FStructProperty>(Blueprint->GeneratedClass, "MyEntry");
			if (!EntryProperty)
			{
				AddError(TEXT("The compiled Blueprint has no property MyEntry"));
				return;
			}
			UObject* const DefaultObject = Blueprint->GeneratedClass->GetDefaultObject();
			EntryProperty->ContainerPtrToValuePtr<FReferenceViewerTestCustomSerializedEntry>(DefaultObject)->Mesh = ReferencedMesh;

			ExpectReferencingProperties(Blueprint, ReferencedMesh, {
				FExpectedProperty{ TEXT("MyEntry.Mesh") }
			});
		}
	}
	else if (Parameter == TestParameterBlueprintComponentClass)
	{
		// The class of the component MyComponent is generated by BP_ReferencedComponent.
		// The description has the type Component and no path, as the component is not a property value.
		// The template of MyComponent saves its archetype, the class default object of BP_ReferencedComponent, by hand, so the archetype gives no other description
		UBlueprint* const ReferencedBlueprint = MakeBlueprint(USceneComponent::StaticClass(), "BP_ReferencedComponent");
		UBlueprint* const Blueprint = MakeBlueprint(AActor::StaticClass(), "BP_Referencer");
		if (ReferencedBlueprint && Blueprint)
		{
			USCS_Node* const Node = Blueprint->SimpleConstructionScript->CreateNode(ReferencedBlueprint->GeneratedClass, "MyComponent");
			Blueprint->SimpleConstructionScript->AddNode(Node);
			FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);

			ExpectReferencingProperties(Blueprint, ReferencedBlueprint, {
				FExpectedProperty{
					/*Path=*/ FString(),
					/*bIsIndirect=*/ false,
					EAssetReferenceType::Component,
					/*Label=*/ TEXT("MyComponent")
				}
			});
		}
	}
	else if (Parameter == TestParameterBlueprintComponentTemplate)
	{
		// The generated class holds the template MyMesh_GEN_VARIABLE outside of its properties, so the path starts with MyMesh.
		// The template is inside the generated class, so the reference is indirect
		if (UBlueprint* const Blueprint = MakeBlueprint(AActor::StaticClass(), "BP_Referencer"))
		{
			USCS_Node* const Node = Blueprint->SimpleConstructionScript->CreateNode(UStaticMeshComponent::StaticClass(), "MyMesh");
			Blueprint->SimpleConstructionScript->AddNode(Node);
			CastChecked<UStaticMeshComponent>(Node->ComponentTemplate)->SetStaticMesh(ReferencedMesh);
			FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);

			ExpectReferencingProperties(Blueprint, ReferencedMesh, {
				FExpectedProperty{ TEXT("MyMesh.StaticMesh"), /*bIsIndirect=*/ true }
			});
		}
	}
	else if (Parameter == TestParameterBlueprintParentClass)
	{
		// BP_Referencer is a child of BP_Referenced. The classes of BP_Referencer point to the classes of BP_Referenced in properties of UStruct and UClass, and in values saved by hand.
		// Only ParentClass of the Blueprint gives a description
		if (UBlueprint* const ReferencedBlueprint = MakeBlueprint(UReferenceViewerTestReferencer::StaticClass(), "BP_Referenced"))
		{
			if (UBlueprint* const Blueprint = MakeBlueprint(ReferencedBlueprint->GeneratedClass, "BP_Referencer"))
			{
				ExpectReferencingProperties(Blueprint, ReferencedBlueprint, {
					FExpectedProperty{ TEXT("ParentClass") }
				});
			}
		}
	}
	else if (Parameter == TestParameterLevelActorsWithSameLabel)
	{
		// The level holds its actors outside of any property, so each path starts with the actor. The two actors have the same label, so only the actor name makes the two paths different.
		// The actors are inside the world, so the references are indirect
		UWorld* const World = MakeWorld();
		TArray<FExpectedProperty> ExpectedProperties;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			AStaticMeshActor* const Actor = World->SpawnActor<AStaticMeshActor>();
			Actor->SetActorLabel(TEXT("Rock"), /*bMarkDirty=*/ false);

			// Make the component movable, as SetStaticMesh does nothing on a registered component with static mobility
			UStaticMeshComponent* const MeshComponent = Actor->GetStaticMeshComponent();
			MeshComponent->SetMobility(EComponentMobility::Movable);
			MeshComponent->SetStaticMesh(ReferencedMesh);

			const FString ActorName = Actor->GetName();
			ExpectedProperties.Add(FExpectedProperty{
				FString::Printf(TEXT("%s.StaticMeshComponent.StaticMesh"), *ActorName),
				/*bIsIndirect=*/ true,
				EAssetReferenceType::Value,
				/*Label=*/ TEXT("Rock.Static Mesh Component.Static Mesh")
			});
		}
		ExpectReferencingProperties(World, ReferencedMesh, ExpectedProperties);
	}
	else if (Parameter == TestParameterMaterialExpression)
	{
		// The material holds its expressions in its editor-only data, outside of its own properties, so the path starts with the expression.
		// The expression is inside the material, so the reference is indirect
		UTexture2D* const Texture = MakeTestAsset<UTexture2D>(TEXT("T_Referenced"));
		CreatedObjects.Add(Texture);

		UMaterial* const Material = MakeTestAsset<UMaterial>(TEXT("M_Referencer"));
		CreatedObjects.Add(Material);

		UMaterialExpressionTextureSample* const Expression = NewObject<UMaterialExpressionTextureSample>(Material);
		Expression->Texture = Texture;
		Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Expression);

		ExpectReferencingProperties(Material, Texture, {
			FExpectedProperty{ Expression->GetName() + TEXT(".Texture"), /*bIsIndirect=*/ true }
		});
	}
	else if (Parameter == TestParameterNoReference)
	{
		// The referencer has no property set
		ExpectReferencingProperties(MakeReferencingObject(), ReferencedMesh, {});
	}
	else if (Parameter == TestParameterNullReferencer)
	{
		// RetrieveReferencingProperties returns no description for a null referencer
		ExpectReferencingProperties(nullptr, ReferencedMesh, {});
	}
	else
	{
		AddError(FString::Printf(TEXT("Unknown parameter %s"), *Parameter.ToString()));
	}
}

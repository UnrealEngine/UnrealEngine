// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Interfaces/Interface_AssetUserData.h"
#include "Misc/Optional.h"
#include "ModularTest.h"
#include "ReferenceViewer/EdGraphNode_ReferencedProperties.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/ScriptInterface.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/StructOpsTypeTraits.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Templates/SubclassOf.h"

#include "ReferenceViewerReferencingPropertiesTest.generated.h"

class UBlueprint;
class UStaticMesh;
class UWorld;

USTRUCT(BlueprintType)
struct FReferenceViewerTestEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UStaticMesh> Mesh;

	bool operator==(const FReferenceViewerTestEntry& Other) const
	{
		return Mesh == Other.Mesh;
	}

	friend uint32 GetTypeHash(const FReferenceViewerTestEntry& Entry)
	{
		return GetTypeHash(Entry.Mesh);
	}
};

/** Struct which saves Mesh with its own Serialize function, although Mesh is Transient */
USTRUCT(BlueprintType)
struct FReferenceViewerTestCustomSerializedEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Transient, Category = "Test")
	TObjectPtr<UStaticMesh> Mesh;

	bool Serialize(FArchive& Ar)
	{
		Ar << Mesh;
		return true;
	}
};

template<>
struct TStructOpsTypeTraits<FReferenceViewerTestCustomSerializedEntry> : public TStructOpsTypeTraitsBase2<FReferenceViewerTestCustomSerializedEntry>
{
	enum
	{
		WithSerializer = true,
	};
};

/** Struct which saves Mesh with its own Serialize function, and Mesh is not Transient */
USTRUCT(BlueprintType)
struct FReferenceViewerTestNonTransientCustomSerializedEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UStaticMesh> Mesh;

	bool Serialize(FArchive& Ar)
	{
		Ar << Mesh;
		return true;
	}
};

template<>
struct TStructOpsTypeTraits<FReferenceViewerTestNonTransientCustomSerializedEntry> : public TStructOpsTypeTraitsBase2<FReferenceViewerTestNonTransientCustomSerializedEntry>
{
	enum
	{
		WithSerializer = true,
	};
};

/** Struct which saves Mesh and HandSavedMesh with its own Serialize function, and only HandSavedMesh is Transient */
USTRUCT(BlueprintType)
struct FReferenceViewerTestPartlyTransientCustomSerializedEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UStaticMesh> Mesh;

	UPROPERTY(EditAnywhere, Transient, Category = "Test")
	TObjectPtr<UStaticMesh> HandSavedMesh;

	bool Serialize(FArchive& Ar)
	{
		Ar << Mesh;
		Ar << HandSavedMesh;
		return true;
	}
};

template<>
struct TStructOpsTypeTraits<FReferenceViewerTestPartlyTransientCustomSerializedEntry> : public TStructOpsTypeTraitsBase2<FReferenceViewerTestPartlyTransientCustomSerializedEntry>
{
	enum
	{
		WithSerializer = true,
	};
};

/** Struct which holds a struct with its own Serialize function */
USTRUCT(BlueprintType)
struct FReferenceViewerTestStructWithCustomSerializedStruct
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	FReferenceViewerTestCustomSerializedEntry CustomSerializedStructProperty;
};

/** Sub-object stored in an Instanced property of its referencer */
UCLASS(EditInlineNew, DefaultToInstanced)
class UReferenceViewerTestSubObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UStaticMesh> Mesh;

	UPROPERTY(EditAnywhere, Category = "Test")
	TSoftObjectPtr<UStaticMesh> SoftMesh;

	UPROPERTY(EditAnywhere, Category = "Test")
	FReferenceViewerTestCustomSerializedEntry CustomSerializedStructProperty;
};

/** Object that can reference a static mesh in each way reported by Resolve Referencing Properties */
UCLASS(Blueprintable)
class UReferenceViewerTestReferencer : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test", meta = (DisplayName = "Custom Display Name"))
	TObjectPtr<UObject> TObjectPtrProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	TWeakObjectPtr<UStaticMesh> TWeakObjectPtrProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	TSoftObjectPtr<UStaticMesh> TSoftObjectPtrProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	FSoftObjectPath FSoftObjectPathProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	TSubclassOf<UObject> TSubclassOfProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	TSoftClassPtr<UObject> TSoftClassPtrProperty;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> TransientTObjectPtrProperty;

	UPROPERTY(Transient)
	TObjectPtr<UReferenceViewerTestSubObject> TransientSubObjectProperty;

	UPROPERTY(SkipSerialization)
	TObjectPtr<UStaticMesh> SkipSerializationTObjectPtrProperty;

	UPROPERTY()
	TObjectPtr<UStaticMesh> DeprecatedTObjectPtrProperty_DEPRECATED;

	UPROPERTY(EditAnywhere, Category = "Test")
	TArray<TObjectPtr<UStaticMesh>> TArrayProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	TArray<TScriptInterface<IInterface_AssetUserData>> TArrayOfTScriptInterfaceProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UStaticMesh> FixedSizeArrayProperty[2];

	UPROPERTY(EditAnywhere, Category = "Test")
	TSet<TObjectPtr<UStaticMesh>> TSetProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	TMap<FName, TObjectPtr<UStaticMesh>> TMapWithObjectValueProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	TOptional<TObjectPtr<UStaticMesh>> TOptionalProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	FReferenceViewerTestEntry StructProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	FReferenceViewerTestCustomSerializedEntry CustomSerializedStructProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	FReferenceViewerTestStructWithCustomSerializedStruct StructWithCustomSerializedStructProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	FReferenceViewerTestNonTransientCustomSerializedEntry NonTransientCustomSerializedStructProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	FReferenceViewerTestPartlyTransientCustomSerializedEntry PartlyTransientCustomSerializedStructProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	TOptional<FReferenceViewerTestCustomSerializedEntry> TOptionalCustomSerializedStructProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	FInstancedStruct FInstancedStructProperty;

	UPROPERTY(EditAnywhere, Instanced, Category = "Test")
	TObjectPtr<UReferenceViewerTestSubObject> InstancedTObjectPtrProperty;

	UPROPERTY(EditAnywhere, Instanced, Category = "Test")
	TArray<TObjectPtr<UReferenceViewerTestSubObject>> InstancedTArrayProperty;

	UPROPERTY(EditAnywhere, Instanced, Category = "Test")
	TMap<FName, TObjectPtr<UReferenceViewerTestSubObject>> InstancedTMapProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	TMap<TObjectPtr<UStaticMesh>, int32> TMapWithObjectKeyProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	TMap<FReferenceViewerTestEntry, int32> TMapWithStructKeyProperty;

	UPROPERTY(EditAnywhere, Category = "Test")
	TMap<float, TObjectPtr<UStaticMesh>> TMapWithFloatKeyProperty;
};

namespace UE::AssetManagerEditor::ReferenceViewerTest
{
	/** Values expected in one FReferencingPropertyDescription returned by RetrieveReferencingProperties */
	struct FExpectedProperty
	{
		/** Expected FReferencingPropertyDescription::GetPropertyPath: the path with the name in code of each property */
		FString Path;

		/** Expected FReferencingPropertyDescription::IsIndirect */
		bool bIsIndirect = false;

		/** Expected FReferencingPropertyDescription::GetType */
		FReferencingPropertyDescription::EAssetReferenceType Type = FReferencingPropertyDescription::EAssetReferenceType::Value;

		/** Expected FReferencingPropertyDescription::GetName: the path with the display name of each property. Not checked if empty */
		FString Label;
	};
}

/**
 * Tests UEdGraph_ReferenceViewer::RetrieveReferencingProperties, the function behind Resolve Referencing Properties in the Reference Viewer.
 * Each parameter sets one reference in a referencer and checks the exact list of descriptions returned by the function
 */
UCLASS()
class UReferenceViewerReferencingPropertiesTest : public UModularTest
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual TArray<FName> GetParameterNames_Implementation() const override;
	virtual void Setup_Implementation(UModularTestSuite* Suite) override;
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;

private:
	/**
	 * Make a UReferenceViewerTestReferencer in a new package. It is the referencer of a test: the asset at the start of the link in the Reference Viewer.
	 * The test sets one of its properties to ReferencedMesh
	 */
	UReferenceViewerTestReferencer* MakeReferencingObject();

	/** Make a UReferenceViewerTestSubObject inside Outer, with its Mesh property set to Mesh */
	UReferenceViewerTestSubObject* MakeSubObject(UObject* Outer, UStaticMesh* Mesh);

	/** Make a compiled Blueprint in its own package, or add an error and return null if CreateBlueprint fails */
	UBlueprint* MakeBlueprint(UClass* ParentClass, FName BlueprintName);

	/** Make a world in its own package, without a scene or a physics scene */
	UWorld* MakeWorld();

	/** Expect RetrieveReferencingProperties to return one description for each of ExpectedProperties, and no other, in any order */
	void ExpectReferencingProperties(
		UObject* Referencer,
		UObject* ReferencedAsset,
		const TArray<UE::AssetManagerEditor::ReferenceViewerTest::FExpectedProperty>& ExpectedProperties);

private:
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> ReferencedMesh;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> CreatedObjects;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UWorld>> CreatedWorlds;
};

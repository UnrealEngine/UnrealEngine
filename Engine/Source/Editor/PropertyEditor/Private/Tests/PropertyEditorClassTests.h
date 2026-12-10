// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Misc/Optional.h"
#include "Templates/SubclassOf.h"
#include "UObject/Interface.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"

#include "PropertyEditorClassTests.generated.h"

UINTERFACE(meta = (CannotImplementInterfaceInBlueprint))
class UPropertyEditorClassTestInterface : public UInterface
{
	GENERATED_BODY()
};

class IPropertyEditorClassTestInterface
{
	GENERATED_BODY()
};

UINTERFACE(meta = (CannotImplementInterfaceInBlueprint))
class UPropertyEditorClassTestDerivedInterface : public UPropertyEditorClassTestInterface
{
	GENERATED_BODY()
};

class IPropertyEditorClassTestDerivedInterface : public IPropertyEditorClassTestInterface
{
	GENERATED_BODY()
};

UINTERFACE(meta = (CannotImplementInterfaceInBlueprint))
class UPropertyEditorClassTestSiblingInterface : public UInterface
{
	GENERATED_BODY()
};

class IPropertyEditorClassTestSiblingInterface
{
	GENERATED_BODY()
};

UCLASS(NotBlueprintable, NotBlueprintType)
class UPropertyEditorClassTestImplementer : public UObject, public IPropertyEditorClassTestInterface
{
	GENERATED_BODY()
};

UCLASS(NotBlueprintable, NotBlueprintType)
class UPropertyEditorClassTestUnrelated : public UObject
{
	GENERATED_BODY()
};

UCLASS(NotBlueprintable, NotBlueprintType)
class UPropertyEditorClassTestOwner : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test", meta = (MustImplement = "/Script/PropertyEditor.PropertyEditorClassTestInterface", AllowAbstract))
	TSubclassOf<UObject> ClassAllowAbstract;

	UPROPERTY(EditAnywhere, Category = "Test", meta = (MustImplement = "/Script/PropertyEditor.PropertyEditorClassTestInterface", AllowAbstract = "false"))
	TSubclassOf<UObject> ClassAllowAbstractFalse;

	UPROPERTY(EditAnywhere, Category = "Test", meta = (MustImplement = "/Script/PropertyEditor.PropertyEditorClassTestInterface", AllowAbstract))
	FSoftClassPath SoftClassAllowAbstract;

	UPROPERTY(EditAnywhere, Category = "Test", meta = (MustImplement = "/Script/PropertyEditor.PropertyEditorClassTestInterface"))
	FSoftClassPath SoftClassNoAllowAbstract;

	UPROPERTY(EditAnywhere, Category = "Test", meta = (MustImplement = "/Script/PropertyEditor.PropertyEditorClassTestInterface", AllowAbstract))
	TOptional<TSubclassOf<UObject>> OptionalClassAllowAbstract;

	UPROPERTY(EditAnywhere, Category = "Test", meta = (AllowedClasses = "/Script/Engine.Texture2D"))
	TObjectPtr<UObject> ObjectWithRedirectedAllowedClass;

	UPROPERTY(EditAnywhere, Category = "Test", meta = (DisallowedClasses = "/Script/Engine.Texture2D"))
	TObjectPtr<UObject> ObjectWithRedirectedDisallowedClass;
};

// Stand-in for damage_profile := class { Amount:float; @editable EditableAmount:float; Reference:object }. The test flags these fields
// CPF_RequiredParm, as the Verse compiler does for fields without a default, and builds Verse classes deriving from this one at runtime.
UCLASS(NotBlueprintable, NotBlueprintType)
class UPropertyEditorRequiredFieldTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	float Amount = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Test")
	float EditableAmount = 0.0f;

	UPROPERTY()
	TObjectPtr<UObject> Reference;
};

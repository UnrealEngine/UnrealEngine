// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/SubclassOf.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPtr.h"

#include "PythonPersistentTypeTestTypes.generated.h"

class UPyPersistentTypeTestWithinBase;

/**
 * Test-only. The native base of the Python classes that the persistent Python type tests use as instanced subobjects.
 * A Python subclass must inherit its class flags to be picked for an instanced property, and to be instanced by default.
 */
UCLASS(Abstract, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced, CollapseCategories)
class UPyPersistentTypeTestInstancedBase : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Python|Test")
	int32 NativeValue = 0;
};

/** Test-only. A native class that the instanced property picker lists, to tell a project-wide picker filter from a missing class flag. */
UCLASS(EditInlineNew)
class UPyPersistentTypeTestInstancedNative : public UPyPersistentTypeTestInstancedBase
{
	GENERATED_BODY()
};

/** Test-only. A config class, for testing that a Python subclass uses the same config as its parent. */
UCLASS(Config = Engine, Blueprintable, BlueprintType)
class UPyPersistentTypeTestConfigBase : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Python|Test")
	int32 ConfigValue = 0;
};

/** Test-only. An asset holding every kind of reference to a Python type that the persistent Python type tests save and load. */
UCLASS(BlueprintType)
class UPyPersistentTypeTestHolder : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Python|Test")
	TSubclassOf<UObject> ClassRef;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Python|Test")
	TSoftClassPtr<UObject> SoftClassRef;

	/** A hard reference to the default object of a Python class */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Python|Test")
	TObjectPtr<UObject> DefaultObjectRef;

	/** A hard reference to a Python struct type, which saving imports (a struct value alone only stores the struct's name) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Python|Test")
	TObjectPtr<UObject> StructTypeRef;

	/** A hard reference to a Python enum type, which saving imports (an enum value alone only stores the enum's name) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Python|Test")
	TObjectPtr<UObject> EnumTypeRef;

	/** A soft reference that the asset reference validation test points at a missing asset, to show that the validator ran */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Python|Test")
	TSoftObjectPtr<UObject> SoftObjectRef;

	UPROPERTY(EditAnywhere, Instanced, BlueprintReadWrite, Category = "Python|Test")
	TObjectPtr<UPyPersistentTypeTestInstancedBase> InstancedObject;

	/** The property whose class picker the tests of a Python subclass of a Within= class use */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadWrite, Category = "Python|Test")
	TObjectPtr<UPyPersistentTypeTestWithinBase> WithinObject;

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, Category = "Python|Test")
	TSubclassOf<UObject> EditorOnlyClassRef;

	UPROPERTY(EditAnywhere, Instanced, Category = "Python|Test")
	TObjectPtr<UPyPersistentTypeTestInstancedBase> EditorOnlyInstancedObject;
#endif	// WITH_EDITORONLY_DATA
};

/** Test-only. An EditInlineNew class that only a holder can own, for testing that a Python subclass inherits ClassWithin. */
UCLASS(Blueprintable, BlueprintType, EditInlineNew, Within = PyPersistentTypeTestHolder)
class UPyPersistentTypeTestWithinBase : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Python|Test")
	int32 WithinValue = 0;
};

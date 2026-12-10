// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Optional.h"
#include "Templates/SubclassOf.h"
#include "UObject/Interface.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "TestReplicatedPropertiesChecksum.generated.h"

UCLASS()
class UTestPropChecksumObject : public UObject
{
	GENERATED_BODY()
};

UINTERFACE()
class UTestPropChecksumInterfaceA : public UInterface
{
	GENERATED_BODY()
};

class ITestPropChecksumInterfaceA
{
	GENERATED_BODY()
};

UINTERFACE()
class UTestPropChecksumInterfaceB : public UInterface
{
	GENERATED_BODY()
};

class ITestPropChecksumInterfaceB
{
	GENERATED_BODY()
};


UENUM()
enum class ETestPropChecksumEnumA : uint8
{
	ValueZero,
	ValueOne,
	ValueTwo,
};

/** Same underlying type and size as ETestPropChecksumEnumA. Only the type name differs as far as the checksum is concerned. */
UENUM()
enum class ETestPropChecksumEnumB : uint8
{
	ValueZero,
	ValueOne,
	ValueTwo,
	ValueThree,
};

USTRUCT()
struct FTestPropChecksum_Base
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 A = 0;

	UPROPERTY(Transient)
	float B = 0.0f;
};

/** Identical members to FTestPropChecksum_Base under a different type name. */
USTRUCT()
struct FTestPropChecksum_BaseCopy
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 A = 0;

	UPROPERTY(Transient)
	float B = 0.0f;
};

/** B changed from float to int32. Same structure size, which is what the old size guards missed. */
USTRUCT()
struct FTestPropChecksum_TypeSwap
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 A = 0;

	UPROPERTY(Transient)
	int32 B = 0;
};

USTRUCT()
struct FTestPropChecksum_Renamed
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 A = 0;

	UPROPERTY(Transient)
	float C = 0.0f;
};

USTRUCT()
struct FTestPropChecksum_Reordered
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	float B = 0.0f;

	UPROPERTY(Transient)
	int32 A = 0;
};

/** Paired with FTestPropChecksum_AddRemoveAfter: one member swapped for another of the same size. */
USTRUCT()
struct FTestPropChecksum_AddRemoveBefore
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 A = 0;

	UPROPERTY(Transient)
	float B = 0.0f;

	UPROPERTY(Transient)
	int32 Removed = 0;
};

USTRUCT()
struct FTestPropChecksum_AddRemoveAfter
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 A = 0;

	UPROPERTY(Transient)
	float B = 0.0f;

	UPROPERTY(Transient)
	int32 Added = 0;
};

USTRUCT()
struct FTestPropChecksum_WithNotReplicated
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 A = 0;

	UPROPERTY(Transient)
	float B = 0.0f;

	UPROPERTY(Transient, NotReplicated)
	int32 Skipped = 0;
};

USTRUCT()
struct FTestPropChecksum_NativeBool
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 A = 0;

	UPROPERTY(Transient)
	bool bFlag = false;
};

USTRUCT()
struct FTestPropChecksum_BitfieldBool
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 A = 0;

	UPROPERTY(Transient)
	uint8 bFlag : 1;
};

USTRUCT()
struct FTestPropChecksum_CArray2
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 A[2];
};

USTRUCT()
struct FTestPropChecksum_CArray4
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 A[4];
};

USTRUCT()
struct FTestPropChecksum_TArrayInt32
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TArray<int32> A;
};

USTRUCT()
struct FTestPropChecksum_TArrayFloat
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TArray<float> A;
};

USTRUCT()
struct FTestPropChecksum_TArrayOfBase
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TArray<FTestPropChecksum_Base> A;
};

/** Differs from FTestPropChecksum_TArrayOfBase only inside the element type. */
USTRUCT()
struct FTestPropChecksum_TArrayOfTypeSwap
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TArray<FTestPropChecksum_TypeSwap> A;
};

USTRUCT()
struct FTestPropChecksum_EnumA
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	ETestPropChecksumEnumA A = ETestPropChecksumEnumA::ValueZero;
};

/** Same property class, size and offset as FTestPropChecksum_EnumA, but a different enum type. */
USTRUCT()
struct FTestPropChecksum_EnumB
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	ETestPropChecksumEnumB A = ETestPropChecksumEnumB::ValueZero;
};

USTRUCT()
struct FTestPropChecksum_ObjectPtr
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<UObject> A;
};

USTRUCT()
struct FTestPropChecksum_ObjectPtrDerived
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<UTestPropChecksumObject> A;
};

USTRUCT()
struct FTestPropChecksum_Interface
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TScriptInterface<ITestPropChecksumInterfaceA> A;
};

/** Same property class and size as FTestPropChecksum_Interface; only the interface class differs. */
USTRUCT()
struct FTestPropChecksum_InterfaceOther
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TScriptInterface<ITestPropChecksumInterfaceB> A;
};

USTRUCT()
struct FTestPropChecksum_StructMember
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	FTestPropChecksum_Base A;
};

/** Member name matches FTestPropChecksum_StructMember's; only the nested struct type differs. */
USTRUCT()
struct FTestPropChecksum_StructMemberSwapped
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	FTestPropChecksum_TypeSwap A;
};

USTRUCT()
struct FTestPropChecksum_Derived : public FTestPropChecksum_Base
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 C = 0;
};

/**
 * Three levels of struct nesting, via FTestPropChecksum_StructMember down to FTestPropChecksum_Base.
 *
 * There is deliberately no self-referential fixture here: UHT rejects a USTRUCT holding a TArray of itself
 * with "recursion via arrays is unsupported for properties", so a reflected cycle cannot be authored. The
 * cycle guard in the checksum implementation covers UStructs built at runtime rather than by UHT.
 */
USTRUCT()
struct FTestPropChecksum_DeepNested
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 Tag = 0;

	UPROPERTY(Transient)
	FTestPropChecksum_StructMember Middle;
};

USTRUCT()
struct FTestPropChecksum_Empty
{
	GENERATED_BODY()
};

/** Holds one member of each property type the checksum handles. Its checksum is hardcoded in a test, so declare a separate struct if another test needs different members. */
USTRUCT()
struct FTestPropChecksum_Canary
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	int32 Int32Member = 0;

	UPROPERTY(Transient)
	float FloatMember = 0.0f;

	UPROPERTY(Transient)
	bool bNativeBoolMember = false;

	UPROPERTY(Transient)
	uint8 bBitfieldMember : 1;

	UPROPERTY(Transient)
	FName NameMember;

	UPROPERTY(Transient)
	ETestPropChecksumEnumA EnumMember = ETestPropChecksumEnumA::ValueZero;

	UPROPERTY(Transient)
	FTestPropChecksum_Base StructMember;

	UPROPERTY(Transient)
	TArray<int32> ArrayMember;

	UPROPERTY(Transient)
	TObjectPtr<UTestPropChecksumObject> ObjectMember;

	UPROPERTY(Transient)
	TSubclassOf<UTestPropChecksumObject> ClassMember;

	UPROPERTY(Transient)
	TSoftClassPtr<UTestPropChecksumObject> SoftClassMember;

	UPROPERTY(Transient)
	TScriptInterface<ITestPropChecksumInterfaceA> InterfaceMember;

	UPROPERTY(Transient)
	TOptional<int32> OptionalMember;

	UPROPERTY(Transient)
	int32 StaticArrayMember[3];

	UPROPERTY(Transient, NotReplicated)
	int32 NotReplicatedMember = 0;
};

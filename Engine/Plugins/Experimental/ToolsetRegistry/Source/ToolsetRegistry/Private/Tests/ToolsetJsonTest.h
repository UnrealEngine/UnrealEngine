// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Math/Vector.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UnrealType.h"

#include "ToolsetRegistry/ToolCallAsyncResult.h"

#include "ToolsetJsonTest.generated.h"


UCLASS(BlueprintType, MinimalAPI)
class UToolsetJsonTestObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	bool VisibleProperty;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	FVector StructProperty;

	// No CPF_Edit/BlueprintVisible/BlueprintAssignable → AccessProtected for both get and set.
	UPROPERTY()
	bool HiddenProperty;

	// CPF_Edit | CPF_EditConst → accessible for get, ReadOnly for set.
	UPROPERTY(VisibleAnywhere, Category="ToolsetTest")
	bool ReadOnlyProperty;

	// CPF_Edit | CPF_DisableEditOnInstance → accessible for get, CannotEditInstance on non-templates.
	UPROPERTY(EditDefaultsOnly, Category="ToolsetTest")
	bool DefaultsOnlyProperty;

	// CPF_Edit | CPF_DisableEditOnTemplate → accessible for get, CannotEditTemplate on templates (CDOs).
	UPROPERTY(EditInstanceOnly, Category="ToolsetTest")
	bool InstanceOnlyProperty;
};

USTRUCT(BlueprintType)
struct FToolsetJsonTest
{
	GENERATED_BODY()
public:
	UPROPERTY()
	TObjectPtr<UToolCallAsyncResult> TestToolCallAsyncResult;
};

// ---------------------------------------------------------------------------
// Test fixtures for SetObjectProperties container notification tests
// ---------------------------------------------------------------------------

/** Inner struct used for nested container notification tests. */
USTRUCT(BlueprintType)
struct FToolsetLibraryInnerStruct
{
	GENERATED_BODY()
public:
	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	TArray<int32> InnerItems;
};

/** Struct used for sibling-property notification tests (plain field + array in same struct). */
USTRUCT(BlueprintType)
struct FToolsetLibraryTestStruct
{
	GENERATED_BODY()
public:
	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	FString Name;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	TArray<int32> Items;
};

/**
 * Two-level nested struct used for verifying that the unmatched-key path builder reports
 * the full chain (Outer.Inner.unmatchedKey) and that the per-chain-depth path is collision-free
 * when the same field name appears at multiple struct levels.
 */
USTRUCT(BlueprintType)
struct FToolsetLibraryNestedStruct
{
	GENERATED_BODY()
public:
	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	FString Name;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	FToolsetLibraryTestStruct Inner;
};

/** One captured PostEditChangeChainProperty event. */
struct FRecordedChangeEvent
{
	EPropertyChangeType::Type ChangeType = EPropertyChangeType::Unspecified;
	/** GetName() of the innermost active property in the chain. */
	FString ActivePropertyName;
	/** GetName() of the outermost (UObject member) property in the chain. */
	FString MemberPropertyName;
	/** Element index per container property name, from the event's ArrayIndicesPerObject map. */
	TMap<FString, int32> ElementIndices;
};

/**
 * Mode enum reused by the EditCondition fixture and by the container's EnumField wrong-type
 * tests. Declared here (above its first use) so EnumField can reference it.
 */
UENUM()
enum class EToolsetEditCondMode : uint8
{
	Off,
	On,
};

/** Test UObject that records every PostEditChangeChainProperty call for inspection. */
UCLASS(MinimalAPI)
class UToolsetContainerTestObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	TArray<int32> IntArray;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	TSet<int32> IntSet;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	TMap<FString, int32> IntMap;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	TMap<FString, FToolsetLibraryInnerStruct> StructMap;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	FToolsetLibraryTestStruct StructProp;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	TArray<FToolsetLibraryInnerStruct> OuterArray;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	FToolsetLibraryNestedStruct NestedStruct;

	/**
	 * Bare object reference used to exercise the ReferenceConverter rejection path through
	 * SetObjectProperties (i.e. to verify the GConverterRejectedInput RAII guard via the
	 * end-to-end API). The property must be BlueprintReadWrite so PropertyAccessUtil grants
	 * write access; the converter's class-resolution branch then runs and can reject.
	 */
	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	TObjectPtr<UObject> RefObj;

	// FTransform has a registered FToolsetJsonConverter (FToolsetTransformConverter), so
	// ToolsetJson serializes it via FToolsetTransform's {location,rotation,scale} schema
	// rather than the native FProperty layout. Used to verify that struct properties /
	// container elements with a custom importer skip field-by-field recursion.
	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	FTransform TransformProp;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	TArray<FTransform> TransformArray;

	// FLinearColor has a registered FToolsetJsonConverter (FToolsetColorConverter), used to verify
	// that color shape typos surface a converter-sourced diagnostic with the (...) elision sentinel.
	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	FLinearColor LinearColorProp = FLinearColor::Black;

	// Scalar fields for tests that feed a property a JSON value of the wrong type.
	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	bool BoolFlag = false;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	int32 IntField = 0;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	float FloatField = 0.f;

	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	EToolsetEditCondMode EnumField = EToolsetEditCondMode::Off;

	// FInstancedStruct: the converter recurses into the contained struct type rather than handing
	// it to a registered converter, so unknown keys inside it are reported. (Instanced
	// FObjectProperty is NOT - the ReferenceConverter intercepts all object properties.)
	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	FInstancedStruct InstancedStructProp;

	TArray<FRecordedChangeEvent> RecordedNotifications;

	void ResetNotifications() { RecordedNotifications.Reset(); }

#if WITH_EDITOR
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& Event) override;
#endif
};

/**
 * Fixture exercising the property-set access gate: a CanEditChange C++ override plus EditCondition
 * metadata in bool and enum forms. bGateEnabled drives both the EditCondition expressions and the
 * CanEditChange decision for GatedByCanEditChange.
 */
UCLASS(MinimalAPI)
class UToolsetEditCondTestObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category="ToolsetTest")
	bool bGateEnabled = false;

	UPROPERTY(EditAnywhere, Category="ToolsetTest")
	EToolsetEditCondMode Mode = EToolsetEditCondMode::Off;

	/** Editable only while bGateEnabled is true. */
	UPROPERTY(EditAnywhere, Category="ToolsetTest", meta=(EditCondition="bGateEnabled"))
	int32 GatedByBool = 0;

	/** Editable only while Mode == On. */
	UPROPERTY(EditAnywhere, Category="ToolsetTest", meta=(EditCondition="Mode == EToolsetEditCondMode::On"))
	int32 GatedByEnum = 0;

	/** Editable only when CanEditChange allows it (mirrors bGateEnabled). */
	UPROPERTY(EditAnywhere, Category="ToolsetTest")
	int32 GatedByCanEditChange = 0;

	/** Always editable; control case. */
	UPROPERTY(EditAnywhere, Category="ToolsetTest")
	int32 AlwaysEditable = 0;

#if WITH_EDITOR
	virtual bool CanEditChange(const FProperty* InProperty) const override;
#endif
};

/** Old-style (namespaced) enum so a TEnumAsByte property exercises the FByteProperty path. */
UENUM()
namespace EToolsetJsonByteEnum
{
	enum Type : int
	{
		Alpha,
		Beta,
	};
}

/**
 * meta=(Bitflags) enum: has NO runtime EEnumFlags::Flags (UHT doesn't map the metadata to it), so
 * it's only recognizable as a bitmask in editor builds. There the converter validates it as a
 * bitfield (any combination of defined bits is legal, undefined bits are rejected); in non-editor
 * it can't be told apart from a plain enum and is left to the default importer.
 */
UENUM(meta = (Bitflags))
enum class EToolsetJsonFlags : uint8
{
	None = 0,
	First = 1,
	Second = 2,
	Third = 4 UMETA(Hidden),
};

/**
 * UENUM(Flags) enum: the Flags specifier sets the runtime EEnumFlags::Flags, so the converter
 * validates it as a bitfield in EVERY build (accepts combinations of defined flags, rejects
 * undefined bits).
 */
UENUM(Flags)
enum class EToolsetJsonRuntimeFlags : uint8
{
	None = 0,
	Alpha = 1,
	Beta = 2,
	Gamma = 4,
	Delta = 8 UMETA(Hidden),
};

/**
 * Signed enum with a -1 enumerator: GetValueByNameString would return INDEX_NONE (=-1) for it,
 * indistinguishable from "not found", so name import must resolve by index instead.
 */
UENUM()
enum class EToolsetJsonSigned : int8
{
	Invalid = -1,
	Zero = 0,
	One = 1,
};

/**
 * Enum whose DisplayNames differ meaningfully from the identifiers (not just nicified), used to
 * verify DisplayName import acceptance and schema advertisement. Editor-only metadata.
 */
UENUM()
enum class EToolsetJsonDisplay : uint8
{
	Ground UMETA(DisplayName="Walking"),
	Air UMETA(DisplayName="Flying"),
	Water UMETA(DisplayName="Swimming", Hidden),
};

/** Minimal scalar fixture for wrong-JSON-type tests. */
USTRUCT()
struct FToolsetBScalarStruct
{
	GENERATED_BODY()
	UPROPERTY() bool BoolProp = false;
	UPROPERTY() int32 IntProp = 0;
	UPROPERTY() float FloatProp = 0.f;
	UPROPERTY() FString StrProp;
	UPROPERTY() EToolsetEditCondMode EnumProp = EToolsetEditCondMode::Off;
	UPROPERTY() TEnumAsByte<EToolsetJsonByteEnum::Type> ByteEnumProp = EToolsetJsonByteEnum::Alpha;
	UPROPERTY() EToolsetJsonFlags FlagsProp = EToolsetJsonFlags::None;
	UPROPERTY() EToolsetJsonRuntimeFlags RuntimeFlagsProp = EToolsetJsonRuntimeFlags::None;
	UPROPERTY() EToolsetJsonSigned SignedProp = EToolsetJsonSigned::Zero;
	UPROPERTY() EToolsetJsonDisplay DisplayProp = EToolsetJsonDisplay::Ground;
};

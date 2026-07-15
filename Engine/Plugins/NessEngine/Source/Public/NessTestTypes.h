// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#if WITH_TESTS && !defined(PLATFORM_COMPILER_IWYU)

#include "Engine/DataAsset.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/InstancedStructContainer.h"
#include "StructUtils/PropertyBag.h"

#include "NessTestTypes.generated.h"

USTRUCT()
struct FNessInstancedStructTestSchemaBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Default")
	bool bValue = false;
};

USTRUCT()
struct FNessInstancedStructTestSchemaA : public FNessInstancedStructTestSchemaBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Default")
	float X = 1.f;

	UPROPERTY(EditAnywhere, Category = "Default")
	float Y = 2.f;

	UPROPERTY(EditAnywhere, Category = "Default")
	float Z = 3.f;
};

USTRUCT()
struct FNessInstancedStructTestSchemaB : public FNessInstancedStructTestSchemaBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Default")
	int32 Count = 4;

	UPROPERTY(EditAnywhere, Category = "Default")
	FName Label = FName("Five");
};

USTRUCT()
struct FNessInstancedStructTestCustomBound : public FNessInstancedStructTestSchemaBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Default")
	int32 Id = 6;

	// Used by custom binding
	friend bool operator==(const FNessInstancedStructTestCustomBound& Lhs, const FNessInstancedStructTestCustomBound& Rhs)
	{
		return Lhs.Id == Rhs.Id && Lhs.bValue == Rhs.bValue;
	}
};

USTRUCT()
struct FNessInstancedStructTestSchemaWithRef : public FNessInstancedStructTestSchemaBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Default")
	TObjectPtr<UDataAsset> AssetRef;
};

UCLASS()
class UNessTestEmptyDataAsset : public UDataAsset
{
	GENERATED_BODY()
};

/** Test asset for exercising FInstancedStruct serialization through the UE::Ness custom binding. */
UCLASS()
class UNessInstancedStructTestAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	UNessInstancedStructTestAsset()
	{
		StructA.InitializeAs<FNessInstancedStructTestSchemaA>();
		StructB.InitializeAs<FNessInstancedStructTestSchemaB>();
		StructC.InitializeAs<FNessInstancedStructTestCustomBound>();

		MixedArray.Add(FInstancedStruct::Make<FNessInstancedStructTestSchemaA>(FNessInstancedStructTestSchemaA({{true}, 7.f, 8.f, 9.f})));
		MixedArray.Add(FInstancedStruct::Make<FNessInstancedStructTestSchemaB>(FNessInstancedStructTestSchemaB{{false}, 10, FName("Eleven")}));
		MixedArray.Add(FInstancedStruct::Make<FNessInstancedStructTestCustomBound>(FNessInstancedStructTestCustomBound{{true}, 12}));
		MixedArray.Add(FInstancedStruct::Make<FNessInstancedStructTestSchemaA>());

		// EmptyStruct intentionally left empty

		BaseStruct.InitializeAs<FNessInstancedStructTestSchemaA>(FNessInstancedStructTestSchemaA{ { false }, 13.f, 14.f, 15.f });

		StructContainer.Append(TArray<FInstancedStruct>{
			FInstancedStruct::Make<FNessInstancedStructTestSchemaA>(FNessInstancedStructTestSchemaA{ { true }, 16.f, 17.f, 18.f }),
			FInstancedStruct::Make<FNessInstancedStructTestSchemaB>(FNessInstancedStructTestSchemaB{ { false }, 19, FName("Twenty") }),
			FInstancedStruct::Make<FNessInstancedStructTestCustomBound>(FNessInstancedStructTestCustomBound{ { true }, 21 }),
			FInstancedStruct::Make<FNessInstancedStructTestSchemaA>(),
			FInstancedStruct::Make<FNessInstancedStructTestSchemaWithRef>(),
		});
	}

	// Single FInstancedStruct holding FNessInstancedStructTestSchemaA
	UPROPERTY(EditAnywhere, Category = "Default")
	FInstancedStruct StructA;

	// Single FInstancedStruct holding FNessInstancedStructTestSchemaB
	UPROPERTY(EditAnywhere, Category = "Default")
	FInstancedStruct StructB;

	// Single FInstancedStruct holding FNessInstancedStructTestCustomBound (with a custom binding)
	UPROPERTY(EditAnywhere, Category = "Default")
	FInstancedStruct StructC;

	// Heterogeneous array: mix of FNessInstancedStructTestSchemaA, FNessInstancedStructTestSchemaB and FNessInstancedStructTestCustomBound entries
	UPROPERTY(EditAnywhere, Category = "Default")
	TArray<FInstancedStruct> MixedArray;

	// Intentionally empty - exercises the null/empty case
	UPROPERTY(EditAnywhere, Category = "Default")
	FInstancedStruct EmptyStruct;

	// Single TInstancedStruct<FNessInstancedStructTestSchemaBase> holding FNessInstancedStructTestSchemaA
	UPROPERTY(EditAnywhere, Category = "Default")
	TInstancedStruct<FNessInstancedStructTestSchemaBase> BaseStruct;

	// Mix of SchemaA, SchemaB, CustomBound and SchemaWithRef (TObjectPtr) entries
	UPROPERTY(EditAnywhere, Category = "Default")
	FInstancedStructContainer StructContainer;
};

/** Test asset for exercising FInstancedPropertyBag serialization through the UE::Ness custom binding. */
UCLASS()
class UNessPropertyBagTestAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	static constexpr FLazyName IsActiveName    = "bIsActive";
	static constexpr FLazyName TemperatureName = "Temperature";
	static constexpr FLazyName CountName       = "Count";
	static constexpr FLazyName LabelName       = "Label";

	UNessPropertyBagTestAsset()
	{
		Bag.AddProperties({
			{ IsActiveName,    EPropertyBagPropertyType::Bool  },
			{ TemperatureName, EPropertyBagPropertyType::Float },
			{ CountName,       EPropertyBagPropertyType::Int32 },
			{ LabelName,       EPropertyBagPropertyType::Name  },
		});

		Bag.SetValueBool(IsActiveName, true);
		Bag.SetValueFloat(TemperatureName, 72.5f);
		Bag.SetValueInt32(CountName, 42);
		Bag.SetValueName(LabelName, FName("TestLabel"));

		// EmptyBag intentionally left empty
	}

	// A bag with Bool, Float, Int32, and Name properties with non-default values
	UPROPERTY(EditAnywhere, Category = "Default")
	FInstancedPropertyBag Bag;

	// Intentionally empty - exercises the null/empty case
	UPROPERTY(EditAnywhere, Category = "Default")
	FInstancedPropertyBag EmptyBag;
};

#endif // WITH_TESTS && !defined(PLATFORM_COMPILER_IWYU)
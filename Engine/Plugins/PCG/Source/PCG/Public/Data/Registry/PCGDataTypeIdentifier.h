// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"
#include "PCGDataType.h"
#include "Algo/AllOf.h"

#include "Containers/Array.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Templates/SubclassOf.h"

#include "PCGDataTypeIdentifier.generated.h"

class FPCGDataTypeRegistry;
class UPCGData;

USTRUCT(BlueprintType)
struct FPCGDataTypeIdentifier
{
	friend FPCGDataTypeRegistry;
	
	GENERATED_BODY()

	FPCGDataTypeIdentifier() = default;

	FPCGDataTypeIdentifier(FPCGDataTypeBaseId Id)
	{
		Ids.Emplace(Id);
	}
	
	PCG_API explicit FPCGDataTypeIdentifier(TSubclassOf<UPCGData> Class);

    /** Composition ctors. */
    PCG_API explicit FPCGDataTypeIdentifier(TConstArrayView<FPCGDataTypeIdentifier> InIds);
    PCG_API explicit FPCGDataTypeIdentifier(TConstArrayView<TSubclassOf<UPCGData>> Classes);

	// ------- Begin deprecation with EPCGDataType --------
	// Not explicit to facilitate deprecation
	PCG_API FPCGDataTypeIdentifier(EPCGDataType LegacyType);
	
	// @todo_pcg: Implicit for now, should be explicit before next release with deprecation path
	UE_DEPRECATED(5.7, "FPCGDataTypeIdentifier is replacing EPCGDataType")
	PCG_API operator EPCGDataType() const;
	
	// @todo_pcg: Implicit for now, should be explicit before next release with deprecation path
	UE_DEPRECATED(5.7, "FPCGDataTypeIdentifier is replacing EPCGDataType")
	operator uint32() const
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return static_cast<uint32>(static_cast<EPCGDataType>(*this));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	FPCGDataTypeIdentifier& operator=(EPCGDataType LegacyType)
	{
		*this = FPCGDataTypeIdentifier(LegacyType);
		return *this;
	}

	bool operator==(EPCGDataType OtherLegacyType) const
	{
		return IsSameType(FPCGDataTypeIdentifier(OtherLegacyType));
	}
	
	PCG_API bool operator!() const;
	
	PCG_API FPCGDataTypeIdentifier& operator|=(EPCGDataType OtherLegacyType);
	PCG_API FPCGDataTypeIdentifier operator|(EPCGDataType OtherLegacyType) const;
	PCG_API FPCGDataTypeIdentifier& operator&=(EPCGDataType OtherLegacyType);
	PCG_API FPCGDataTypeIdentifier operator&(EPCGDataType OtherLegacyType) const;
	
	PCG_API bool SupportsType(EPCGDataType OtherLegacyType) const;
	// ------- End deprecation with EPCGDataType --------

	// To mimic flags
	bool operator==(const FPCGDataTypeIdentifier& Other) const
	{
		return IsIdentical(Other);
	}

	PCG_API FPCGDataTypeIdentifier& operator|=(const FPCGDataTypeIdentifier& Other);
	PCG_API FPCGDataTypeIdentifier operator|(const FPCGDataTypeIdentifier& Other) const;
	PCG_API FPCGDataTypeIdentifier& operator&=(const FPCGDataTypeIdentifier& Other);
	PCG_API FPCGDataTypeIdentifier operator&(const FPCGDataTypeIdentifier& Other) const;

	// Faster to determine if there is intersection instead of !!(A & B)
	PCG_API bool Intersects(const FPCGDataTypeIdentifier& Other) const;

	// Return the composition with other types, with reduction. (ie. if Data B and C are child of Data A, Composition of B and C gives A)
	// CAREFUL: This can't be used before the Data Type Registry is done initializing (so can't be used before the Engine Post Init).
	PCG_API FPCGDataTypeIdentifier Compose(const FPCGDataTypeIdentifier& Other);
	PCG_API static FPCGDataTypeIdentifier Compose(TConstArrayView<FPCGDataTypeIdentifier> IDs);
	
	template <typename ...T> requires (std::is_base_of_v<UPCGData, T> && ...)
	static FPCGDataTypeIdentifier Construct()
	{
		FPCGDataTypeIdentifier Result;
		Result.Ids.Reserve(sizeof...(T));
		(Result.Ids.AddUnique(FPCGDataTypeIdentifier(T::StaticClass()).GetId()), ...);
		return Result;
	}

	/** Can't be called when the identifier is a composition. Need to use GetIds in that case. */
	PCG_API FPCGDataTypeBaseId GetId() const;
	
	PCG_API TConstArrayView<FPCGDataTypeBaseId> GetIds() const;

	/** A type identifier can be a composition of multiple types. */
	bool IsComposition() const {return Ids.Num() > 1; }
	
	bool IsValid() const { return !Ids.IsEmpty() && Algo::AllOf(Ids, [](const FPCGDataTypeBaseId& Id) { return Id.IsValid(); }); }

	/** Return true if the IDs are the same, but not necessary the subtype. */
	PCG_API bool IsSameType(const FPCGDataTypeIdentifier& Other) const;

	/** Equivalent to IsSameType if it is not a composition. Otherwise, return true if the OtherId is in the Ids. */
	PCG_API bool SupportsType(const FPCGDataTypeIdentifier& Other) const;

	/** Return true if this identifier supports different/more types than Other. Equivalent of !!(*this & ~Other) in bit flags form. */
	PCG_API bool IsWider(const FPCGDataTypeIdentifier& Other) const;

	/** Return true if the IDs and subtypes are the same. */
	PCG_API bool IsIdentical(const FPCGDataTypeIdentifier& Other) const;

	/** To support previously saved types, that used EPCGDataType, we need to define this function to de-serialize the new class using the old. And add a trait (see below). */
	PCG_API bool SerializeFromMismatchedTag(const struct FPropertyTag& Tag, FStructuredArchive::FSlot Slot);

	friend uint32 GetTypeHash(const FPCGDataTypeIdentifier& Id)
	{
		return HashCombine(GetTypeHash(Id.Ids), Id.CustomSubtype);
	}

	PCG_API FString ToString() const;
	PCG_API FText ToDisplayText() const;
	
private:
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "PCG", meta = (AllowPrivateAccess))
	TArray<FPCGDataTypeBaseId> Ids;

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "PCG")
	int32 CustomSubtype = 0;
};

template<>
struct TStructOpsTypeTraits<FPCGDataTypeIdentifier> : public TStructOpsTypeTraitsBase2<FPCGDataTypeIdentifier>
{
	enum
	{
		WithStructuredSerializeFromMismatchedTag = true
	};
};

/**
* Helper class to allow the BP to call the custom setters and getters on FPCGDataTypeIdentifier.
*/
UCLASS()
class UPCGDataTypeIdentifierHelpers : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "PCG|PCGDataTypeIdentifier")
	static FPCGDataTypeIdentifier GetIdentifierFromClass(TSubclassOf<UPCGData> Class) { return FPCGDataTypeIdentifier(Class); };

	UFUNCTION(BlueprintCallable, Category = "PCG|PCGDataTypeIdentifier")
	static PCG_API FPCGDataTypeIdentifier GetIdentifierFromLegacyType(EPCGExclusiveDataType LegacyDataType);

	UFUNCTION(BlueprintCallable, Category = "PCG|PCGDataTypeIdentifier", meta = (ScriptMethod))
	static bool IsValid(UPARAM(Ref) const FPCGDataTypeIdentifier& This) { return This.IsValid(); }

	UFUNCTION(BlueprintCallable, Category = "PCG|PCGDataTypeIdentifier", meta = (ScriptMethod))
	static bool IsComposition(UPARAM(Ref) const FPCGDataTypeIdentifier& This) { return This.IsComposition(); }

	/** Return true if the IDs are the same, but not necessary the subtype. */
	UFUNCTION(BlueprintCallable, Category = "PCG|PCGDataTypeIdentifier", meta = (ScriptMethod))
	static bool IsSameType(UPARAM(Ref) const FPCGDataTypeIdentifier& This, UPARAM(Ref) const FPCGDataTypeIdentifier& Other) { return This.IsSameType(Other); }

	/** Return true if the IDs and subtypes are the same. */
	UFUNCTION(BlueprintCallable, Category = "PCG|PCGDataTypeIdentifier", meta = (ScriptMethod))
	static bool IsIdentical(UPARAM(Ref) const FPCGDataTypeIdentifier& This, UPARAM(Ref) const FPCGDataTypeIdentifier& Other) { return This.IsIdentical(Other); }
};
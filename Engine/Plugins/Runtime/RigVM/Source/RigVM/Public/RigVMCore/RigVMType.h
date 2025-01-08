// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigVMTypeIndex.h"
#include "RigVMType.generated.h"

USTRUCT()
struct RIGVM_API FRigVMType
{
public:
	GENERATED_BODY()

	FRigVMType()
	: BaseType(NAME_None)
	, Index(INDEX_NONE)
	, ArrayDimensions(0)
	{}
	
	FRigVMType(const FName& InBaseType, uint8 InArrayDimensions)
		: BaseType(InBaseType)
		, Index(INDEX_NONE)
		, ArrayDimensions(InArrayDimensions)
	{}

	explicit FRigVMType(const FString& InCPPTypeString);

	bool IsValid() const
	{
		return !BaseType.IsNone() && ArrayDimensions < 3;
	}

	const FName& GetBaseType() const
	{ 
		return BaseType; 
	}

	uint8 GetArrayDimensions() const
	{ 
		return ArrayDimensions;
	}

	bool IsArray() const
	{
		return ArrayDimensions > 0;
	}

	const TRigVMTypeIndex& GetIndex() const;
	const TRigVMTypeIndex& GetIndex_NoLock() const;

	FRigVMType AsBaseType() const
	{
		return FRigVMType(BaseType, 0);
	}

	FRigVMType AsArray() const
	{
		return FRigVMType(BaseType, ArrayDimensions + 1);
	}

	FRigVMType AsArrayElement() const
	{
		if(ArrayDimensions < 2)
		{
			return AsBaseType();
		}
		return FRigVMType(BaseType, ArrayDimensions - 1);
	}

	FRigVMType& ConvertToBaseType()
	{
		*this = AsBaseType();
		return *this;
	}

	FRigVMType& ConvertToArray()
	{
		*this = AsArray();
		return *this;
	}

	FRigVMType& ConvertToArrayElement()
	{
		*this = AsArrayElement();
		return *this;
	}

	static const FString& GetArrayPrefix()
	{
		static const FString ArrayPrefix = TEXT("TArray<");
		return ArrayPrefix;
	}

	static const FString& GetArraySuffix()
	{
		static const FString ArraySuffix = TEXT(">");
		return ArraySuffix;
	}

	FString ToString() const;

	bool operator ==(const FRigVMType& Other) const
	{
		return ArrayDimensions == Other.ArrayDimensions && BaseType == Other.BaseType;
	}

	bool operator !=(const FRigVMType& Other) const
	{
		return ArrayDimensions != Other.ArrayDimensions || BaseType != Other.BaseType;
	}

	bool operator >(const FRigVMType& Other) const
	{
		const int32 Cmp = BaseType.Compare(Other.BaseType);
		if(Cmp == 0)
		{
			return ArrayDimensions > Other.ArrayDimensions;
		}
		return Cmp > 0;
	}

	bool operator <(const FRigVMType& Other) const
	{
		const int32 Cmp = BaseType.Compare(Other.BaseType);
		if(Cmp == 0)
		{
			return ArrayDimensions < Other.ArrayDimensions;
		}
		return Cmp < 0;
	}

	friend uint32 GetTypeHash(const FRigVMType& InType)
	{
		return HashCombine(GetTypeHash(InType.BaseType), GetTypeHash(InType.ArrayDimensions));
	}

protected:

	FRigVMType(const FName& InBaseType, uint8 InArrayDimensions, const TRigVMTypeIndex& InTypeIndex)
	: BaseType(InBaseType)
	, Index(InTypeIndex)
	, ArrayDimensions(InArrayDimensions)
	{}

	FName BaseType;
	mutable TRigVMTypeIndex Index;
	uint8 ArrayDimensions;

	friend struct FRigVMRegistry_NoLock;
	friend struct FRigVMTemplateArgument;
};

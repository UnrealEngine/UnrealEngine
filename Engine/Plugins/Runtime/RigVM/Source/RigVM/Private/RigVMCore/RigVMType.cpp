// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigVMCore/RigVMType.h"
#include "RigVMCore/RigVMRegistry.h"

FRigVMType::FRigVMType(const FString& InCPPTypeString)
: BaseType(NAME_None)
, ArrayDimensions(0)
{
	static const int32 PrefixLength = GetArrayPrefix().Len();
	static const int32 ArrayLengthReduction = PrefixLength + GetArraySuffix().Len(); 

	FStringView View(InCPPTypeString);
	while(View.StartsWith(GetArrayPrefix()))
	{
		View = View.Mid(PrefixLength, View.Len() - ArrayLengthReduction);
		ArrayDimensions++;
	}

	BaseType = *FString(View);
}

const TRigVMTypeIndex& FRigVMType::GetIndex() const
{
	if(Index == INDEX_NONE)
	{
		const FRigVMRegistryReadLock Lock;
		Index = Lock.GetRegistry().GetTypeIndex_NoLock(*this);
	}
	return Index;
}

const TRigVMTypeIndex& FRigVMType::GetIndex_NoLock() const
{
	if(Index == INDEX_NONE)
	{
		Index = FRigVMRegistry_NoLock::GetForRead().GetTypeIndex_NoLock(*this);
	}
	return Index;
}

FString FRigVMType::ToString() const
{
	const int32 ArrayNum = ArrayDimensions;
	FString BaseTypeString = BaseType.ToString();
	if(ArrayNum == 0)
	{
		return BaseTypeString;
	}
	FStringBuilderBase Builder;
	Builder.Reserve(
		BaseTypeString.Len() +
		GetArrayPrefix().Len() * ArrayNum +
		GetArraySuffix().Len() * ArrayNum
	);

	for(int32 ArrayIndex = 0; ArrayIndex < ArrayNum; ArrayIndex++)
	{
		Builder.Append(GetArrayPrefix());
	}
	Builder.Append(BaseTypeString);
	for(int32 ArrayIndex = 0; ArrayIndex < ArrayNum; ArrayIndex++)
	{
		Builder.Append(GetArraySuffix());
	}
	return Builder.ToString();
}

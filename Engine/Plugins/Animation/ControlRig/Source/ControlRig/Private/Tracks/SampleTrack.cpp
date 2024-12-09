// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tracks/SampleTrack.h"

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/////// FSampleTrack
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

template<>
void FSampleTrack<FInstancedStruct>::Serialize(FArchive& InArchive)
{
	FSampleTrackBase::Serialize(InArchive);
	
	int32 ArraySize = Values.Num();
	InArchive << ArraySize;
	
	if(InArchive.IsLoading())
	{
		ValuesStorage.Reset();
		ValuesStorage.SetNum(ArraySize);
	}

	for(int32 Index = 0; Index < ArraySize; Index++)
	{
		ValuesStorage[Index].Serialize(InArchive);
	}

	if(InArchive.IsLoading())
	{
		UpdateValueArrayView();
	}
}

template<>
void FSampleTrack<TArray<FInstancedStruct>>::Serialize(FArchive& InArchive)
{
	FSampleTrackBase::Serialize(InArchive);
	
	int32 OuterArraySize = ValuesStorage.Num();
	InArchive << OuterArraySize;
	
	if(InArchive.IsLoading())
	{
		ValuesStorage.Reset();
		ValuesStorage.SetNum(OuterArraySize);
	}

	for(int32 OuterIndex = 0; OuterIndex < OuterArraySize; OuterIndex++)
	{
		int32 InnerArraySize = ValuesStorage[OuterIndex].Num();
		InArchive << InnerArraySize;
	
		if(InArchive.IsLoading())
		{
			ValuesStorage[OuterIndex].Reset();
			ValuesStorage[OuterIndex].SetNum(InnerArraySize);
		}

		for(int32 InnerIndex = 0; InnerIndex < InnerArraySize; InnerIndex++)
		{
			ValuesStorage[OuterIndex][InnerIndex].Serialize(InArchive);
		}
	}

	if(InArchive.IsLoading())
	{
		UpdateValueArrayView();
	}
}

template<>
int32 FSampleTrack<FInstancedStruct>::GetSizePerValue() const
{
	if(ScriptStruct)
	{
		return sizeof(FInstancedStruct) + ScriptStruct->GetStructureSize();
	}
	return sizeof(FInstancedStruct);
}

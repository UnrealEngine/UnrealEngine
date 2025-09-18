// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/External/Operation.h"

#include "StructUtils/InstancedStruct.h"


namespace UE::Mutable
{
	TSharedPtr<const FInstancedStruct> FContext::GetInput(const FName& OperantName)
	{
		return Inputs.FindAndRemoveChecked(OperantName); // If not found it means that the input was already requested.
	}


	TSharedPtr<const FInstancedStruct>& FContext::GetOutput()
	{
		return Output;
	}
}

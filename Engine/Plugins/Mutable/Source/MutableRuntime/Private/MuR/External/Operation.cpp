// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/External/Operation.h"


namespace UE::Mutable
{
	FValueConst FContext::GetInput(const FName& Name)
	{
		return Inputs.FindAndRemoveChecked(Name);
	}

	void FContext::SetOutput(FValueConst&& Value)
	{
		Output = MoveTemp(Value);
	}
}

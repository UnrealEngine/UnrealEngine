// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowAnyTypeRegistry.h"

namespace UE::Dataflow
{
	bool FAnyTypesRegistry::AreTypesCompatibleStatic(FName TypeA, FName TypeB)
	{
		return GetInstance().AreTypesCompatible(TypeA, TypeB);
	}
	
	FAnyTypesRegistry& FAnyTypesRegistry::GetInstance()
	{
		static FAnyTypesRegistry Instance;
		return Instance;
	}

	bool FAnyTypesRegistry::AreTypesCompatible(FName TypeA, FName TypeB) const
	{
		if (TypeA == TypeB)
		{
			return true;
		}
		if (const FSupportTypeFunction* SupportFuncA = SupportTypeFunctionByName.Find(TypeA))
		{
			if ((*SupportFuncA)(TypeB))
			{
				return true;
			}
		}
		if (const FSupportTypeFunction* SupportFuncB = SupportTypeFunctionByName.Find(TypeB))
		{
			if ((*SupportFuncB)(TypeA))
			{
				return true;
			}
		}
		return false;
	}
};

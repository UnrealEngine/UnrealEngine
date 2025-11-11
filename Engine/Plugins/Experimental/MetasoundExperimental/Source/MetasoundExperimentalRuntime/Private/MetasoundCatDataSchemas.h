// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"

namespace Metasound
{
	void LoadPolymorphicDataSchemas();

	inline FName AddNamespaceToName(const FName InDatatype, const FName InNamespace)
	{
		if (InNamespace != InDatatype && !InDatatype.ToString().StartsWith(InNamespace.ToString()))
		{
			return *FString::Printf(TEXT("%s%s"), *InNamespace.ToString(), *InDatatype.ToString());
		}
		return InDatatype;
	}

	inline FName AddCatNamespaceToName(const FName InDatatype)
	{
		static const FName Cat(TEXT("Cat:"));
		return AddNamespaceToName(InDatatype, Cat);
	}
}

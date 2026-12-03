// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialDomain.h"

#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialDomain)

FString MaterialDomainString(EMaterialDomain MaterialDomain)
{
	static const UEnum* Enum = StaticEnum<EMaterialDomain>();
	check(Enum);
	return Enum->GetNameStringByValue(int64(MaterialDomain));
}

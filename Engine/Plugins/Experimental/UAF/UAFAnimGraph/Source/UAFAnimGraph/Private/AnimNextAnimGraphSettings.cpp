// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextAnimGraphSettings.h"
#include "Factory/AnimGraphFactory.h"

TArray<UClass*> UAnimNextAnimGraphSettings::GetAllowedAssetClasses()
{
	TArray<UClass*> Array;
	Array = UE::UAF::FAnimGraphFactory::GetRegisteredClasses();
	return Array;
}

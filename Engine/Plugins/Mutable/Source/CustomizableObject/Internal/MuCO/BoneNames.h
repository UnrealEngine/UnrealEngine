// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Skeleton.h"

class UModelResources;


class FBoneNames
{
public:
	CUSTOMIZABLEOBJECT_API FBoneNames(const UModelResources& ModelResources);

	mu::FBoneName* Find(const FName& BoneName);
	
	mu::FBoneName FindOrAdd(const FName& BoneName);
	
private:
	TMap<FString, mu::FBoneName> BoneNamesMap;

	FCriticalSection CriticalSection;
};


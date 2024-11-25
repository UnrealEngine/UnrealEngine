// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class IHierarchyTable
{
public:
	virtual int32 GetSelectedEntryIndex() const = 0;

	virtual void RegenerateHierarchy() = 0;
};
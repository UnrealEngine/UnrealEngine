// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class IHierarchyTableEditor
{
public:
	virtual int32 GetSelectedEntryIndex() const = 0;
};
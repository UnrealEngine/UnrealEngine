// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

struct FFastGeoElementType
{
public:
	explicit FFastGeoElementType(const FFastGeoElementType* Parent = nullptr) : ID(++NextUniqueID), ParentType(Parent) {}

	bool operator==(const FFastGeoElementType& Other) const
	{
		return ID == Other.ID || (ParentType != nullptr && *ParentType == Other);
	}

	bool IsA(const FFastGeoElementType& Other) const
	{
		return (ID == Other.ID) || (ParentType && ParentType->IsA(Other));
	}

	/** Returns true if element has the same type ID than the specified type */
	bool IsSameTypeID(uint32 InID) const
	{
		return ID == InID;
	}

private:
	static uint32 NextUniqueID;
	uint32 ID;
	const FFastGeoElementType* ParentType;

	friend class IFastGeoElement;
};
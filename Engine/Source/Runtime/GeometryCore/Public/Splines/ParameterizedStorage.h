// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ParameterizedTypes.h"
#include "Serialization/Archive.h"
namespace UE
{
namespace Geometry
{
namespace Spline
{
/**
 * Pure storage class - no evaluation logic
 */
template<typename ValueType>
class TAttributeStorage
{
    TArray<TStorageEntry<ValueType>> Entries;

public:
	/**
	 * Serialization support for storage entries
	 */
	friend FArchive& operator<<(FArchive& Ar, TAttributeStorage& Storage)
	{
		Ar << Storage.Entries;
		return Ar;
	}

    /**
     * Add a value to the storage with a given parameter
     * @param Value - Value to add
     * @param Parameter - Parameter value in channel's local space
     * @return Index of the added value
     */
    int32 AddValue(const ValueType& Value, float Parameter)
    {
        const int32 Index = Algo::LowerBound(
            Entries, Parameter,
            [](const TStorageEntry<ValueType>& Entry, float Param)
            { 
                return Entry.Parameter <= Param; 
            }
        );
        Entries.Insert({Parameter, Value}, Index);
    	return Index;
    }

	// Read-only access through view
	TArrayView<const TStorageEntry<ValueType>> GetEntries() const
	{
		return Entries;
	}

	// Modifiable access through reference
	TArray<TStorageEntry<ValueType>>& GetEntries()
	{
		return Entries;
	}

    void Clear()
    {
        Entries.Reset();
    }
};
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE

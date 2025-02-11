// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ParameterizedTypes.h"
/**
 * Pure storage class - no evaluation logic
 */
template<typename AttrType>
class FAttributeStorage
{
    TArray<FStorageEntry<AttrType>> Entries;

public:
    int32 AddValue(const AttrType& Value, float Parameter)
    {
        const int32 Index = Algo::LowerBound(
            Entries, Parameter,
            [](const FStorageEntry<AttrType>& Entry, float Param) { 
                return Entry.Parameter <= Param; 
            }
        );
        Entries.Insert({Parameter, Value}, Index);
    	return Index;
    }

    TArrayView<const FStorageEntry<AttrType>> GetEntries() const 
    { 
        return Entries; 
    }

    void Clear()
    {
        Entries.Reset();
    }
};
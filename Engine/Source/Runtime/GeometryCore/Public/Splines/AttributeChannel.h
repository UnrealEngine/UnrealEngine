// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ParameterizedStorage.h"
#include "BaseEvaluator.h"
namespace UE
{
namespace Geometry
{
	
/** Base interface for attribute channels **/
class IAttributeChannelBase
{
public:
	virtual ~IAttributeChannelBase() = default;

	/** Clears all values from this channel */
    virtual void Clear() = 0;

	/** 
	 * Creates a deep copy of this channel
	 * @return A new instance of the channel
	 */
	virtual TUniquePtr<IAttributeChannelBase> Clone() const = 0;

	/**
	 * Serializes the channel to/from an archive
	 * @param Ar - Archive to serialize to/from
	 */
	virtual FArchive& operator<<(FArchive& Ar) = 0;
};

/**
 * Represents a single attribute channel with its own evaluation scheme
 */
template<typename ValueType>
class TAttributeChannel : public IAttributeChannelBase
{
    TAttributeStorage<ValueType> Storage;
    TUniquePtr<TBaseEvaluator<ValueType>> Evaluator;

    // Optional overrides:
    TFunction<TArray<const ValueType*>(TArrayView<const TStorageEntry<ValueType>>, float)> FindWindowOverride;
    TFunction<ValueType(TArrayView<const ValueType* const>, float)> InterpolateOverride;

public:
	TAttributeChannel() 
		: Evaluator(MakeUnique<TBaseEvaluator<ValueType>>())
	{}
	
    explicit TAttributeChannel(TUniquePtr<TBaseEvaluator<ValueType>> InEvaluator)
        : Evaluator(MoveTemp(InEvaluator))
    {
    }

	// Make copying logic live in the channel class
	virtual TUniquePtr<IAttributeChannelBase> Clone() const override
	{
    	return MakeUnique<TAttributeChannel>(*this);
    }
	
	// Add copy constructor to properly clone the evaluator
	TAttributeChannel(const TAttributeChannel& Other)
		: Storage(Other.Storage)
		, FindWindowOverride(Other.FindWindowOverride)
		, InterpolateOverride(Other.InterpolateOverride)
    {
    	if (Other.Evaluator)
    	{
    		Evaluator = Other.Evaluator->Clone();
    	}
    }

	// Add copy assignment
	TAttributeChannel& operator=(const TAttributeChannel& Other)
    {
    	if (this != &Other)
    	{
    		Storage = Other.Storage;
    		FindWindowOverride = Other.FindWindowOverride;
    		InterpolateOverride = Other.InterpolateOverride;

    		if (Other.Evaluator)
    		{
    			Evaluator = Other.Evaluator->Clone();
    		}
    		else
    		{
    			Evaluator.Reset();
    		}
    	}
    	return *this;
    }

    virtual FArchive& operator<<(FArchive& Ar) override
    {
    	// Serialize storage
    	Ar << Storage;
        
    	// Handle evaluator serialization
    	bool bHasEvaluator = Evaluator != nullptr;
    	Ar << bHasEvaluator;
        
    	if (Ar.IsSaving())
    	{
    		if (bHasEvaluator)
    		{
    			*Evaluator << Ar;
    		}
    	}
    	else
    	{
    		if (bHasEvaluator)
    		{
    			// Create appropriate evaluator type and serialize
    			if (!Evaluator)
    			{
    				Evaluator = MakeUnique<TBaseEvaluator<ValueType>>();
    			}
    			*Evaluator << Ar;
    		}
    	}
        
    	return Ar;
    }

	/**
	 * Clears all values from this channel
	 */
	virtual void Clear() override
	{
		Storage.Clear();
	}
	
    /**
     * Adds a new value to the channel at the given parameter
     * @param Value 
     * @param Parameter
     * @return Index of the added value
     */
    int32 AddValue(const ValueType& Value, float Parameter)
    {
        return Storage.AddValue(Value, Parameter);
    }

    /**
     * Evaluates the channel at the given parameter in channel space
     * @param Parameter - Parameter value in channel's local space
     */
    ValueType Evaluate(float Parameter) const
    {
        if (Storage.GetEntries().Num() == 0) return ValueType();
        if (Storage.GetEntries().Num() == 1) return Storage.GetEntries()[0].Value;

        // Get window using override or evaluator
        TArray<const ValueType*> Window;
        if (FindWindowOverride)
        {
            Window = FindWindowOverride(Storage.GetEntries(), Parameter);
        }
        else
        {
            Window = Evaluator->FindWindow(Storage.GetEntries(), Parameter);
        }
        if (Window.Num() == 0) return ValueType();
        
        if (InterpolateOverride)
        {
            return InterpolateOverride(Window, Parameter);
        }
        return Evaluator->InterpolateWindow(Window, Parameter);
    }

    TBaseEvaluator<ValueType>& GetEvaluator()
    {
        return *Evaluator;
    }
    
    const TBaseEvaluator<ValueType>& GetEvaluator() const
    {
        return *Evaluator;
    }
    
    // Access to underlying storage
    const TAttributeStorage<ValueType>& GetStorage() const
    {
        return Storage;
    }
    

    // Set overrides
    void SetFindWindowOverride(TFunction<TArray<const ValueType*>(TArrayView<const TStorageEntry<ValueType>>, float)> Override)
    {
        FindWindowOverride = MoveTemp(Override);
    }

    void SetInterpolateOverride(TFunction<ValueType(TArrayView<const ValueType* const>, float)> Override)
    {
        InterpolateOverride = MoveTemp(Override);
    }
    
    // Clear overrides
    void ClearOverrides()
    {
        FindWindowOverride = nullptr;
        InterpolateOverride = nullptr;
    }
};

} // end namespace UE::Geometry
} // end namespace UE
// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ParameterizedStorage.h"
#include "BaseEvaluator.h"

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
};

/**
 * Represents a single attribute channel with its own evaluation scheme
 */
template<typename AttrType>
class FAttributeChannel : public IAttributeChannelBase
{
    FAttributeStorage<AttrType> Storage;
    TUniquePtr<TBaseEvaluator<AttrType>> Evaluator;

    // Optional overrides:
    TFunction<TArray<const AttrType*>(TArrayView<const FStorageEntry<AttrType>>, float)> FindWindowOverride;
    TFunction<AttrType(TArrayView<const AttrType* const>, float)> InterpolateOverride;

public:
    explicit FAttributeChannel(TUniquePtr<TBaseEvaluator<AttrType>> InEvaluator)
        : Evaluator(MoveTemp(InEvaluator))
    {
    }

	// Make copying logic live in the channel class
	virtual TUniquePtr<IAttributeChannelBase> Clone() const override
	{
    	return MakeUnique<FAttributeChannel>(*this);
    }
	
	// Add copy constructor to properly clone the evaluator
	FAttributeChannel(const FAttributeChannel& Other)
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
	FAttributeChannel& operator=(const FAttributeChannel& Other)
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
    int32 AddValue(const AttrType& Value, float Parameter)
    {
        return Storage.AddValue(Value, Parameter);
    }

    /**
     * Evaluates the channel at the given parameter in channel space
     * @param Parameter - Parameter value in channel's local space
     */
    AttrType Evaluate(float Parameter) const
    {
        if (Storage.GetEntries().Num() == 0) return AttrType();
        if (Storage.GetEntries().Num() == 1) return Storage.GetEntries()[0].Value;

        // Get window using override or evaluator
        TArray<const AttrType*> Window;
        if (FindWindowOverride)
        {
            Window = FindWindowOverride(Storage.GetEntries(), Parameter);
        }
        else
        {
            Window = Evaluator->FindWindow(Storage.GetEntries(), Parameter);
        }
        if (Window.Num() == 0) return AttrType();
        
        if (InterpolateOverride)
        {
            return InterpolateOverride(Window, Parameter);
        }
        return Evaluator->InterpolateWindow(Window, Parameter);
    }

    TBaseEvaluator<AttrType>& GetEvaluator()
    {
        return *Evaluator;
    }
    
    const TBaseEvaluator<AttrType>& GetEvaluator() const
    {
        return *Evaluator;
    }
    
    // Access to underlying storage
    const FAttributeStorage<AttrType>& GetStorage() const
    {
        return Storage;
    }
    

    // Set overrides
    void SetFindWindowOverride(TFunction<TArray<const AttrType*>(TArrayView<const FStorageEntry<AttrType>>, float)> Override)
    {
        FindWindowOverride = MoveTemp(Override);
    }

    void SetInterpolateOverride(TFunction<AttrType(TArrayView<const AttrType* const>, float)> Override)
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

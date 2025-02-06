// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AttributeChannel.h"
#include "BaseEvaluator.h"

/** Flags controlling what data gets copied during spline cloning */
enum class ESplineCloneFlags : uint32
{
	None               = 0,
	CoreData           = 1 << 0,   // Core spline data (points, tangents etc.)
	Attributes		   = 1 << 1,   // Attribute channels
    
	// Common combinations
	All = CoreData | Attributes,
	CoreOnly = CoreData
};
ENUM_CLASS_FLAGS(ESplineCloneFlags);

// Default evaluator for metadata/attributes that follows parent spline's parameter space
template <typename ValueType, typename SplineT, int32 SplineD>
class TAttributeChannelEvaluator final : public TBaseEvaluator<ValueType>
{
public:
	// Make parent interface type accessible
	using InterfaceType = TBaseEvaluator<ValueType>;

	using SplineValueType = typename TChooseVectorType<SplineT, SplineD>::Type;
	const TBaseEvaluator<SplineValueType>& ParentEvaluator;

public:
	explicit TAttributeChannelEvaluator(const TBaseEvaluator<SplineValueType>& InParentEvaluator)
		: ParentEvaluator(InParentEvaluator)
	{
	}

	virtual TUniquePtr<TBaseEvaluator<ValueType>> Clone() const override
	{
		return MakeUnique<TAttributeChannelEvaluator<ValueType, SplineT, SplineD>>(ParentEvaluator);
	}
	
	virtual int32 GetDegree() const override
	{
		return ParentEvaluator.GetDegree();
	}

protected:
	virtual float GetParentSpaceMapping(float NormalizedParam) const override
	{
		return ParentEvaluator.MapToParentSpace(NormalizedParam);
	}

	virtual float GetNormalizedSpaceMapping(float ParentParam) const override
	{
		return ParentEvaluator.MapFromParentSpace(ParentParam);
	}

};

/**
 * Base spline class with support for varied attribute channels
 */
template <typename ScalarType, int32 Dimensions>
class TSplineBase
{
public:
	using FValue = typename TChooseVectorType<ScalarType, Dimensions>::Type;

protected:
	TUniquePtr<FAttributeChannel<FValue>> Values;
	TMap<FName, TUniquePtr<IAttributeChannelBase>> AttributeChannels;

public:
	explicit TSplineBase(
		TUniquePtr<TBaseEvaluator<FValue>> Evaluator)
		: Values(MakeUnique<FAttributeChannel<FValue>>(MoveTemp(Evaluator)))
	{
	}

	virtual ~TSplineBase() = default;

	
	/**
	  * Creates an attribute channel with a custom evaluator
	  */
	template <typename AttrType>
	void CreateAttributeChannel(
		const FName& Name,
		TUniquePtr<TBaseEvaluator<AttrType>> Evaluator)
	{
		// Ensure attribute interpolation degree doesn't exceed spline degree
		const int32 SplineDegree = Values->GetEvaluator().GetDegree();
		const int32 AttrDegree = Evaluator->GetDegree();

		if (AttrDegree > SplineDegree)
		{
			// Log an explicit error
			UE_LOG(LogSpline, Error, TEXT("Attribute channel '%s' has a degree (%d) greater than the spline degree (%d). This is not allowed."),
				*Name.ToString(), AttrDegree, SplineDegree);
			
			return;
		}

		TUniquePtr<FAttributeChannel<AttrType>> Channel = MakeUnique<FAttributeChannel<AttrType>>(MoveTemp(Evaluator));
		AttributeChannels.Add(Name, MoveTemp(Channel));
	}

	/**
	 * Creates an attribute channel that follows the spline's evaluation pattern
	 */
	template <typename AttrType>
	void CreateAttributeChannel(const FName& Name)
	{
		using AttributeEvaluator = TAttributeChannelEvaluator<AttrType, ScalarType, Dimensions>;
		const TBaseEvaluator<FValue>& SplineEvaluator = Values->GetEvaluator();
    
		// Create the evaluator
		TUniquePtr<AttributeEvaluator> Evaluator = MakeUnique<AttributeEvaluator>(SplineEvaluator);
    
		// Release ownership and create new unique ptr of base type
		TUniquePtr<TBaseEvaluator<AttrType>> BaseEvaluator(Evaluator.Release());
    
		CreateAttributeChannel(Name, MoveTemp(BaseEvaluator));
	}

	template <typename AttrType>
	int32 AddAttributeValue(
		FName Name,
		const AttrType& Value,
		float Parameter)
	{
		if (FAttributeChannel<AttrType>* Channel = GetAttributeChannel<AttrType>(Name))
		{
			return Channel->AddValue(Value, Parameter);
		}
		return INDEX_NONE;
	}

	virtual int32 AddValue(const FValue& Value, float Parameter)
	{
		Values->GetEvaluator().ExpandRangeToInclude(Parameter);
		return Values->AddValue(Value, Parameter);		
	}

	FValue Evaluate(float Parameter) const
	{
		return Values->Evaluate(Parameter);
	}

	/** 
	 * Evaluates an attribute at the given parameter in parent space
	 * @param Name - Name of the attribute channel
	 * @param Parameter - Parameter value in parent spline space
	 */
	template <typename AttrType>
	AttrType EvaluateAttribute(FName Name, float Parameter) const
	{
		if (const FAttributeChannel<AttrType>* Channel = GetAttributeChannel<AttrType>(Name))
		{
			// Convert from parent space to channel's local space
			const float ChannelParam = Channel->GetEvaluator().MapFromParentSpace(Parameter);
			// Evaluate in channel's local space
			return Channel->Evaluate(ChannelParam);
		}
		return AttrType();
	}

	virtual void Clear()
	{
		Values->Clear();
		for (TTuple<FName, TUniquePtr<IAttributeChannelBase>>& Pair : AttributeChannels)
		{
			static_cast<FAttributeChannel<FValue>*>(Pair.Value.Get())->Clear();
		}
	}

	/**
	 * Clears all values from a specific attribute channel
	 * @param Name - Name of the attribute channel to clear
	 * @return true if the channel was found and cleared, false otherwise
	 */
	bool ClearAttributeChannel(const FName& Name)
	{
		if (const TUniquePtr<IAttributeChannelBase>* Channel = AttributeChannels.Find(Name))
		{
			(*Channel)->Clear();
			return true;
		}
		return false;
	}

	/** 
	 * Auto-expands parameter range to include all control points.
	 * Called automatically when adding points outside current range.
	 */
	void UpdateParameterRange()
	{
		if (GetNumKeys() < 2) return;

		const auto& Entries = Values->GetStorage().GetEntries();
		const float NewStart = Entries[0].Parameter;
		const float NewEnd = Entries.Last().Parameter;
        
		SetParameterRange(NewStart, NewEnd);
	}
	
	/** 
	 * Sets the parameter range for evaluation. This remaps how parameters are interpreted
	 * but does not move control points.
	 * @param InStart - New start parameter
	 * @param InEnd - New end parameter 
	 */
	void SetParameterRange(float InStart, float InEnd)
	{
		Values->GetEvaluator().SetParentSpaceRange(InStart, InEnd);
	}

	/**
	 *  Get custom parameter range in parent space
	 *  @param OutStart - Start of the range
	 *	@param OutEnd - End of the range	
	 */ 
	void GetParameterRange(float& OutStart, float& OutEnd) const
	{
		Values->GetEvaluator().GetParentSpaceRange(OutStart, OutEnd);
	}

	/** Set Pre-Infinity handling mode when out of bounds */ 
	void SetPreInfinityMode(EOutOfBoundsHandlingMode InMode)
	{
		Values->GetEvaluator().SetPreInfinityMode(InMode);
	}

	/** Set Post-Infinity handling mode when out of bounds */
	void SetPostInfinityMode(EOutOfBoundsHandlingMode InMode)
	{
		Values->GetEvaluator().SetPostInfinityMode(InMode);
	}

	/** Get the current post-infinity mode */
	EOutOfBoundsHandlingMode GetPreInfinityMode() const
	{
		return Values->GetEvaluator().GetPreInfinityMode();
	}

	/** Get the current post-infinity mode */
	EOutOfBoundsHandlingMode GetPostInfinityMode() const
	{
		return Values->GetEvaluator().GetPostInfinityMode();
	}
	
	/** Access to the spline's evaluator for attribute channels */
	const TBaseEvaluator<FValue>& GetSplineEvaluator() const
	{
		return Values->GetEvaluator();
	}

	/** For derived classes that need concrete type access */
	template <typename EvaluatorType>
	EvaluatorType& GetEvaluatorAs()
	{
		return static_cast<EvaluatorType&>(Values->GetEvaluator());
	}

	template <typename EvaluatorType>
	const EvaluatorType& GetEvaluatorAs() const
	{
		return static_cast<const EvaluatorType&>(Values->GetEvaluator());
	}

	int32 GetNumKeys() const
	{
		return Values->GetStorage().GetEntries().Num();
	}

	FValue GetValueAt(int32 Index) const
	{
		return Values->GetStorage().GetEntries()[Index].Value;
	}

	float GetParameterAt(int32 Index) const
	{
		return Values->GetStorage().GetEntries()[Index].Parameter;
	}

	/**
	* Creates a clone of this spline, copying all specified data.
	* @param CloneFlags - Flags controlling what data gets copied
	* @return A new spline containing the copied data
	*/
	TSharedPtr<TSplineBase> Clone(ESplineCloneFlags CloneFlags = ESplineCloneFlags::All) const
	{
		TSharedPtr<TSplineBase> NewSpline = CopyBaseData(CloneFlags);
		OnClone(NewSpline, CloneFlags);
		return NewSpline;
	}
	
protected:
	template <typename AttrType>
	FAttributeChannel<AttrType>* GetAttributeChannel(const FName Name)
	{
		TUniquePtr<IAttributeChannelBase>* Found = AttributeChannels.Find(Name);
		return Found ? static_cast<FAttributeChannel<AttrType>*>(Found->Get()) : nullptr;
	}

	template <typename AttrType>
	const FAttributeChannel<AttrType>* GetAttributeChannel(const FName Name) const
	{
		const TUniquePtr<IAttributeChannelBase>* Found = AttributeChannels.Find(Name);
		return Found ? static_cast<const FAttributeChannel<AttrType>*>(Found->Get()) : nullptr;
	}

	/** Hook for derived classes to copy their specific data after base data is copied */
	virtual void OnClone(TSharedPtr<TSplineBase> NewSpline, ESplineCloneFlags CloneFlags) const {}
	
private:
	/**
	 * Creates a new instance of the correct derived type for cloning.
	 */
	virtual TSharedPtr<TSplineBase> CreateNewInstance() const = 0;
	
	/** Creates a new instance and copies common base class state */
	TSharedPtr<TSplineBase> CopyBaseData(ESplineCloneFlags CloneFlags) const
	{
		// Core data is always required for a valid clone
		check(EnumHasAnyFlags(CloneFlags, ESplineCloneFlags::CoreData));
        
		// Create new instance of correct derived type
        TSharedPtr<TSplineBase> NewSpline = CreateNewInstance();
        NewSpline->Values = MakeUnique<FAttributeChannel<FValue>>(*Values);
		
		// Copy parameter range settings
		float Start, End;
		GetParameterRange(Start, End);
		NewSpline->SetParameterRange(Start, End);
			
		// Copy out-of-bounds handling mode
		NewSpline->SetPostInfinityMode(GetPostInfinityMode());
		NewSpline->SetPreInfinityMode(GetPreInfinityMode());

		if (EnumHasAnyFlags(CloneFlags, ESplineCloneFlags::Attributes))
		{
			// Copy all attribute channels
			for (const auto& AttributePair : AttributeChannels)
			{
				const FName& Name = AttributePair.Key;
				const TUniquePtr<IAttributeChannelBase>& Channel = AttributePair.Value;

				// Use type erasure to copy the channel without knowing its concrete type
				if (const FAttributeChannel<FValue>* TypedChannel = static_cast<const FAttributeChannel<FValue>*>(Channel.Get()))
				{
					NewSpline->AttributeChannels.Add(Name, MakeUnique<FAttributeChannel<FValue>>(*TypedChannel));
				}
			}
		}
		return NewSpline;
	}
};


// Common type definitions for convenience and readability
using FSpline2f = TSplineBase<float, 2>;
using FSpline3f = TSplineBase<float, 3>;
using FSpline2d = TSplineBase<double, 2>;
using FSpline3d = TSplineBase<double, 3>;

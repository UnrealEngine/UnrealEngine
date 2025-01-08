// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGPropertyAccessor.h"

#include "Components/SplineComponent.h"

enum class EPCGInterpCurveAccessorTarget
{
	Value,
	ArriveTangent,
	LeaveTangent,
	InterpMode
};

/**
* Templated accessor for any interp curve. It's important that the keys only have a single value, the struct that holds the spline curve, since
* the interp curve is basically an array.
* Keys supported: PCGSplineData, FPCGSplineStruct, FSplineCurves
*/
template <typename CurveType,
	EPCGInterpCurveAccessorTarget Target = EPCGInterpCurveAccessorTarget::Value,
	std::enable_if_t<std::is_base_of_v<FInterpCurve<typename CurveType::ElementType>, CurveType>, int> = 0>
class FPCGInterpCurveAccessor : public IPCGAttributeAccessorT<FPCGInterpCurveAccessor<CurveType, Target>>, IPCGPropertyChain
{
public:
	// The underlying type is either the Curve element type or the same as the enum property accessor if the target is the InterpMode, as it is an enum below.
	using Type = std::conditional_t<Target == EPCGInterpCurveAccessorTarget::InterpMode, FPCGEnumPropertyAccessor::Type, typename CurveType::ElementType>;
	using Super = IPCGAttributeAccessorT<FPCGInterpCurveAccessor<CurveType, Target>>;

	FPCGInterpCurveAccessor(const FStructProperty* InProperty, TArray<const FProperty*>&& ExtraProperties = {})
		: Super(/*bInReadOnly=*/ false)
		, IPCGPropertyChain(InProperty, std::move(ExtraProperties))
		, Property(InProperty)
	{
		static_assert(PCG::Private::IsPCGType<Type>());		
		check(Property && Property->Struct->IsChildOf(TBaseStructure<CurveType>::Get()));
		TopPropertyStruct = GetTopPropertyStruct();
	}

	bool GetRangeImpl(TArrayView<Type> OutValues, int32 Index, const IPCGAttributeAccessorKeys& Keys) const
	{
		// Spline struct contains an array, so there is only a single address, to the array.
		const void* ContainerKeys = nullptr;
		TArrayView<const void*> ContainerKeysView(&ContainerKeys, 1);
		if (!Keys.GetKeys(Index, ContainerKeysView))
		{
			return false;
		}

		// Validation to not access keys that are not the expected type. Done after the GetKeys, as we also want to discard other type of incompatible
		// keys (like a Default Metadata entry key)
		if (!ensure(Keys.IsClassSupported(TopPropertyStruct)))
		{
			return false;
		}

		PCGPropertyAccessor::AddressOffset(GetPropertyChain(), ContainerKeysView);

		const CurveType& InterpCurve = *static_cast<const CurveType*>(ContainerKeys);
		const int32 NumPoints = InterpCurve.Points.Num();
		
		if (NumPoints == 0)
		{
			return false;
		}
		
		for (int32 i = 0; i < OutValues.Num(); ++i)
		{
			const int32 CurrIndex = (Index + i) % NumPoints;
			if constexpr (Target == EPCGInterpCurveAccessorTarget::InterpMode)
			{
				OutValues[i] = static_cast<Type>(ConvertInterpCurveModeToSplinePointType(InterpCurve.Points[CurrIndex].InterpMode));
			}
			else if constexpr (Target == EPCGInterpCurveAccessorTarget::ArriveTangent)
			{
				OutValues[i] = InterpCurve.Points[CurrIndex].ArriveTangent;
			}
			else if constexpr (Target == EPCGInterpCurveAccessorTarget::LeaveTangent)
			{
				OutValues[i] = InterpCurve.Points[CurrIndex].LeaveTangent;
			}
			else // if constexpr (Target == EPCGInterpCurveAccessorTarget::Value)
			{
				OutValues[i] = InterpCurve.Points[CurrIndex].OutVal;
			}
		}

		return true;
	}

	bool SetRangeImpl(TArrayView<const Type> InValues, int32 Index, IPCGAttributeAccessorKeys& Keys, EPCGAttributeAccessorFlags)
	{		
		// Spline struct contains an array, so there is only a single address, to the array.
		void* ContainerKeys = nullptr;
		TArrayView<void*> ContainerKeysView(&ContainerKeys, 1);
		if (!Keys.GetKeys(Index, ContainerKeysView))
		{
			return false;
		}

		// Validation to not access keys that are not the expected type. Done after the GetKeys, as we also want to discard other type of incompatible
		// keys (like a Default Metadata entry key)
		if (!ensure(Keys.IsClassSupported(TopPropertyStruct)))
		{
			return false;
		}

		PCGPropertyAccessor::AddressOffset(GetPropertyChain(), ContainerKeysView);

		CurveType& InterpCurve = *static_cast<CurveType*>(ContainerKeys);
		const int32 NumPoints = InterpCurve.Points.Num();
		if (NumPoints == 0)
		{
			return false;
		}
		
		for (int32 i = 0; i < InValues.Num(); ++i)
		{
			const int32 CurrIndex = (Index + i) % NumPoints;

			if constexpr (Target == EPCGInterpCurveAccessorTarget::InterpMode)
			{
				InterpCurve.Points[CurrIndex].InterpMode = ConvertSplinePointTypeToInterpCurveMode(static_cast<ESplinePointType::Type>(InValues[i]));
			}
			else if constexpr (Target == EPCGInterpCurveAccessorTarget::ArriveTangent)
			{
				InterpCurve.Points[CurrIndex].ArriveTangent = InValues[i];
			}
			else if constexpr (Target == EPCGInterpCurveAccessorTarget::LeaveTangent)
			{
				InterpCurve.Points[CurrIndex].LeaveTangent = InValues[i];
			}
			else // if constexpr (Target == EPCGInterpCurveAccessorTarget::Value)
			{
				InterpCurve.Points[CurrIndex].OutVal = InValues[i];
			}
		}

		return true;
	}

private:
	const FStructProperty* Property = nullptr;
	const UStruct* TopPropertyStruct = nullptr;
};
// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/DecaysTo.h"
#include "PropertyBindingDataView.h"
#include "SceneStateExecutionContext.h"
#include "SceneStatePropertyUtils.h"

struct FSceneStatePropertyReference;

namespace UE::SceneState
{
	/**
	 * Attempts to call the Dest Property's setter with a provided source value
	 * @param InDestValuePtr the value pointer to get the container ptr from (to pass back into FProperty::CallSetter)
	 * @param InDestProperty the destination property to copy to
	 * @param InSourceValuePtr pointer to the source data to copy from
	 * @param InArrayIndex the array index to set within the destination property (necessary if property has an Array Dim > 1, 0 otherwise)
	 * @return true if the setter call was made
	 */
	SCENESTATETASKS_API bool CallValueSetter(uint8* InDestValuePtr, const FProperty* InDestProperty, const uint8* InSourceValuePtr, int32 InArrayIndex = 0);

	/** A Setter Task Instance is valid if it has a valid 'Value' member, as well as a 'Target' FSceneStatePropertyReference member */
	template<typename InTaskInstanceType>
	concept CSetterTaskInstanceTypeable = requires(const InTaskInstanceType& InTaskInstance)
	{
		InTaskInstance.Value;
		{ InTaskInstance.Target }->UE::CDecaysTo<FSceneStatePropertyReference>;
	};

	/** A Setter Task is valid if it has the FInstanceDataType for its Task Instance type, and this Task Instance meets the requirements to be a Setter Task Instance*/
	template<typename InTaskType>
	concept CSetterTaskTypeable = CSetterTaskInstanceTypeable<typename InTaskType::FInstanceDataType>;

	/**
	 * Sets the Task Instance's value to the Task Instance's property reference
	 * @param InTask the FSceneStateTask object
	 * @param InContext the current execution context
	 * @param InTaskInstance view of the task instance data
	 */
	template<CSetterTaskTypeable InTaskType>
	void SetValue(const InTaskType& InTask, const FSceneStateExecutionContext& InContext, FStructView InTaskInstance)
	{
		typename InTaskType::FInstanceDataType& Instance = InTaskInstance.Get<typename InTaskType::FInstanceDataType>();

		using FValueType = decltype(Instance.Value);

		const FSceneStateBindingResolvedReference* ResolvedReference = FindResolvedReference(InContext, Instance.Target);
		if (!ResolvedReference || !ResolvedReference->SourceLeafProperty || !TDataTypeHelper<FValueType>::IsValid(ResolvedReference->SourceLeafProperty))
		{
			return;
		}

		uint8* const ValuePtr = ResolveProperty(InContext, *ResolvedReference);
		if (!ValuePtr)
		{
			return;
		}

		// Attempt to call setter if available
		if (!CallValueSetter(ValuePtr, ResolvedReference->SourceLeafProperty, reinterpret_cast<const uint8*>(&Instance.Value)))
		{
			// The setter wasn't called, set the value of the property directly
			*reinterpret_cast<FValueType*>(ValuePtr) = Instance.Value;
		}
	}

} // UE::SceneState

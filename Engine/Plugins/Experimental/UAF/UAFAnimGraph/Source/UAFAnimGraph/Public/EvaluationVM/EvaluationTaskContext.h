// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/Attributes/AttributeBindingData.h"
#include "UAF/ValueRuntime/AttributeCollection.h"

#define UE_API UAFANIMGRAPH_API

class UAbstractSkeletonSetBinding;
class USkeleton;

namespace UE::UAF
{
	/*
	 * Evaluation Task Context
	 *
	 * Encapsulates the state that controls what values tasks should produce.
	 */
	class FEvaluationTaskContext final
	{
	public:
		UE_API FEvaluationTaskContext();
		UE_API FEvaluationTaskContext(const UAbstractSkeletonSetBinding& SetBinding, FName SetName);

		// Returns whether or not this context is valid
		[[nodiscard]] UE_API bool IsValid() const;

		// Returns the abstract skeleton set binding asset we are evaluating with (or nullptr if we aren't valid)
		[[nodiscard]] UE_API const UAbstractSkeletonSetBinding* GetSetBinding() const;

		// Returns the concrete skeleton we are evaluating with (or nullptr if we aren't valid)
		[[nodiscard]] UE_API const USkeleton* GetSkeleton() const;

		// Returns the named set we are currently evaluating with (or nullptr if we aren't valid)
		[[nodiscard]] UE_API const FAttributeNamedSetPtr& GetNamedSet() const;

		// Sets the named set
		// Returns true if we succeeded and the set exists in the current binding, false otherwise
		[[nodiscard]] UE_API bool SetNamedSet(FName SetName);

		// Returns the default attribute values for the current named set (or nullptr if we aren't valid)
		[[nodiscard]] UE_API const FAttributeCollectionPtr& GetDefaultAttributeValues() const;

	private:
		// The set binding we are evaluating with
		const UAbstractSkeletonSetBinding* SetBinding = nullptr;

		// The target skeleton we are evaluating with
		const USkeleton* Skeleton = nullptr;

		// Binding data owned by the set binding
		FAttributeBindingDataPtr BindingData;

		// Named set instance to produce an output for
		FAttributeNamedSetPtr NamedSet;

		// Default values as specified by the current set binding and named set
		FAttributeCollectionPtr DefaultAttributeValues;
	};
}

#undef UE_API

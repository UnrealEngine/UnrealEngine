// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "StateTree.h"
#include "StateTreeSchema.h"
#include "StateTreeExecutionTypes.h"
#include "Templates/Casts.h"

#include <type_traits>

#include "StateTreeLinker.generated.h"

#define UE_API STATETREEMODULE_API

UENUM()
enum class EStateTreeLinkerStatus : uint8
{
	Succeeded,
	Failed,
};

/**
 * The StateTree linker is used to resolved references to various StateTree data at load time.
 * @see TStateTreeExternalDataHandle<> for example usage.
 */
struct FStateTreeLinker
{
	UE_API explicit FStateTreeLinker(TNotNull<const UStateTree*> InStateTree);

	UE_DEPRECATED(5.7, "Use the constructor with the StateTree pointer.")
	explicit FStateTreeLinker(const UStateTreeSchema* InSchema)
		: Schema(InSchema)
	{}
	
	/** @returns the linking status. */
	EStateTreeLinkerStatus GetStatus() const
	{
		return Status;
	}

	/** @returns the StateTree asset. */
	const UStateTree* GetStateTree() const
	{
		return StateTree.Get();
	}
	
	/**
	 * Links reference to an external UObject, UStruct or IInterface.
	 * @param Handle Reference to TStateTreeExternalDataHandle<> with UOBJECT, USTRUCT or IINTERFACE type to link to.
	 */
	template <typename T>
	void LinkExternalData(T& Handle)
	{
		if constexpr (std::is_base_of_v<UObject, typename T::DataType>)
		{
			LinkExternalData(Handle, T::DataType::StaticClass(), T::DataRequirement);
		}
		else if constexpr (TIsIInterface<typename T::DataType>::Value)
		{
			LinkExternalData(Handle, T::DataType::UClassType::StaticClass(), T::DataRequirement);
		}
		else
		{
			LinkExternalData(Handle, T::DataType::StaticStruct(), T::DataRequirement);
		}
	}

	/**
	 * Links reference to an external Object or Struct.
	 * This function should only be used when TStateTreeExternalDataHandle<> cannot be used, i.e. the Struct is based on some data.
	 * @param Handle Reference to link to.
	 * @param Struct Expected type of the Object or Struct to link to.
	 * @param Requirement Describes if the external data is expected to be required or optional.
	 */
	UE_API void LinkExternalData(FStateTreeExternalDataHandle& Handle, const UStruct* Struct, const EStateTreeExternalDataRequirement Requirement);

	/** @return linked external data descriptors. */
	const TArrayView<const FStateTreeExternalDataDesc> GetExternalDataDescs() const
	{
		return ExternalDataDescs;
	}

protected:
	TStrongObjectPtr<const UStateTree> StateTree;
	TStrongObjectPtr<const UStateTreeSchema> Schema;
	EStateTreeLinkerStatus Status = EStateTreeLinkerStatus::Succeeded;
	TArray<FStateTreeExternalDataDesc> ExternalDataDescs;
};

#undef UE_API

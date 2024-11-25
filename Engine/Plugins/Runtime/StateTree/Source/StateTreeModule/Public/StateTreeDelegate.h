// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateTreeIndexTypes.h"
#include "StateTreeDelegate.generated.h"

 /**
  * StateTree's internal delegate dispatcher.
  */
USTRUCT(BlueprintType)
struct STATETREEMODULE_API FStateTreeDelegateDispatcher
{
	GENERATED_BODY()

public:
	/**
	 * Used internally.
	 * @return ID of the delegate.
	 */
	FStateTreeIndex16 GetDelegateID() const
	{
		return ID;
	}

	/**
	 * Used internally.
	 * @return if dispatcher is valid.
	 */
	bool IsValid() const
	{
		return ID.IsValid();
	}

private:
	UPROPERTY()
	FStateTreeIndex16 ID = FStateTreeIndex16::Invalid;

	friend struct FStateTreePropertyBindingCompiler;
};

/**
 * StateTree's internal delegate listener.
 */
USTRUCT()
struct STATETREEMODULE_API FStateTreeDelegateListener
{
	GENERATED_BODY()

public:
	/**
	 * Used internally.
	 * @return ID of the bound delegate.
	 */
	FStateTreeIndex16 GetBoundDispatcherID() const
	{
		return DispatcherID;
	}

	/**
	 * Used internally.
	 * @return ID of the listener.
	 */
	FStateTreeIndex16 GetListenerID() const
	{
		return ListenerID;
	}

	/**
	 * Used internally.
	 * @return if the listener is valid.
	 */
	bool IsValid() const
	{
		return DispatcherID.IsValid() && ListenerID.IsValid();
	}

private:
	UPROPERTY()
	FStateTreeIndex16 DispatcherID = FStateTreeIndex16::Invalid;

	UPROPERTY()
	FStateTreeIndex16 ListenerID = FStateTreeIndex16::Invalid;

	friend struct FStateTreePropertyBindingCompiler;
};
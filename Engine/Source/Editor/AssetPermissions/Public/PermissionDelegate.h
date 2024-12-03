// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * Required interface for asset permission delegates.
 */
class IPermissionDelegate
{
public:
	/** @return TRUE if the delegate has one or more registered owners. */
	virtual bool HasFiltering() const = 0;
};

/**
 * Template class for typed asset permission delegates.
 * 
 * Note: Delegate function bindings must return a true/false result.
 */
template<typename DelegateType
	UE_REQUIRES(std::is_same_v<bool, typename DelegateType::RetValType>)>
class TPermissionDelegate : public IPermissionDelegate
{
public:
	explicit TPermissionDelegate(FName InDelegateId)
		: DelegateId(InDelegateId)
	{
	}

	virtual ~TPermissionDelegate()
	{
	}

	// Begin IPermissionDelegate interface
	virtual bool HasFiltering() const override
	{
		return !DelegateMap.IsEmpty();
	}
	// End IPermissionDelegate interface

	/** @return The unique ID associated with the owned delegate map. */
	FName GetId() const
	{
		return DelegateId;
	}

	/** @return TRUE if one or more registered delegates are bound to a function. */
	bool IsBound() const
	{
		for (typename TMap<FName, DelegateType>::TConstIterator It(DelegateMap); It; ++It)
		{
			if (It->Value.IsBound())
			{
				return true;
			}
		}

		return false;
	}

	/**
	 * Functor to invoke the registered set of delegates based on its signature.
	 * 
	 * - If no delegates are registered, the functor will return TRUE (not filtered).
	 * - If no registered delegates are bound, the functor will return FALSE (filtered).
	 * - Otherwise, the functor will invoke all bound delegates until any one returns TRUE.
	 */
	template<typename ... Args>
	bool operator()(Args&& ... args) const
	{
		bool bResult = DelegateMap.IsEmpty();
		for (typename TMap<FName, DelegateType>::TConstIterator It(DelegateMap); It && !bResult; ++It)
		{
			if (It->Value.IsBound())
			{
				bResult |= It->Value.Execute(Forward<Args>(args)...);
			}
		}

		return bResult;
	}

	/**
	 * Register a delegate for a specific owner name.
	 * 
	 * @param OwnerName		Owner name to map it to.
	 * @param InDelegate	The delegate to register.
	 */
	void Register(FName OwnerName, DelegateType InDelegate)
	{
		DelegateMap.FindOrAdd(OwnerName, InDelegate);
	}

	/**
	 * Remove all delegates registered to an owner name.
	 */
	void Unregister(FName OwnerName)
	{
		DelegateMap.Remove(OwnerName);
	}

private:
	FName DelegateId = NAME_None;
	TMap<FName, DelegateType> DelegateMap;
};
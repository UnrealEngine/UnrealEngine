// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/NamePermissionList.h"
#include "PermissionDelegate.h"
#include "Templates/SubclassOf.h"
#include "UObject/Object.h"

#include "AssetPermissions.generated.h"

/**
 * Base class for typed asset permissions.
 * 
 * Derive from this class to wrap one or more permission lists.
 */
UCLASS()
class ASSETPERMISSIONS_API UAssetPermissions : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * @return TRUE if any permissions are set on this instance.
	 */
	bool HasFiltering() const;

protected:
	/**
	 * Derived types can use this method to access a specific allow/deny
	 * list for names with a specific list ID.
	 * 
	 * Note: The list ID is to be defined internally by the derived type.
	 */ 
	FNamePermissionList& GetNamePermissionList(FName ListId) const;

	/**
	 * Derived types can use this method to access a specific allow/deny
	 * list for paths with a specific list ID.
	 *
	 * Note: The list ID is to be defined internally by the derived type.
	 */
	FPathPermissionList& GetPathPermissionList(FName ListId) const;

	/**
	 * Derived types can use this method to access a custom permission
	 * callback with a specific delegate ID.
	 * 
	 * Note: Delegate ID is to be defined internally by the derived type.
	 */
	template<typename DelegateType>
	TPermissionDelegate<DelegateType>& GetPermissionDelegate(FName DelegateId) const
	{
		TSharedRef<IPermissionDelegate>* DelegatePtr = PermissionDelegates.Find(DelegateId);
		if (!DelegatePtr)
		{
			DelegatePtr = &PermissionDelegates.Add(DelegateId, MakeShared<TPermissionDelegate<DelegateType>>(DelegateId));
		}
		
		return *StaticCastSharedRef<TPermissionDelegate<DelegateType>>(*DelegatePtr);
	}

private:
	/** Allow/deny lists for names. Map keys are internal to derived types. */
	typedef TMap<FName, FNamePermissionList> FNamePermissionLists;
	mutable FNamePermissionLists NamePermissionLists;

	/** Allow/deny lists for paths. Map keys are internal to derived types. */
	typedef TMap<FName, FPathPermissionList> FPathPermissionLists;
	mutable FPathPermissionLists PathPermissionLists;

	/** Added permission delegates. Map keys are internal to derived types. */
	typedef TMap<FName, TSharedRef<IPermissionDelegate>> FPermissionDelegates;
	mutable FPermissionDelegates PermissionDelegates;
};

/**
 * Factory class for creating/registering a set of typed asset permissions.
 */
UCLASS()
class ASSETPERMISSIONS_API UAssetPermissionsFactory final : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Create/access asset permissions for a specific derived type. Only one
	 * instance per type will be created/registered for this factory object.
	 * 
	 * @return The typed permissions object that's registered to this factory.
	 */
	template<typename T
		UE_REQUIRES(std::is_base_of_v<UAssetPermissions, T>)>
	T* GetAssetPermissions()
	{
		return CastChecked<T>(GetTypedPermissionsObject(T::StaticClass()));
	}

	/**
	 * Resets the asset permissions factory and clears all typed objects.
	 */
	void ClearAssetPermissions();

protected:
	/** Internal helper method to register/access a specific typed instance. */
	TObjectPtr<UAssetPermissions>& GetTypedPermissionsObject(UClass* ForClass);

private:
	/** Unique type->instance asset permissions map for this factory instance. */
	UPROPERTY()
	TMap<TSubclassOf<UAssetPermissions>, TObjectPtr<UAssetPermissions>> AssetPermissionsObjects;
};
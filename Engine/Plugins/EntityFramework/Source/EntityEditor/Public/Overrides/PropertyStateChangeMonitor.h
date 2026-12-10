// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTable.h"
#include "Templates/SharedPointerFwd.h"
#include "DataStorage/CommonTypes.h"
#include "UObject/WeakObjectPtrTemplatesFwd.h"
#include "Templates/FunctionFwd.h"
#include "UObject/OverridableManager.h"

#include "PropertyStateChangeMonitor.generated.h"

class FEditPropertyChain;
class UObject;

/**
 * Change ID of the computed state for a watch
 */
USTRUCT()
struct FPropertyState_ChangeId : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 ChangeId = 0;
};
UENUM()
enum class EPropertyVerseState : uint8
{
	None = 0,     /* This property's class is not a verse type*/
	Verse,        /* This property's class is a verse type (Note: verse types are non_concrete by default) */
	VerseConcrete /* This property's class is a concrete verse type */
};

/**
 * The computed state of a watched property
 */
USTRUCT()
struct FPropertyState_PropertyState : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	// Override state of the property
	UPROPERTY()
	EOverriddenState State = EOverriddenState::NoOverrides;
	//
	UPROPERTY()
	bool bStateDetermined = false;
	// Override is enabled on the object holding the property
	UPROPERTY()
	bool bOverrideEnabled = false;
	// Property has been inherited from parent
	UPROPERTY()
	bool bInherited = false;
	// Property has a value that can be reset to a sane default
	UPROPERTY()
	bool bHasDefaultableValue = false;
	// Property has its value set
	UPROPERTY()
	bool bHasValueSet = false;
	// Property class is a verse type
	UPROPERTY()
	EPropertyVerseState VerseState = EPropertyVerseState::None;
	// Property has a value that is a placeholder object
	UPROPERTY()
	bool bIsPlaceholder = false;
	// Property needs a value, but nothing of its type can be created in the editor: the type, unless it's a component (which is
	// referenced rather than created). Null otherwise.
	UPROPERTY()
	TObjectPtr<const UClass> UncreatableType;
	// With UncreatableType, the type's field that keeps it from being created (e.g. a field with no default that can't be edited), if any
	UPROPERTY()
	FName UncreatableTypeBlockingProperty;
	// Property holds an object it owns that has a field with no default which can't be edited and hasn't been set, so the value can't be
	// completed in the editor: that field. None otherwise.
	UPROPERTY()
	FName IncompleteValueProperty;
};

bool operator==(const FPropertyState_PropertyState& Lhs, const FPropertyState_PropertyState& Rhs);
bool operator!=(const FPropertyState_PropertyState& Lhs, const FPropertyState_PropertyState& Rhs);

/**
 * Computed state for a watched object
 */
USTRUCT()
struct FPropertyState_ObjectState : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	// Override state of the object
	UPROPERTY()
	EOverriddenState OverriddenState = EOverriddenState::NoOverrides;
	UPROPERTY()
	bool bNeedsIDOFixup = false;
	// The object itself, or one of its subobject references, is a placeholder object
	UPROPERTY()
	bool bHasPlaceholder = false;
};

bool operator==(const FPropertyState_ObjectState& Lhs, const FPropertyState_ObjectState& Rhs);
bool operator!=(const FPropertyState_ObjectState& Lhs, const FPropertyState_ObjectState& Rhs);

class FPropertyStateChangeMonitor
{
private:
	class Implementation;
	class FWatchDeregister;
public:
	enum class EWatchType
	{
		Invalid,
		Property,
		Object
	};
	
	// A token the the registered watch in the monitor
	// RAII semantics - destruction of the token will unregister the watch
	class FWatchToken
	{
	public:
		FWatchToken() = default;
		~FWatchToken();
		FWatchToken(const FWatchToken&) = delete;
		FWatchToken& operator=(const FWatchToken&) = delete;
		FWatchToken(FWatchToken&&) noexcept;
		FWatchToken& operator=(FWatchToken&&) noexcept;
		UE::Editor::DataStorage::RowHandle GetRow() const;
		EWatchType GetWatchType() const;
		bool IsValid() const;

	private:
		friend class Implementation;
		int32 DataSourceIndex = INDEX_NONE;
		EWatchType WatchType = EWatchType::Invalid;
		UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle;
		TWeakPtr<FWatchDeregister> WatchDeregister;
	};

	FPropertyStateChangeMonitor();
	~FPropertyStateChangeMonitor();

	void Initialize();
	void Uninitialize();

	/**
	 * Register a property to be watched for a specific object for
	 * changes to its metastate (ie. how it is overridden, if it can be restored to a known default)
	 * State can be retrieved via the TEDS row returned from FWatchToken::GetRow() in the column
	 * FPropertyState_PropertyState
	 * Any state changes will increment the FPropertyState_ChangeID column on the same row
	 *
	 * The token will unregister this watch when it is destroyed
	 */
	FWatchToken RegisterPropertyWatch(
		TNotNull<UObject*> Object,
		const TSharedRef<FPropertyPath>& PropertyPath);

	/**
	 * Register a property to be watched for a specific object for
	 * changes to its metastate (ie. how it is overridden, if it can be restored to a known default)
	 * State can be retrieved via the TEDS row returned from FWatchToken::GetRow() in the column
	 * FPropertyState_ObjectState
	 * Any state changes will increment the FPropertyState_ChangeID column on the same row
	 *
	 * The token will unregister this watch when it is destroyed
	 */
	FWatchToken RegisterObjectWatch(
		TNotNull<UObject*> Object);
private:
	FPropertyStateChangeMonitor(const FPropertyStateChangeMonitor&) = delete;
	FPropertyStateChangeMonitor(FPropertyStateChangeMonitor&&) = delete;
	FPropertyStateChangeMonitor& operator=(const FPropertyStateChangeMonitor&) = delete;
	FPropertyStateChangeMonitor& operator=(FPropertyStateChangeMonitor&&) = delete;

	Implementation* Impl;
};

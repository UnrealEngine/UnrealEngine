// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PropertyBindingTypes.h"
#include "UObject/Interface.h"
#include "UObject/WeakInterfacePtr.h"
#include "PropertyBindingBindingCollection.generated.h"

struct FPropertyBindingBinding;
struct FPropertyBindingDataView;
struct FPropertyBindingPath;
class IPropertyBindingBindingCollectionOwner;

/**
 * Base structure to inherit from to facilitate operations on property bindings.
 * @see FPropertyBindingExtension, IPropertyBindingBindingCollectionOwner
 */
USTRUCT()
struct FPropertyBindingBindingCollection
{
	GENERATED_BODY()

	virtual ~FPropertyBindingBindingCollection() = default;

#if WITH_EDITOR
	/** Result returned from a visitor functor indicating to continue or to quit early */
	enum class EVisitResult : uint8
	{
		/** Stop iterating through bindings and early exit */
		Break,
		/**  Continue to iterate through all bindings */
		Continue
	};

	/** Enum describing what is required for a binding path to be considered a match for a binding */
	enum class ESearchMode : uint8
	{
		/** Binding with exact matching path */
		Exact,
		/** Binding with path that matches but the binding path can be longer */
		Includes,
	};

	/** Sets associated bindings owner, used to validate added property paths. */
	void SetBindingsOwner(TScriptInterface<IPropertyBindingBindingCollectionOwner> InBindingsOwner)
	{
		BindingsOwner = InBindingsOwner;
		OnBindingsOwnerSet(BindingsOwner);
	}

	/** Can be overridden by derived classed to track newly assigned bindings owner interface. */
	virtual void OnBindingsOwnerSet(TScriptInterface<IPropertyBindingBindingCollectionOwner> InBindingsOwner)
	{
	}

	/** Get the associated bindings owner. */
	IPropertyBindingBindingCollectionOwner* GetBindingsOwner() const
	{
		return BindingsOwner.GetInterface();
	}

	/**
	 * Adds binding between source and destination paths. Removes any bindings to InTargetPath before adding the new one.
	 * @param InSourcePath Binding source property path.
	 * @param InTargetPath Binding target property path.
	 */
	PROPERTYBINDINGUTILS_API void AddBinding(const FPropertyBindingPath& InSourcePath, const FPropertyBindingPath& InTargetPath);
	
	/**
	 * Adds binding.
	 * @param InBinding Binding to be added.
	*/
	PROPERTYBINDINGUTILS_API void AddBinding(const FPropertyBindingBinding& InBinding);

	/**
	 * Removes all bindings to target path.
	 * @param InTargetPath Target property path.
	 * @param InSearchMode Requirement for InTargetPath to be considered a match for a binding
	 */ 
	PROPERTYBINDINGUTILS_API void RemoveBindings(const FPropertyBindingPath& InTargetPath, ESearchMode InSearchMode = ESearchMode::Exact);
	
	/**
	 * Has any binding to the target path.
	 * @return True of the target path has any bindings.
	 */
	PROPERTYBINDINGUTILS_API bool HasBinding(const FPropertyBindingPath& InTargetPath, ESearchMode InSearchMode = ESearchMode::Exact) const;

	/**
	 * @return binding to the target path.
	 */
	PROPERTYBINDINGUTILS_API const FPropertyBindingBinding* FindBinding(const FPropertyBindingPath& InTargetPath, ESearchMode InSearchMode = ESearchMode::Exact) const;

	/**
	 * Copies property bindings from an existing struct to another.
	 * Overrides a binding to a specific property if it already exists in InToStructID.
	 * @param InFromStructID ID of the struct to copy from.
	 * @param InToStructID ID of the struct to copy to.
	 */
	PROPERTYBINDINGUTILS_API void CopyBindings(const FGuid InFromStructID, const FGuid InToStructID);
	
	/**
	 * @return Source path for given target path, or null if binding does not exist.
	 */
	PROPERTYBINDINGUTILS_API const FPropertyBindingPath* GetBindingSource(const FPropertyBindingPath& InTargetPath) const;
	
	/**
	 * Returns all pointers to bindings for a specified structs based in struct ID.
	 * @param InStructID ID of the struct to find bindings for.
	 * @param OutBindings Bindings for specified struct.
	 */
	PROPERTYBINDINGUTILS_API void GetBindingsFor(const FGuid InStructID, TArray<const FPropertyBindingBinding*>& OutBindings) const;
	
	/**
	 * Removes bindings which do not point to valid structs IDs.
	 * @param InValidStructs Set of struct IDs that are currently valid.
	 */
	PROPERTYBINDINGUTILS_API void RemoveInvalidBindings(const TMap<FGuid, const FPropertyBindingDataView>& InValidStructs);

	/** @return true if any of the bindings references any of the Structs. */
	PROPERTYBINDINGUTILS_API bool ContainsAnyStruct(const TSet<const UStruct*>& InStructs) const;

	/** @return The amount of registered bindings. */
	PROPERTYBINDINGUTILS_API virtual int32 GetNumBindings() const PURE_VIRTUAL(FPropertyUtilsBindings::GetNumBindings, return INDEX_NONE; );

	/**
	 * Iterates through all bindings and calls the provided function on each non-mutable binding.
	 * @param InFunction Function to call on each binding.
	 * @note To be able to modify the binding, use ForEachMutableBinding
	 * @note To be able to break iteration, use VisitBindings or VisitMutableBindings
	 * @see ForEachMutableBinding, VisitBindings, VisitMutableBindings
	 */
	PROPERTYBINDINGUTILS_API virtual void ForEachBinding(TFunctionRef<void(const FPropertyBindingBinding& Binding)> InFunction) const PURE_VIRTUAL(FPropertyUtilsBindings::ForEachBinding, );

	/**
	 * Iterates through all bindings and calls the provided function on each mutable binding.
	 * @param InFunction Function to call on each binding.
	 * @note For read access only, consider using ForEachBinding
	 * @note To be able to break iteration, use VisitBindings or VisitMutableBindings
	 * @see ForEachBinding, VisitBindings, VisitMutableBindings
	 */
	PROPERTYBINDINGUTILS_API virtual void ForEachMutableBinding(TFunctionRef<void(FPropertyBindingBinding& Binding)> InFunction) PURE_VIRTUAL(FPropertyUtilsBindings::ForEachMutableBinding, );

	/**
	 * Iterates through all bindings and calls the provided function on each non-mutable binding.
	 * That function must return whether the iteration should stop or not (i.e., EVisitResult::Break / Continue).
	 * @param InFunction Function to call on each binding and that indicates whether the visit should stop.
	 * @note To be able to modify the binding use VisitMutableBindings
	 * @note If breaking the iteration is not required, consider using ForEachBinding or ForEachMutableBinding
	 * @see VisitMutableBindings, ForEachBinding, ForEachMutableBinding
	 */
	PROPERTYBINDINGUTILS_API virtual void VisitBindings(TFunctionRef<EVisitResult(const FPropertyBindingBinding& Binding)> InFunction) const PURE_VIRTUAL(FPropertyUtilsBindings::VisitBindings, );

	/**
	 * Iterates through all bindings and calls the provided function on each mutable binding.
	 * That function must return whether the iteration should stop or not (i.e., EVisitResult::Break / Continue).
	 * @param InFunction Function to call on each binding and that indicates whether the visit should stop.
	 * @note For read access only, consider using VisitBindings
	 * @note If breaking the iteration is not required, consider using ForEachBinding or ForEachMutableBinding
	 * @see VisitBindings, ForEachBinding, ForEachMutableBinding
	 */
	PROPERTYBINDINGUTILS_API virtual void VisitMutableBindings(TFunctionRef<EVisitResult(FPropertyBindingBinding& Binding)> InFunction) PURE_VIRTUAL(FPropertyUtilsBindings::VisitMutableBindings, );

protected:

	virtual FPropertyBindingBinding* AddBindingInternal(const FPropertyBindingPath& InSourcePath, const FPropertyBindingPath& InTargetPath) PURE_VIRTUAL(FPropertyUtilsBindings::AddBindingInternal, return nullptr; );
	virtual void AddBindingInternal(const FPropertyBindingBinding& InBinding) PURE_VIRTUAL(FPropertyUtilsBindings::AddBindingInternal, );
	virtual void RemoveBindingsInternal(TFunctionRef<bool(const FPropertyBindingBinding&)> InPredicate) PURE_VIRTUAL(FPropertyUtilsBindings::RemoveBindingsInternal, );
	virtual bool HasBindingInternal(TFunctionRef<bool(const FPropertyBindingBinding&)> InPredicate) const PURE_VIRTUAL(FPropertyUtilsBindings::HasBindingInternal, return false; );
	virtual const FPropertyBindingBinding* FindBindingInternal(TFunctionRef<bool(const FPropertyBindingBinding&)> InPredicate) const PURE_VIRTUAL(FPropertyUtilsBindings::FindBindingInternal, return nullptr; );
#endif // WITH_EDITOR

protected:
	UPROPERTY(Transient)
	TScriptInterface<IPropertyBindingBindingCollectionOwner> BindingsOwner = nullptr;
};

template<>
struct TStructOpsTypeTraits<FPropertyBindingBindingCollection> : public TStructOpsTypeTraitsBase2<FPropertyBindingBindingCollection>
{
	enum
	{
		WithPureVirtual = true,
	};
};

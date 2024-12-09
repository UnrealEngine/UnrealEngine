// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"
#include "PropertyBindingBindingCollectionOwner.generated.h"

namespace UE::PropertyBinding
{
struct FPropertyCreationDescriptor;
}
struct FPropertyBindingPath;
struct FPropertyBindingBindingCollection;
struct FPropertyBindingBindableStructDescriptor;
struct FPropertyBindingDataView;
template<typename BaseStructT> struct TInstancedStruct;


UINTERFACE(MinimalAPI)
class UPropertyBindingBindingCollectionOwner : public UInterface
{
	GENERATED_BODY()
};

/**
 * Interface that asset or their associated Editor-only data could inherit from to facilitate
 * operations on property bindings.
 * @see FPropertyBindingExtension
 */
class IPropertyBindingBindingCollectionOwner
{
	GENERATED_BODY()

#if WITH_EDITOR
public:
	
	/**
	 * Returns structs within the owner that are visible for target struct.
	 * @param InTargetStructID Target struct ID
	 * @param OutStructDescs Result descriptors of the visible structs.
	 */
	PROPERTYBINDINGUTILS_API virtual void GetBindableStructs(const FGuid InTargetStructID, TArray<TInstancedStruct<FPropertyBindingBindableStructDescriptor>>& OutStructDescs) const = 0;

	/**
	 * Returns struct descriptor based on struct ID.
	 * @param InStructID Target struct ID
	 * @param OutStructDesc Result descriptor.
	 * @return True if struct found.
	 */
	PROPERTYBINDINGUTILS_API virtual bool GetBindableStructByID(const FGuid InStructID, TInstancedStruct<FPropertyBindingBindableStructDescriptor>& OutStructDesc) const = 0;
		
	/**
	 * Returns data view based on struct ID.
	 * @param InStructID Target struct ID
	 * @param OutDataView Result data view.
	 * @return True if struct found.
	 */
	PROPERTYBINDINGUTILS_API virtual bool GetBindingDataViewByID(const FGuid InStructID, FPropertyBindingDataView& OutDataView) const = 0;

	/** @return Pointer to editor property bindings. */
	PROPERTYBINDINGUTILS_API virtual FPropertyBindingBindingCollection* GetEditorPropertyBindings() = 0;

	/** @return Pointer to const editor property bindings. */
	PROPERTYBINDINGUTILS_API virtual const FPropertyBindingBindingCollection* GetEditorPropertyBindings() const = 0;
	
	/**
	 * Can be overridden to determine whether the struct matching the given struct id is capable of adding new properties.
	 * @param InStructID Target struct ID
	 * @return Whether the struct supports adding new properties
	 */
	PROPERTYBINDINGUTILS_API virtual bool CanCreateParameter(const FGuid InStructID) const
	{
		return true;
	}

	/**
	 * Creates the given properties in the property bag of the struct matching the given struct ID
	 * @param InStructID Target struct ID
	 * @param InOutCreationDescs the descriptions of the properties to create. This is modified to update the property names that actually got created
	 */
	PROPERTYBINDINGUTILS_API virtual void CreateParametersForStruct(const FGuid InStructID, TArrayView<UE::PropertyBinding::FPropertyCreationDescriptor> InOutCreationDescs) = 0;

	/** Can be overridden to provide a fallback structure ID to build the property path if no bindable structs are found when traversing a PropertyHandle hierarchy. */
	PROPERTYBINDINGUTILS_API virtual FGuid GetFallbackStructID() const
	{
		// No fallback by default
		return {};
	}

	/** Can be overridden to provide additional bindable structs from property functions. */
	PROPERTYBINDINGUTILS_API virtual void AppendBindablePropertyFunctionStructs(TArray<TInstancedStruct<FPropertyBindingBindableStructDescriptor>>& InOutStructs) const
	{
	}

	/** Can be overridden to perform additional operations when property bindings changed. */
	PROPERTYBINDINGUTILS_API virtual void OnPropertyBindingChanged(const FPropertyBindingPath& InSourcePath, const FPropertyBindingPath& InTargetPath)
	{
	}
#endif // WITH_EDITOR
};

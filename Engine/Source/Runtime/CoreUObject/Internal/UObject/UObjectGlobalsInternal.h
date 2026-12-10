// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// UObjectGlobalsInternal.h - Global UObject functions for use by other engine modules but not by game modules.

#pragma once

#include "CoreMinimal.h"
#if !UE_WITH_CONSTINIT_UOBJECT
#include "UObject/Field.h"
#include "UObject/PropertyWithSetterAndGetter.h"
#include "UObject/UObjectGlobals.h"
#endif

/**
 * Global CoreUObject delegates for use by other engine modules
 */
struct FCoreUObjectInternalDelegates
{
	/** Called before GC verification code rename a package containing a World to try and prevent such errors blocking testing and development. */
	DECLARE_MULTICAST_DELEGATE_OneParam(FPackageRename, UPackage*);
	static COREUOBJECT_API FPackageRename& GetOnLeakedPackageRenameDelegate();
};

/**
 * Trash a `UObject`. Should be used with extreme caution. Used by systems that
 * need to force reload objects from disk and thus need to not find the original
 * object alive and well.
 * 
 * It is illegal to trash an object that is in the process of being loaded.
 */
void COREUOBJECT_API TrashObject(TNotNull<UObject* const> Object);

/**
 * Whether a garbage collection has asked for its lock and is still waiting for the threads that hold the garbage collection guard to release it.
 * Code that takes the guard repeatedly on other threads can use this to stop starting new guarded work so the collection is not held off.
 * Safe to call from any thread. The answer can be out of date by the time the caller acts on it.
 */
COREUOBJECT_API bool IsGarbageCollectionWaiting();

#if !UE_WITH_CONSTINIT_UOBJECT
namespace UECodeGen_Private
{
// There are some property types which are a bit troublesome and can't be added to the normal creation function.
// Thus we need the ability to register the creation function when the module containing the property type is loaded.
// ReadMore will have an initial value of 0.
using PropertyCreator = FProperty * (*) (FFieldVariant Outer, const FPropertyParamsBase& PropBase, uint32& ReadMore);
COREUOBJECT_API void RegisterPropertyCreator(EPropertyGenFlags Flags, PropertyCreator Creator);
COREUOBJECT_API void UnregisterPropertyCreator(EPropertyGenFlags Flags);

struct PropertyCreatorRegisteree
{
	PropertyCreatorRegisteree() = delete;
	PropertyCreatorRegisteree(const PropertyCreatorRegisteree&) = delete;
	PropertyCreatorRegisteree& operator=(const PropertyCreatorRegisteree&) = delete;
	PropertyCreatorRegisteree(PropertyCreatorRegisteree&&) = delete;
	PropertyCreatorRegisteree& operator=(PropertyCreatorRegisteree&&) = delete;

	PropertyCreatorRegisteree(EPropertyGenFlags InFlags, PropertyCreator InCreator)
		: Flags(InFlags)
	{
		check((InFlags & PropertyTypeMask) == InFlags);
		RegisterPropertyCreator(InFlags, InCreator);
	}

	~PropertyCreatorRegisteree()
	{
		UnregisterPropertyCreator(Flags);
	}

	EPropertyGenFlags Flags;
};

template <typename PropertyType, typename PropertyParamsType>
PropertyType* NewFProperty(FFieldVariant Outer, const FPropertyParamsBase& PropBase)
{
	const PropertyParamsType& Prop = (const PropertyParamsType&)PropBase;
	PropertyType* NewProp = nullptr;

	if (Prop.SetterFunc || Prop.GetterFunc)
	{
		NewProp = new TPropertyWithSetterAndGetter<PropertyType>(Outer, Prop);
	}
	else
	{
		NewProp = new PropertyType(Outer, Prop);
	}

#if WITH_METADATA
	if (Prop.NumMetaData)
	{
		for (const FMetaDataPairParam* MetaDataData = Prop.MetaDataArray, *MetaDataEnd = MetaDataData + Prop.NumMetaData; MetaDataData != MetaDataEnd; ++MetaDataData)
		{
			NewProp->SetMetaData(UTF8_TO_TCHAR(MetaDataData->NameUTF8), UTF8_TO_TCHAR(MetaDataData->ValueUTF8));
		}
	}
#endif
	return NewProp;
}
} // namespace UECodeGen_Private
#endif // !UE_WITH_CONSTINIT_UOBJECT


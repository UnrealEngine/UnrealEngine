// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// This file is also compiled into programs that do not link Engine. It may include only Core
// and CoreUObject.

#include "EdGraph/Serialization/EdGraphPinType.h"

#include "UObject/BlueprintsObjectVersion.h"
#include "UObject/FrameworkObjectVersion.h"
#include "UObject/ObjectVersion.h"
#include "UObject/ReleaseObjectVersion.h"
#include "UObject/UE5ReleaseStreamObjectVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EdGraphPinType)

/////////////////////////////////////////////////////
// FEdGraphTerminalType

FEdGraphTerminalType FEdGraphTerminalType::FromPinType(const FEdGraphPinType& PinType)
{
	FEdGraphTerminalType TerminalType;
	TerminalType.TerminalCategory = PinType.PinCategory;
	TerminalType.TerminalSubCategory = PinType.PinSubCategory;
	TerminalType.TerminalSubCategoryObject = PinType.PinSubCategoryObject;
	TerminalType.bTerminalIsConst = PinType.bIsConst;
	TerminalType.bTerminalIsWeakPointer = PinType.bIsWeakPointer;
	TerminalType.bTerminalIsUObjectWrapper = PinType.bIsUObjectWrapper;
	return TerminalType;
}

FArchive& operator<<(FArchive& Ar, FEdGraphTerminalType& T)
{
	Ar.UsingCustomVersion(FFrameworkObjectVersion::GUID);
	Ar.UsingCustomVersion(FReleaseObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5ReleaseStreamObjectVersion::GUID);

	if (Ar.CustomVer(FFrameworkObjectVersion::GUID) >= FFrameworkObjectVersion::PinsStoreFName)
	{
		Ar << T.TerminalCategory;
		Ar << T.TerminalSubCategory;
	}
	else
	{
		FString TerminalCategoryStr;
		Ar << TerminalCategoryStr;

		if (Ar.UEVer() < VER_UE4_ADDED_SOFT_OBJECT_PATH)
		{
			// Handle asset->soft object rename, this is here instead of BP code because this structure is embedded
			if (TerminalCategoryStr == TEXT("asset"))
			{
				TerminalCategoryStr = TEXT("softobject");
			}
			else if (TerminalCategoryStr == TEXT("assetclass"))
			{
				TerminalCategoryStr = TEXT("softclass");
			}
		}

		T.TerminalCategory = *TerminalCategoryStr;

		FString TerminalSubCategoryStr;
		Ar << TerminalSubCategoryStr;
		T.TerminalSubCategory = *TerminalSubCategoryStr;
	}

	// See: FArchive& operator<<( FArchive& Ar, FWeakObjectPtr& WeakObjectPtr )
	// The PinSubCategoryObject should be serialized into the package.
	if (!Ar.IsObjectReferenceCollector() || Ar.IsModifyingWeakAndStrongReferences() || Ar.IsPersistent())
	{
		UObject* Object = T.TerminalSubCategoryObject.Get(true);
		Ar << Object;
		if (Ar.IsLoading() || Ar.IsModifyingWeakAndStrongReferences())
		{
			T.TerminalSubCategoryObject = Object;
		}
	}

	Ar << T.bTerminalIsConst;
	Ar << T.bTerminalIsWeakPointer;

	if (Ar.CustomVer(FReleaseObjectVersion::GUID) >= FReleaseObjectVersion::PinTypeIncludesUObjectWrapperFlag)
	{
		Ar << T.bTerminalIsUObjectWrapper;
	}

	if (Ar.IsLoading())
	{
		bool bFixupPinCategories =
			(Ar.CustomVer(FUE5ReleaseStreamObjectVersion::GUID) < FUE5ReleaseStreamObjectVersion::BlueprintPinsUseRealNumbers) &&
			((T.TerminalCategory == TEXT("double")) || (T.TerminalCategory == TEXT("float")));

		if (bFixupPinCategories)
		{
			T.TerminalCategory = TEXT("real");
			T.TerminalSubCategory = TEXT("double");
		}
	}

	return Ar;
}

/////////////////////////////////////////////////////
// FEdGraphPinType

void FEdGraphPinType::PostSerialize(const FArchive& Ar)
{
	if (Ar.UEVer() < VER_UE4_EDGRAPHPINTYPE_SERIALIZATION)
	{
		if (bIsArray_DEPRECATED)
		{
			ContainerType = EPinContainerType::Array;
		}
	}
}

bool FEdGraphPinType::Serialize(FArchive& Ar)
{
	if (Ar.UEVer() < VER_UE4_EDGRAPHPINTYPE_SERIALIZATION)
	{
		return false;
	}

	Ar.UsingCustomVersion(FFrameworkObjectVersion::GUID);
	Ar.UsingCustomVersion(FReleaseObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5ReleaseStreamObjectVersion::GUID);

	if (Ar.CustomVer(FFrameworkObjectVersion::GUID) >= FFrameworkObjectVersion::PinsStoreFName)
	{
		Ar << PinCategory;
		Ar << PinSubCategory;
	}
	else
	{
		FString PinCategoryStr;
		Ar << PinCategoryStr;
		PinCategory = *PinCategoryStr;

		FString PinSubCategoryStr;
		Ar << PinSubCategoryStr;
		PinSubCategory = *PinSubCategoryStr;
	}

	if (Ar.UEVer() < VER_UE4_ADDED_SOFT_OBJECT_PATH)
	{
		// Fixup has to be here instead of in BP code because this is embedded in other structures
		if (PinCategory == TEXT("asset"))
		{
			PinCategory = TEXT("softobject");
		}
		else if (PinCategory == TEXT("assetclass"))
		{
			PinCategory = TEXT("softclass");
		}
	}

	// See: FArchive& operator<<( FArchive& Ar, FWeakObjectPtr& WeakObjectPtr )
	// The PinSubCategoryObject should be serialized into the package.
	if(!Ar.IsObjectReferenceCollector() || Ar.IsModifyingWeakAndStrongReferences() || Ar.IsPersistent())
	{
		UObject* Object = PinSubCategoryObject.Get(true);
		Ar << Object;
		if(Ar.IsLoading() || Ar.IsModifyingWeakAndStrongReferences())
		{
			PinSubCategoryObject = Object;
		}
	}

	if (Ar.CustomVer(FFrameworkObjectVersion::GUID) >= FFrameworkObjectVersion::EdGraphPinContainerType)
	{
		Ar << ContainerType;
		if (IsMap())
		{
			Ar << PinValueType;
		}
	}
	else
	{
		bool bIsMap = false;
		bool bIsSet = false;
		bool bIsArray = false;

		Ar.UsingCustomVersion(FBlueprintsObjectVersion::GUID);
		if (Ar.CustomVer(FBlueprintsObjectVersion::GUID) >= FBlueprintsObjectVersion::AdvancedContainerSupport)
		{
			Ar << bIsMap;
			if (bIsMap)
			{
				Ar << PinValueType;
			}
			Ar << bIsSet;
		}

		Ar << bIsArray;

		if (Ar.IsLoading())
		{
			ContainerType = ToPinContainerType(bIsArray, bIsSet, bIsMap);
		}
	}

	bool bIsReferenceBool = bIsReference;
	bool bIsWeakPointerBool = bIsWeakPointer;

	Ar << bIsReferenceBool;
	Ar << bIsWeakPointerBool;

	if (Ar.UEVer() >= VER_UE4_MEMBERREFERENCE_IN_PINTYPE)
	{
		Ar << PinSubCategoryMemberReference;
	}
	else if (Ar.IsLoading() && Ar.IsPersistent())
	{
		if ((PinCategory == TEXT("delegate")) || (PinCategory == TEXT("mcdelegate")))
		{
			if (const UFunction* Signature = Cast<const UFunction>(PinSubCategoryObject.Get()))
			{
				PinSubCategoryMemberReference.MemberName = Signature->GetFName();
				PinSubCategoryMemberReference.MemberParent = Signature->GetOwnerClass();
				PinSubCategoryObject = NULL;
			}
		}
	}

	bool bIsConstBool = bIsConst;

	if (Ar.UEVer() >= VER_UE4_SERIALIZE_PINTYPE_CONST)
	{
		Ar << bIsConstBool;
	}

	bool bIsUObjectWrapperBool = bIsUObjectWrapper;

	if (Ar.CustomVer(FReleaseObjectVersion::GUID) >= FReleaseObjectVersion::PinTypeIncludesUObjectWrapperFlag)
	{
		Ar << bIsUObjectWrapperBool;
	}

	FName OldPinCategory = PinCategory;

	if (Ar.IsLoading())
	{
		bIsReference = bIsReferenceBool;
		bIsWeakPointer = bIsWeakPointerBool;
		bIsConst = bIsConstBool;

#if WITH_EDITOR
		// Due to uninitialized memory, bIsUObjectWrapper got serialized as true incorrectly
		// for some number of pins. Set it back to false if it is not an object containing type
		if (bIsUObjectWrapperBool)
		{
			static const TArray<FName> WrappedCategories = 
			{
				TEXT("class"),
				TEXT("object"),
				TEXT("interface"),
				TEXT("softclass"),
				TEXT("softobject")
			};

			if (!WrappedCategories.Contains(PinCategory))
			{
				bIsUObjectWrapperBool = false;
			}
		}

		bool bFixupPinCategories =
			(Ar.CustomVer(FUE5ReleaseStreamObjectVersion::GUID) < FUE5ReleaseStreamObjectVersion::BlueprintPinsUseRealNumbers) &&
			((PinCategory == TEXT("double")) || (PinCategory == TEXT("float")));

		if (bFixupPinCategories)
		{
			PinCategory = TEXT("real");
			PinSubCategory = TEXT("double");
		}
#endif

		bIsUObjectWrapper = bIsUObjectWrapperBool;
	}

#if WITH_EDITOR
	bool bSerializeAsSinglePrecisionFloatBool = bSerializeAsSinglePrecisionFloat;

	if (Ar.CustomVer(FUE5ReleaseStreamObjectVersion::GUID) >= FUE5ReleaseStreamObjectVersion::SerializeFloatPinDefaultValuesAsSinglePrecision)
	{
		Ar << bSerializeAsSinglePrecisionFloatBool;
	}
	else
	{
		if (OldPinCategory == TEXT("float"))
		{
			bSerializeAsSinglePrecisionFloatBool = true;
		}
	}

	bSerializeAsSinglePrecisionFloat = bSerializeAsSinglePrecisionFloatBool;
#endif

	return true;
}

#if WITH_EDITORONLY_DATA
void FEdGraphPinType::DeclareCustomVersions(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFrameworkObjectVersion::GUID);
	Ar.UsingCustomVersion(FReleaseObjectVersion::GUID);
}
#endif

FEdGraphPinType FEdGraphPinType::GetPinTypeForTerminalType( const FEdGraphTerminalType& TerminalType )
{
	FEdGraphPinType TerminalTypeAsPin;
	TerminalTypeAsPin.PinCategory = TerminalType.TerminalCategory;
	TerminalTypeAsPin.PinSubCategory = TerminalType.TerminalSubCategory;
	TerminalTypeAsPin.PinSubCategoryObject = TerminalType.TerminalSubCategoryObject;

	return TerminalTypeAsPin;
}

FEdGraphPinType FEdGraphPinType::GetTerminalTypeForContainer( const FEdGraphPinType& ContainerType )
{
	ensure(ContainerType.IsContainer());
	
	FEdGraphPinType TerminalType = ContainerType;
	TerminalType.ContainerType = EPinContainerType::None;
	return TerminalType;
}

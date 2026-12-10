// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "LocTextHelper.h"
#include "Templates/Casts.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTypeTraits.h"
#include "UObject/Class.h"
#include "UObject/Field.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"

namespace UE::GatherText
{
	class FTextSites;
	struct FTextSite;
}

/**
 * Helper for gathering localization text from field metadata.
 * Shared between UGatherTextFromMetaDataCommandlet and UGatherTextFromAssetsCommandlet.
 *
 * Usage:
 *  1. Construct with a FLocTextHelper to receive gathered text (and optionally the Sites to record their Site in).
 *  2. Call Set* methods to configure filters and gather parameters.
 *  3. Call GatherTextFromField() for each field to process.
 */
class FGatherTextMetaDataHelper
{
public:
	explicit FGatherTextMetaDataHelper(TSharedPtr<FLocTextHelper> InGatherManifestHelper, TSharedPtr<UE::GatherText::FTextSites> InTextSites = nullptr);

	/** Whether to process fields marked as editor-only */
	void SetShouldGatherFromEditorOnlyData(bool bValue);

	/** Set the parallel arrays defining what metadata keys to look for and how to key the output */
	void SetGatherParameters(TArray<FString> InInputKeys, TArray<FString> InOutputNamespaces, TArray<FString> InOutputKeys);

	/**
	 * Resolve type name strings to field class filters.
	 * Supports wildcards (* and ?). Warns if a type is not found.
	 * @param TypeNames     Raw type name strings from config.
	 * @param bInclude      True to add to include list, false to add to exclude list.
	 * @param LogContext    Optional context string for warning messages (e.g. config key name).
	 */
	void SetFieldTypesFromStrings(const TArray<FString>& TypeNames, bool bInclude, const TCHAR* LogContext = nullptr);

	/**
	 * Resolve owner type name strings to UStruct* filters (includes derived classes for exact matches).
	 * Supports wildcards (* and ?).
	 */
	void SetFieldOwnerTypesFromStrings(const TArray<FString>& TypeNames, bool bInclude, const TCHAR* LogContext = nullptr);

	/**
	 * Resolve outer type name strings to UStruct* filters (includes derived classes for exact matches).
	 * Supports wildcards (* and ?).
	 */
	void SetFieldOuterTypesFromStrings(const TArray<FString>& TypeNames, bool bInclude, const TCHAR* LogContext = nullptr);

	/**
	 * If enabled, only gather fields that are visible to Blueprint or the details panel (for properties/functions and Blueprint-exposed classes/structs) or are referenced by something that is (for enums).
	 * Any field explicitly carrying an authored UMETA(DisplayName="...") also qualifies.
	 */
	void SetOnlyGatherUserFacingMetaData(bool bValue);

	/** Returns true if InputKeys is non-empty — i.e., metadata gathering is configured */
	bool IsConfigured() const;

	/**
	 * Gather metadata text from a UField (iterates FField children for structs, gathers enum value metadata)
	 * @param InSite The Site to record for the gathered text (eg, the header file of a native field), or null to record the Site that its source
	 *               location names (eg, the package of a Blueprint generated class). Only used when this helper has Sites.
	 */
	void GatherTextFromField(UField* Field, FName InPlatformName = NAME_None, const UE::GatherText::FTextSite* InSite = nullptr) const;

	/** Gather metadata text from an FField property within a struct (see the UField overload for InSite) */
	void GatherTextFromField(FField* Field, FName InPlatformName = NAME_None, const UE::GatherText::FTextSite* InSite = nullptr) const;

private:
	/**
	 * Filter that tests a field's class against an FFieldClass or UClass.
	 * Matches if the field's class is a child of the stored FieldClass or ObjectClass.
	 */
	struct FFieldClassFilter
	{
		explicit FFieldClassFilter(const FFieldClass* InFieldClass)
			: FieldClass(InFieldClass)
			, ObjectClass(nullptr)
		{
		}

		explicit FFieldClassFilter(const UClass* InObjectClass)
			: FieldClass(nullptr)
			, ObjectClass(InObjectClass)
		{
		}

		FString GetName() const
		{
			if (FieldClass)
			{
				return FieldClass->GetName();
			}
			if (ObjectClass)
			{
				return ObjectClass->GetName();
			}
			return FString();
		}

		bool TestClass(const FFieldClass* InFieldClass) const
		{
			return FieldClass && InFieldClass->IsChildOf(FieldClass);
		}

		bool TestClass(const UClass* InObjectClass) const
		{
			return ObjectClass && InObjectClass->IsChildOf(ObjectClass);
		}

	private:
		const FFieldClass* FieldClass;
		const UClass* ObjectClass;
	};

	template <typename FieldType>
	bool ShouldGatherFromField(const FieldType* Field, bool bIsEditorOnly) const;

	template <typename FieldType>
	void GatherTextFromFieldImpl(FieldType* Field, FName InPlatformName, const UE::GatherText::FTextSite* InSite) const;

	/** Record the Site of a gathered text: the given one, or the one that its source location names (see GatherTextFromField) */
	void RecordTextSite(const FString& InNamespace, const FManifestContext& InContext, const UE::GatherText::FTextSite* InSite) const;

	template <typename FieldType>
	void EnsureFieldDisplayNameImpl(FieldType* Field, bool bIsBool) const;

	template <typename FieldType>
	bool HasUserFacingMetaData(const FieldType* Field) const;

	template <typename FieldType>
	bool HasAuthoredDisplayName(const FieldType* Field) const;

	/** One-time walk of native /Script/ UStructs to collect enums referenced by visible properties / BP-callable function params. */
	void CollectUserFacingEnums();

	TSharedPtr<FLocTextHelper> GatherManifestHelper;
	/** The Sites that the Site of each gathered text is recorded in (see UE::GatherText::FTextSites), if any */
	TSharedPtr<UE::GatherText::FTextSites> TextSites;
	TSet<const UEnum*> UserFacingEnums;
	bool bOnlyGatherUserFacingMetaData = false;
	bool bShouldGatherFromEditorOnlyData = false;
	TArray<FString> InputKeys;
	TArray<FString> OutputNamespaces;
	TArray<FString> OutputKeys;
	TArray<FFieldClassFilter> FieldTypesToInclude;
	TArray<FFieldClassFilter> FieldTypesToExclude;
	TArray<const UStruct*> FieldOwnerTypesToInclude;
	TArray<const UStruct*> FieldOwnerTypesToExclude;
	TArray<const UStruct*> FieldOuterTypesToInclude;
	TArray<const UStruct*> FieldOuterTypesToExclude;
};

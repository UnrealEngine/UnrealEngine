// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "TypedElementTypeInfoColumns.generated.h"

class UClass;

/**
 * Column that stores type information for classes.
 */
USTRUCT(meta = (DisplayName = "Type"))
struct FTypedElementClassTypeInfoColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakObjectPtr<const UClass> TypeInfo;
};

/**
 * Column that stores type information for structs.
 */
USTRUCT(meta = (DisplayName = "ScriptStruct type info"))
struct FTypedElementScriptStructTypeInfoColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakObjectPtr<const UScriptStruct> TypeInfo;
};

/**
 * Column that stores a type display name that should override the main Class Type Info column
 * Note: Can be used to display types that aren't a UClass or UStruct (i.e. folders)
 */
USTRUCT(meta = (DisplayName = "Type Display Override"))
struct UE_EXPERIMENTAL(5.8, "This column may be removed and replaced with some other mechanism.") FTypedElementTypeInfoDisplayOverrideColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	FText TypeDisplayName;
};

/**
 * Tag to identify Verse type rows whose class is backed by a content browser asset.
 */
USTRUCT(MinimalAPI, meta = (DisplayName = "Verse Asset"))
struct FVerseAssetTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Type information for a column generated from a dynamic column template. Carries the identifier the column was
 * generated with, so a column can be recognized as dynamically generated and queried for its identifier. The template
 * is available through GetSuperStruct. This is not a column itself.
 */
UCLASS(Transient, MinimalAPI)
class UTedsDynamicColumn : public UScriptStruct
{
	GENERATED_BODY()

public:
	FName GetIdentifier() const
	{
		return Identifier;
	}

	void SetIdentifier(const FName& InIdentifier)
	{
		Identifier = InIdentifier;
	}

	/**
	 * Adopts the template's C++ struct ops. A generated column has the template's exact layout, so the template's
	 * construct, copy and destroy are the correct ones for it. Without this the base class finds no ops for a
	 * non-native struct and every operation falls back to the property chain, which silently skips members that
	 * aren't declared UPROPERTY.
	 * Assigning before calling Super also keeps the base out of its deferred-lookup branch, which is the only
	 * place STRUCT_Native gets set. Super still derives every computed flag from the adopted ops.
	 */
	virtual void PrepareCppStructOps() override
	{
		if (CppStructOps == nullptr)
		{
			if (const UScriptStruct* Template = Cast<UScriptStruct>(GetSuperStruct()))
			{
				CppStructOps = Template->GetCppStructOps();
			}
		}
		Super::PrepareCppStructOps();
	}

private:
	FName Identifier;
};

namespace UE::Editor::DataStorage::TypeInfo
{
	inline const FName TypeMappingDomain = "TypeMappingDomain";

	/** The subject type directly inherits the object type, which is its superclass or one of its implemented interfaces. */
	inline const FName TypeInheritsFromRelationName = "TypeInheritsFrom";
}

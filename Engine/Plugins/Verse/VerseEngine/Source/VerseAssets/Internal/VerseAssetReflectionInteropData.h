// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/AssetUserData.h"
#include "Assets/VersePropertyReflection.h"

#include "VerseAssetReflectionInteropData.generated.h"

// Note: Ideally we would gate these on WITH_VERSE_COMPILER but that's not possible at the moment, we could potentially add it to UHT in the future

#define UE_API VERSEASSETS_API

UCLASS(MinimalAPI, Optional)
class UVerseAssetReflectionInteropData : public UAssetUserData
{
	GENERATED_BODY()

public:
#if WITH_VERSE_COMPILER
	using FAssetReferenceFormatter = TFunction<FString(const FTopLevelAssetPath& AssetPath, const FString& VerseTypeFullPath)>;

	virtual void GetClassInterfaces(TSet<verse::IPropertyReflection::FVerseTypeReference>& OutReferences) {}
	virtual void GetReflectionProperties(verse::IPropertyReflection::FPropertyGeneratorOutput& OutProperties, const FAssetReferenceFormatter& AssetResolver = {}) {}

	/** The Verse classes and structs that GetReflectionProperties looks up by path to name field types. */
	virtual void GetReferencedVerseTypes(TArray<FTopLevelAssetPath>& OutTypePaths) const {}
#endif
};

#undef UE_API

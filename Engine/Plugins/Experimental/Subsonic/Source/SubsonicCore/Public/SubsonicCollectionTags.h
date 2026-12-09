// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"

#include "SubsonicCollectionTags.generated.h"

#define UE_API SUBSONICCORE_API

namespace UE::Subsonic::Core
{
	namespace CollectionAssetTags
	{
#if WITH_EDITORONLY_DATA
		// Info required for building graph of inherited collections
		// and associated events without loading the entire collection
		// (and associated references).
		USTRUCT()
			struct FCollectionEventInfoAssetTag
		{
			GENERATED_BODY()

			UPROPERTY()
			TArray<FName> LocalEvents;

			UPROPERTY()
			TArray<FName> LocalParameters;

			UPROPERTY()
			TArray<FSoftObjectPath> Parents;

			// Every tag the collection's own names carry (see SubsonicDataStoreHandle.h), sorted.
			UPROPERTY()
			TArray<FName> AudioHandleTags;
		};
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
		// Asset-registry tag with event info used to determine collection inheritance.
		UE_API extern const FName TagName_EventInfo;

		// Asset-registry tag naming the event the Content Browser's preview plays, present only while it can play one, so
		// the Content Browser shows its play button without loading the collection.
		UE_API extern const FName TagName_BrowserPreviewEvent;

		// Serialize the payload to/from the asset-tag string via the struct's ExportText/ImportText, so
		// names and paths containing reserved characters round-trip.
		UE_INTERNAL UE_API void DecodeCollectionGraph(const FString& TagValue, FCollectionEventInfoAssetTag& OutPayload);
		UE_INTERNAL UE_API FString EncodeCollectionGraph(const FCollectionEventInfoAssetTag& Payload);
#endif // WITH_EDITOR
	} // namespace CollectionAssetTags
} // namespace UE::Subsonic::Core

#undef UE_API // SUBSONICCORE_API

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicCollectionTags.h"

#if WITH_EDITOR
#include "UObject/UnrealType.h"

namespace UE::Subsonic::Core
{
	namespace CollectionAssetTags
	{
		const FName TagName_EventInfo("Subsonic.CollectionGraph");
		const FName TagName_BrowserPreviewEvent("Subsonic.BrowserPreviewEvent");

		void DecodeCollectionGraph(const FString& TagValue, FCollectionEventInfoAssetTag& OutPayload)
		{
			OutPayload = { };
			if (TagValue.IsEmpty())
			{
				return;
			}

			const UScriptStruct* AssetTagStruct = FCollectionEventInfoAssetTag::StaticStruct();
			check(AssetTagStruct);
			
			AssetTagStruct->ImportText(*TagValue, &OutPayload, nullptr, PPF_None, nullptr, AssetTagStruct->GetName());
		}

		FString EncodeCollectionGraph(const FCollectionEventInfoAssetTag& Payload)
		{
			FString Result;
			FCollectionEventInfoAssetTag::StaticStruct()->ExportText(Result, &Payload, nullptr, nullptr, PPF_None, nullptr);
			return Result;
		}
	} // namespace CollectionAssetTags
} // namespace UE::Subsonic::Core
#endif // WITH_EDITOR

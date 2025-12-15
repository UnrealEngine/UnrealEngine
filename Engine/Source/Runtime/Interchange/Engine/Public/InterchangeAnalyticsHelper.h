// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnalyticsEventAttribute.h"

#define UE_API INTERCHANGEENGINE_API

namespace UE::Interchange
{
	/**
	 * If you add or remove from this enum, make sure to update the corresponding strings in FAnalyticsHelper::GetDefaultAnalyticsCategoryName
	 */
	enum class EInterchangeAnalyticsDefaultCategory : uint8
	{
		NotSpecified = 0,
		Models,
		Scenes,
		Materials,
		Textures,
		Sounds,
		Meshes,
		StaticMeshes,
		SkeletalMeshesAndAnimations,
		GeometryCaches,
		Grooms,
		InterchangeAnalyticsCategory_COUNT
	};

	struct FAnalyticsHelper
	{
	public:
		UE_API static FAnalyticsEventAttribute CreateAnalyticsIDAttribute(FGuid AnalyticsID);

		UE_API static FString GetDefaultAnalyticsCategoryName(EInterchangeAnalyticsDefaultCategory DefaultCategory);

	public:
		UE_API FAnalyticsHelper(const FGuid& InAnalyticsID);

		UE_API void AppendThreadSafe(const FString& Identifier, const TArray<FAnalyticsEventAttribute>& ToAdd);

		// Remove all the event attributes if the identifier matches.
		UE_API void ClearAnalyticsEventData(const FString& Identifier);

		//Make sure it is safe to call this directly.
		UE_API void Add(const FString& Identifier, const FAnalyticsEventAttribute& Entry);

		//It is suggest to use the AppendThreadSafe, if more than one Entry is added as it will Scope Lock for every entry.
		// (where append will Scope Lock only per append)
		UE_API void AddThreadSafe(const FString& Identifier, const FAnalyticsEventAttribute& Entry);

		UE_API void SendAnalytics();

		/** 
		 * Adds the GUID to the Attributes and sends out the data immediately. Useful when we want to send multiple events with same identifier in quick succession.
		 * For example, Interchange.Usage.Import.Pipeline Events are sent these events out when we traverse the pipeline objects recursively for subpipelines. 
		 */
		UE_API void SendAnalyticsImmediate(const FString& Identifier, TArray<FAnalyticsEventAttribute> Attributes);


		/** 
		 * Creates an Analytics Event Attribute for the current instance of the analytics helper. 
		 * Helpful to be used on external analytics events not sent by AnalyticsHelper.
		 */
		UE_API FAnalyticsEventAttribute GetAnalyticsIDAttribute() const;

	private:
		//Analytics Attributes to share with the Translators. (to be sent when Import is finished)
		TMap<FString, TArray<FAnalyticsEventAttribute>> AnalyticsAttributes;
		FCriticalSection CriticalSection;

		FGuid AnalyticsID;
	};
};

#undef UE_API
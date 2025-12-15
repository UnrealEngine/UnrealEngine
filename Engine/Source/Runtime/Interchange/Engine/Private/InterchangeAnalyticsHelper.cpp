// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeAnalyticsHelper.h"
#include "EngineAnalytics.h"

namespace UE::Interchange
{
	FString FAnalyticsHelper::GetDefaultAnalyticsCategoryName(EInterchangeAnalyticsDefaultCategory DefaultCategory)
	{	
		static const FString CategoryNames[(size_t)EInterchangeAnalyticsDefaultCategory::InterchangeAnalyticsCategory_COUNT]
		{
		#define Category(Name) TEXT("."#Name)

			TEXT(""), // Not Specified
			Category(Models),
			Category(Scenes),
			Category(Materials),
			Category(Textures),
			Category(Sounds),
			Category(Meshes),
			Category(StaticMeshes),
			Category(SkeletalMeshesAndAnimations),
			Category(GeometryCaches),
			Category(Grooms),

		#undef Category
		};

		if (DefaultCategory > EInterchangeAnalyticsDefaultCategory::NotSpecified
			&& DefaultCategory < EInterchangeAnalyticsDefaultCategory::InterchangeAnalyticsCategory_COUNT)
		{
			return CategoryNames[(size_t)DefaultCategory];
		}

		return CategoryNames[(size_t)EInterchangeAnalyticsDefaultCategory::NotSpecified];
	}

	FAnalyticsEventAttribute FAnalyticsHelper::CreateAnalyticsIDAttribute(FGuid AnalyticsID)
	{
		ensure(AnalyticsID.IsValid());
		return FAnalyticsEventAttribute(TEXT("InterchangeAnalyticsGUID"), AnalyticsID.ToString());
	}

	FAnalyticsHelper::FAnalyticsHelper(const FGuid& InAnalyticsID)
		: AnalyticsID(InAnalyticsID)
	{
	}

	void FAnalyticsHelper::AppendThreadSafe(const FString& Identifier, const TArray<FAnalyticsEventAttribute>& ToAdd)
	{
		FScopeLock ScopeLock(&CriticalSection);
		TArray<FAnalyticsEventAttribute>& Analytics = AnalyticsAttributes.FindOrAdd(Identifier);
		Analytics.Append(ToAdd);
	}

	void FAnalyticsHelper::ClearAnalyticsEventData(const FString& Identifier)
	{
		FScopeLock ScopeLock(&CriticalSection);
		AnalyticsAttributes.Remove(Identifier);
	}

	//Make sure it is safe to call this directly.
	void FAnalyticsHelper::Add(const FString& Identifier, const FAnalyticsEventAttribute& Entry)
	{
		TArray<FAnalyticsEventAttribute>& Analytics = AnalyticsAttributes.FindOrAdd(Identifier);
		Analytics.Add(Entry);
	}

	void FAnalyticsHelper::AddThreadSafe(const FString& Identifier, const FAnalyticsEventAttribute& Entry)
	{
		FScopeLock ScopeLock(&CriticalSection);
		TArray<FAnalyticsEventAttribute>& Analytics = AnalyticsAttributes.FindOrAdd(Identifier);
		Analytics.Add(Entry);
	}

	void FAnalyticsHelper::SendAnalytics()
	{
		if (FEngineAnalytics::IsAvailable())
		{
			FAnalyticsEventAttribute InterchangeAnalyticsIDAttribute(TEXT("InterchangeAnalyticsGUID"), AnalyticsID.ToString());

			for (TPair<FString, TArray<FAnalyticsEventAttribute>>& AnalyticsPerIdentifier : AnalyticsAttributes)
			{
				TArray<FAnalyticsEventAttribute> ModifiedAttributes;
				ModifiedAttributes.Reserve(AnalyticsPerIdentifier.Value.Num() + 1);
				ModifiedAttributes = MoveTemp(AnalyticsPerIdentifier.Value);
				ModifiedAttributes.Add(InterchangeAnalyticsIDAttribute);

				FEngineAnalytics::GetProvider().RecordEvent(AnalyticsPerIdentifier.Key, ModifiedAttributes);
			}

			AnalyticsAttributes.Empty();
		}
	}
	
	void FAnalyticsHelper::SendAnalyticsImmediate(const FString& Identifier, TArray<FAnalyticsEventAttribute> Attributes)
	{
		if (FEngineAnalytics::IsAvailable())
		{			
			Attributes.Add(CreateAnalyticsIDAttribute(AnalyticsID));
			FEngineAnalytics::GetProvider().RecordEvent(Identifier, Attributes);
		}
	}

	FAnalyticsEventAttribute FAnalyticsHelper::GetAnalyticsIDAttribute() const
	{
		return CreateAnalyticsIDAttribute(AnalyticsID);
	}
};
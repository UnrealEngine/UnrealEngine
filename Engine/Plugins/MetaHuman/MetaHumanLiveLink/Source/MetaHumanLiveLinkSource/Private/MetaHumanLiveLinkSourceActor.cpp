// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLiveLinkSourceActor.h"
#include "MetaHumanLiveLinkSourceTypes.h"

#include "Features/IModularFeatures.h"
#include "RenderingThread.h"

DEFINE_LOG_CATEGORY(LogMetaHumanLiveLinkSourceActor);



static ILiveLinkClient* GetLiveLinkClient()
{
	if (IModularFeatures& ModularFeatures = IModularFeatures::Get();
		ModularFeatures.IsModularFeatureAvailable(ILiveLinkClient::ModularFeatureName))
	{
		return &ModularFeatures.GetModularFeature<ILiveLinkClient>(ILiveLinkClient::ModularFeatureName);
	}

	return nullptr;
}



AMetaHumanLiveLinkSourceActor::AMetaHumanLiveLinkSourceActor()
{
}

void AMetaHumanLiveLinkSourceActor::PostInitProperties()
{
	Super::PostInitProperties();

	if (ILiveLinkClient* LiveLinkClient = GetLiveLinkClient())
	{
		LiveLinkClient->OnLiveLinkSubjectStateChanged().AddUObject(this, &AMetaHumanLiveLinkSourceActor::HandleSubjectsChanged);
	}

	HandleSubjectsChanged();
}

void AMetaHumanLiveLinkSourceActor::PostLoad()
{
	Super::PostLoad();

	HandleSubjectsChanged();
}

#if WITH_EDITOR
void AMetaHumanLiveLinkSourceActor::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);
	HandleSubjectsChanged();
}
#endif // WITH_EDITOR

void AMetaHumanLiveLinkSourceActor::HandleSubjectsChanged(FLiveLinkSubjectKey, ELiveLinkSubjectState)
{
	if (ILiveLinkClient* LiveLinkClient = GetLiveLinkClient())
	{
		if (!SubjectKey.SubjectName.IsNone())
		{
			LiveLinkClient->UnregisterSubjectFramesHandle(
				SubjectKey.SubjectName,
				OnStaticDataAddedHandler,
				OnFrameDataAddedHandler);
		}

		SubjectKey = FLiveLinkSubjectKey();

		for (const FLiveLinkSubjectKey& SubjectKeyInRole : LiveLinkClient->GetSubjectsSupportingRole(UMetaHumanLiveLinkSourceRole::StaticClass(), true, true))
		{
			if (SubjectKeyInRole.SubjectName == SubjectName)
			{
				SubjectKey = SubjectKeyInRole;
			}
		}

		if (!SubjectKey.SubjectName.IsNone())
		{
			TSubclassOf<ULiveLinkRole> CurrentRole;
			FLiveLinkStaticDataStruct CurrentStaticData;

			const bool bRegistered = LiveLinkClient->RegisterForSubjectFrames(
				SubjectKey.SubjectName,
				FOnLiveLinkSubjectStaticDataAdded::FDelegate::CreateUObject(this, &AMetaHumanLiveLinkSourceActor::HandleStaticDataAdded),
				FOnLiveLinkSubjectFrameDataAdded::FDelegate::CreateUObject(this, &AMetaHumanLiveLinkSourceActor::HandleFrameDataAdded),
				OnStaticDataAddedHandler,
				OnFrameDataAddedHandler,
				CurrentRole,
				&CurrentStaticData
			);

			if (bRegistered)
			{
				HandleStaticDataAdded(SubjectKey, CurrentRole, CurrentStaticData);
				return;
			}
			else
			{
				UE_LOG(LogMetaHumanLiveLinkSourceActor, Warning, TEXT("Failed to register Live Link client"));
			}
		}
	}
	else
	{
		SubjectKey = FLiveLinkSubjectKey();
	}
}

void AMetaHumanLiveLinkSourceActor::HandleStaticDataAdded(FLiveLinkSubjectKey InSubjectKey, TSubclassOf<ULiveLinkRole> InSubjectRole, const FLiveLinkStaticDataStruct& InStaticData)
{
	TimestampsPrintTime = FPlatformTime::Seconds();

	FScopeLock Lock(&TimestampValuesMutex);
	TimestampValues.Reset();
}

void AMetaHumanLiveLinkSourceActor::HandleFrameDataAdded(FLiveLinkSubjectKey InSubjectKey, TSubclassOf<ULiveLinkRole> InSubjectRole, const FLiveLinkFrameDataStruct& InFrameData)
{
	if (InFrameData.IsValid())
	{
		if (const FMetaHumanLiveLinkSourceFrameData* FrameDataPtr = InFrameData.Cast<FMetaHumanLiveLinkSourceFrameData>())
		{
#if WITH_EDITORONLY_DATA
			TMap<FName, double> Timestamps = FrameDataPtr->Timestamps;
			Timestamps.Add(TEXT("In Game Thread"), FDateTime::Now().GetTimeOfDay().GetTotalSeconds());

			double Now = FPlatformTime::Seconds();

			bool bPrintTimestamps = (Now - TimestampsPrintTime > 2);
			if (bPrintTimestamps)
			{
				TimestampsPrintTime = Now;
			}

			ENQUEUE_RENDER_COMMAND(MetaHumanLiveLinkSourceActorTimestamps)([Timestamps, bPrintTimestamps, &TimestampValues = this->TimestampValues, &TimestampValuesMutex = this->TimestampValuesMutex](FRHICommandListImmediate& RHICmdList) mutable
			{
				FScopeLock Lock(&TimestampValuesMutex);

				Timestamps.Add(TEXT("In Render Thread"), FDateTime::Now().GetTimeOfDay().GetTotalSeconds());
				
				for (const TPair<FName, double>& TimestampElem : Timestamps)
				{
					if (!TimestampValues.Contains(TimestampElem.Key))
					{
						TimestampValues.Add(TimestampElem.Key);
					}

					TimestampValues[TimestampElem.Key].Add(TimestampElem.Value);
				}

				if (bPrintTimestamps)
				{
					Timestamps.ValueSort(TLess<double>());
					TArray<FName> SortedKeys;
					Timestamps.GenerateKeyArray(SortedKeys);

					int32 LongestKey = 0;
					for (int32 KeyIndex = 0; KeyIndex < SortedKeys.Num(); ++KeyIndex)
					{
						if (KeyIndex == 0 || SortedKeys[KeyIndex].ToString().Len() > LongestKey)
						{
							LongestKey = SortedKeys[KeyIndex].ToString().Len();
						}
					}

					FString Message;
					Message = "Timestamp";

					int32 MessageLen = Message.Len();
					for (int32 Padding = 0; Padding < LongestKey - MessageLen; ++Padding)
					{
						Message += " ";
					}

					Message += " |  Avg";
					Message += " |  Min";
					Message += " |  Max";
					Message += " |  Del";

					UE_LOG(LogMetaHumanLiveLinkSourceActor, Display, TEXT("%s"), TEXT(" ")); // Empty line
					UE_LOG(LogMetaHumanLiveLinkSourceActor, Display, TEXT("%s"), *Message);

					Message = "";
					for (int32 Padding = 0; Padding < LongestKey; ++Padding)
					{
						Message += "-";
					}
					Message += "-+------+------+------+------";

					UE_LOG(LogMetaHumanLiveLinkSourceActor, Display, TEXT("%s"), *Message);

					double ValueAvgPrevious = 0;

					for (int32 KeyIndex = 0; KeyIndex < SortedKeys.Num(); ++KeyIndex)
					{
						const TArray<double>& Values = TimestampValues[SortedKeys[KeyIndex]];
						const TArray<double>& BaseValues = TimestampValues[SortedKeys[0]];

						check(Values.Num() == BaseValues.Num());

						double ValueMin = 0;
						double ValueMax = 0;
						double ValueAvg = 0;
						for (int32 ValueIndex = 0; ValueIndex < Values.Num(); ++ValueIndex)
						{
							const double Value = (Values[ValueIndex] - BaseValues[ValueIndex]) * 1000; // in milliseconds

							if (ValueIndex == 0 || Value < ValueMin)
							{
								ValueMin = Value;
							}

							if (ValueIndex == 0 || Value > ValueMax)
							{
								ValueMax = Value;
							}

							ValueAvg += Value;
						}

						ValueAvg /= Values.Num();

						Message = SortedKeys[KeyIndex].ToString();
						MessageLen = Message.Len();
						for (int32 Padding = 0; Padding < LongestKey - MessageLen; ++Padding)
						{
							Message += " ";
						}

						Message += FString::Printf(TEXT(" | %4.f | %4.f | %4.f | %4.f"), ValueAvg, ValueMin, ValueMax, ValueAvg - ValueAvgPrevious);

						UE_LOG(LogMetaHumanLiveLinkSourceActor, Display, TEXT("%s"), *Message);

						ValueAvgPrevious = ValueAvg;
					}

					TimestampValues.Reset();
				}
			});
#endif
		}
	}
}

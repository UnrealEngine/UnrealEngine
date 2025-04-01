// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanHeadTranslationPreProcessor.h"

#include "MetaHumanLiveLinkSourceTypes.h"



UMetaHumanHeadTranslationPreProcessor::UMetaHumanHeadTranslationPreProcessor()
{
}

#if WITH_EDITOR
void UMetaHumanHeadTranslationPreProcessor::PostEditChangeChainProperty(struct FPropertyChangedChainEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(InPropertyChangedEvent);

	const FProperty* Property = InPropertyChangedEvent.Property;

	if (!Worker.IsValid() || Property == nullptr)
	{
		return;
	}

	const FName PropertyName = *Property->GetName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bCaptureNeutralHeadTranslation))
	{
		CaptureNeutralHeadTranslation();
		bCaptureNeutralHeadTranslation = false;
	}
	else if (PropertyName == "X" || PropertyName == "Y" || PropertyName == "Z") // We get property updates to the individual components of NeutralHeadTranslation - good job there is only one vector in this class!
	{
		Worker->SetNeutralHeadTranslation(NeutralHeadTranslation);
	}
}
#endif // WITH_EDITOR

TSubclassOf<ULiveLinkRole> UMetaHumanHeadTranslationPreProcessor::GetRole() const
{
	return UMetaHumanLiveLinkSourceRole::StaticClass();
}

ULiveLinkFramePreProcessor::FWorkerSharedPtr UMetaHumanHeadTranslationPreProcessor::FetchWorker()
{
	if (!Worker.IsValid())
	{
		Worker = MakeShared<UMetaHumanHeadTranslationPreProcessor::FMetaHumanHeadTranslationPreProcessorWorker>(NeutralHeadTranslation, FOnNeutralHeadTranslationCaptured::CreateLambda([this](const FVector& InNeutralHeadTranslation)
		{
			NeutralHeadTranslation = InNeutralHeadTranslation;
		}));
	}

	return Worker;
}

void UMetaHumanHeadTranslationPreProcessor::CaptureNeutralHeadTranslation()
{
	if (OnCaptureNeutralHeadTranslation.IsBound())
	{
		OnCaptureNeutralHeadTranslation.ExecuteIfBound();
	}
	else
	{
		Worker->CaptureNeutralHeadTranslation();
	}
}



UMetaHumanHeadTranslationPreProcessor::FMetaHumanHeadTranslationPreProcessorWorker::FMetaHumanHeadTranslationPreProcessorWorker(const FVector& InNeutralHeadTranslation, const FOnNeutralHeadTranslationCaptured InOnNeutralHeadTranslationCaptured)
	: NeutralHeadTranslation(InNeutralHeadTranslation)
	, OnNeutralHeadTranslationCaptured(InOnNeutralHeadTranslationCaptured)
{
}

TSubclassOf<ULiveLinkRole> UMetaHumanHeadTranslationPreProcessor::FMetaHumanHeadTranslationPreProcessorWorker::GetRole() const
{
	return UMetaHumanLiveLinkSourceRole::StaticClass();
}

bool UMetaHumanHeadTranslationPreProcessor::FMetaHumanHeadTranslationPreProcessorWorker::PreProcessFrame(const FLiveLinkStaticDataStruct& InStaticData, FLiveLinkFrameDataStruct& InOutFrame)
{
	const FMetaHumanLiveLinkSourceStaticData* MetaHumanLiveLinkSourceStaticData = InStaticData.Cast<FMetaHumanLiveLinkSourceStaticData>();
	if (!ensureMsgf(MetaHumanLiveLinkSourceStaticData, TEXT("Unexpected static data type when applying MetaHuman head translation pre-processor")))
	{
		return false;
	}

	FMetaHumanLiveLinkSourceFrameData* MetaHumanLiveLinkSourceFrameData = InOutFrame.Cast<FMetaHumanLiveLinkSourceFrameData>();
	if (!ensureMsgf(MetaHumanLiveLinkSourceFrameData, TEXT("Unexpected frame data type when applying MetaHuman head translation pre-processor")))
	{
		return false;
	}

	const int32 HeadXIndex = MetaHumanLiveLinkSourceStaticData->PropertyNames.Find("HeadTranslationX");
	const int32 HeadYIndex = MetaHumanLiveLinkSourceStaticData->PropertyNames.Find("HeadTranslationY");
	const int32 HeadZIndex = MetaHumanLiveLinkSourceStaticData->PropertyNames.Find("HeadTranslationZ");

	if (!ensureMsgf(HeadXIndex != INDEX_NONE, TEXT("Can not find HeadTranslationX property")))
	{
		return false;
	}

	if (!ensureMsgf(HeadYIndex != INDEX_NONE, TEXT("Can not find HeadTranslationY property")))
	{
		return false;
	}

	if (!ensureMsgf(HeadZIndex != INDEX_NONE, TEXT("Can not find HeadTranslationZ property")))
	{
		return false;
	}

	TArray<float>& FrameData = MetaHumanLiveLinkSourceFrameData->PropertyValues;

	const FVector HeadTranslation = FVector(FrameData[HeadXIndex], FrameData[HeadYIndex], FrameData[HeadZIndex]);

	if (MetaHumanLiveLinkSourceFrameData->MetaData.StringMetaData.Contains("IsNeutralFrame"))
	{
		if (MetaHumanLiveLinkSourceFrameData->MetaData.StringMetaData["IsNeutralFrame"] == "true")
		{
			CaptureNeutralHeadTranslationCountdown = 10;
		}
	}

	if (CaptureNeutralHeadTranslationCountdown > 0)
	{
		CaptureNeutralHeadTranslationCountdown--;

		if (CaptureNeutralHeadTranslationCountdown == 0)
		{
			bCaptureNeutralHeadTranslation = true;
		}
	}

	if (bCaptureNeutralHeadTranslation)
	{
		NeutralHeadTranslation = HeadTranslation;

		OnNeutralHeadTranslationCaptured.ExecuteIfBound(NeutralHeadTranslation);
		bCaptureNeutralHeadTranslation = false;
	}

	if (MetaHumanLiveLinkSourceFrameData->MetaData.StringMetaData.Contains("HeadPoseMode"))
	{
		const int32 HeadPoseMode = FCString::Atoi(*MetaHumanLiveLinkSourceFrameData->MetaData.StringMetaData["HeadPoseMode"]);

		if (HeadPoseMode == 1 && CaptureNeutralHeadTranslationCountdown == 0 && !NeutralHeadTranslation.IsZero()) // Camera relative head translation, convert into body relative if translation has finished smoothing
		{
			FrameData[HeadXIndex] = HeadTranslation.X - NeutralHeadTranslation.X;
			FrameData[HeadYIndex] = HeadTranslation.Y - NeutralHeadTranslation.Y;
			FrameData[HeadZIndex] = HeadTranslation.Z - NeutralHeadTranslation.Z;
		}
		else
		{
			FrameData[HeadXIndex] = 0;
			FrameData[HeadYIndex] = 0;
			FrameData[HeadZIndex] = 0;
		}
	}

	return true;
}

void UMetaHumanHeadTranslationPreProcessor::FMetaHumanHeadTranslationPreProcessorWorker::CaptureNeutralHeadTranslation()
{
	bCaptureNeutralHeadTranslation = true;
}

void UMetaHumanHeadTranslationPreProcessor::FMetaHumanHeadTranslationPreProcessorWorker::SetNeutralHeadTranslation(const FVector& InNeutralHeadTranslation)
{
	NeutralHeadTranslation = InNeutralHeadTranslation;
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLocalLiveLinkSubject.h"
#include "MetaHumanLiveLinkSourceTypes.h"
#include "MetaHumanHeadTransform.h"

#include "GuiToRawControlsUtils.h"

#include "HAL/RunnableThread.h"
#include "Async/Async.h"

DEFINE_LOG_CATEGORY(LogMetaHumanLocalLiveLinkSubject);



FMetaHumanLocalLiveLinkSubject::FMetaHumanLocalLiveLinkSubject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings)
{
	LiveLinkClient = InLiveLinkClient;
	SourceGuid = InSourceGuid;
	SubjectName = InSubjectName;
	Settings = InSettings;
}

FMetaHumanLocalLiveLinkSubject::~FMetaHumanLocalLiveLinkSubject()
{
	Stop();

	if (Thread.IsValid())
	{
		Thread->WaitForCompletion();
	}
}

void FMetaHumanLocalLiveLinkSubject::Start()
{
	Thread.Reset(FRunnableThread::Create(this, TEXT("FMetaHumanLocalLiveLinkSourceProcessing"), 0, TPri_BelowNormal));
}

uint32 FMetaHumanLocalLiveLinkSubject::Run()
{
	UE_LOG(LogMetaHumanLocalLiveLinkSubject, Display, TEXT("Started"));

	UE::MetaHuman::Pipeline::FFrameComplete OnFrameComplete;
	OnFrameComplete.AddRaw(this, &FMetaHumanLocalLiveLinkSubject::FrameComplete);

	UE::MetaHuman::Pipeline::FProcessComplete OnProcessComplete;
	OnProcessComplete.AddRaw(this, &FMetaHumanLocalLiveLinkSubject::ProcessComplete);

	UE::MetaHuman::Pipeline::FPipelineRunParameters PipelineRunParameters;
	PipelineRunParameters.SetMode(UE::MetaHuman::Pipeline::EPipelineMode::PushSyncNodes);
	PipelineRunParameters.SetOnFrameComplete(OnFrameComplete);
	PipelineRunParameters.SetOnProcessComplete(OnProcessComplete);
	PipelineRunParameters.SetRestrictStartingToGameThread(false);
//	PipelineRunParameters.SetVerbosity(ELogVerbosity::VeryVerbose); // uncomment for full logging

	bIsFirstFrame = true;
	bPipelineCompleted = false;
	Pipeline.Run(PipelineRunParameters);

	UE_LOG(LogMetaHumanLocalLiveLinkSubject, Display, TEXT("Finished"));

	return 0;
}

void FMetaHumanLocalLiveLinkSubject::Stop()
{
	bStopTask = true;
	bPipelineCompleted = true;

	Pipeline.Cancel();
}

void FMetaHumanLocalLiveLinkSubject::SendLatestUpdate()
{
	if (ProcessCompletePipelineData.IsValid())
	{
		AsyncTask(ENamedThreads::GameThread, [SettingsCopy = Settings, ProcessCompletePipelineDataCopy = ProcessCompletePipelineData]() {
			if (SettingsCopy.IsValid())
			{
				SettingsCopy->UpdateDelegate.Broadcast(ProcessCompletePipelineDataCopy);
			}
		});
	}
}

void FMetaHumanLocalLiveLinkSubject::RemoveSubject()
{
	AsyncTask(ENamedThreads::GameThread, [this]() {
		if (!bStopTask)
		{
			Stop();

			LiveLinkClient->RemoveSubject_AnyThread({ SourceGuid, SubjectName });
		}
	});
}

void FMetaHumanLocalLiveLinkSubject::FrameComplete(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
{
	AsyncTask(ENamedThreads::GameThread, [SettingsCopy = Settings, InPipelineData]() {
		if (SettingsCopy.IsValid())
		{
			SettingsCopy->UpdateDelegate.Broadcast(InPipelineData);
		}
	});

	ExtractPipelineData(InPipelineData);

	if (Animation.AnimationData.IsEmpty())
	{
		return;
	}

	if (bIsFirstFrame)
	{
		bIsFirstFrame = false;
		PushStaticData();
	}

	TArray<float> RawControlValues;
	for (const TPair<FString, float>& AnimationData : Animation.AnimationData)
	{
		RawControlValues.Add(AnimationData.Value);
	}

	PushFrameData(RawControlValues, Animation.Pose, Timestamps);
}

void FMetaHumanLocalLiveLinkSubject::ProcessComplete(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
{
	bPipelineCompleted = true;

	ProcessCompletePipelineData = InPipelineData;

	AsyncTask(ENamedThreads::GameThread, [SettingsCopy = Settings, InPipelineData]() {
		if (SettingsCopy.IsValid())
		{
			SettingsCopy->UpdateDelegate.Broadcast(InPipelineData);
		}
	});
}

bool FMetaHumanLocalLiveLinkSubject::PushStaticData()
{
	FLiveLinkStaticDataStruct StaticDataStruct = FLiveLinkStaticDataStruct(FMetaHumanLiveLinkSourceStaticData::StaticStruct());
	FMetaHumanLiveLinkSourceStaticData& StaticData = *StaticDataStruct.Cast<FMetaHumanLiveLinkSourceStaticData>();

	const TMap<FString, float> RawControls = GuiToRawControlsUtils::ConvertGuiToRawControls(TMap<FString, float> {});
	for (const TPair<FString, float>& RawControl : RawControls)
	{
		StaticData.PropertyNames.Add(FName(RawControl.Key));
	}

	StaticData.PropertyNames.Add("HeadControlSwitch");
	StaticData.PropertyNames.Add("HeadRoll");
	StaticData.PropertyNames.Add("HeadPitch");
	StaticData.PropertyNames.Add("HeadYaw");
	StaticData.PropertyNames.Add("HeadTranslationX");
	StaticData.PropertyNames.Add("HeadTranslationY");
	StaticData.PropertyNames.Add("HeadTranslationZ");

	StaticData.PropertyNames.Add("MHFDSVersion");
	StaticData.PropertyNames.Add("DisableFaceOverride");

	if (!bStopTask)
	{
		LiveLinkClient->PushSubjectStaticData_AnyThread({ SourceGuid, SubjectName }, UMetaHumanLiveLinkSourceRole::StaticClass(), MoveTemp(StaticDataStruct));
	}

	UE_LOG(LogMetaHumanLocalLiveLinkSubject, Display, TEXT("New static data for subject \"%s\""), *SubjectName.ToString());

	return true;
}

bool FMetaHumanLocalLiveLinkSubject::PushFrameData(const TArray<float>& InRawControlValues, const FTransform& InTransform, const TMap<FName, double>& InTimestamps)
{
	FLiveLinkFrameDataStruct FrameDataStruct = FLiveLinkFrameDataStruct(FMetaHumanLiveLinkSourceFrameData::StaticStruct());
	FMetaHumanLiveLinkSourceFrameData& FrameData = *FrameDataStruct.Cast<FMetaHumanLiveLinkSourceFrameData>();

	FrameData.PropertyValues = InRawControlValues;

	// Make animation pose relative to the head bone
	const FTransform HeadPose = FMetaHumanHeadTransform::MeshToBone(InTransform);

	const FRotator HeadRotator = HeadPose.Rotator();
	const FVector HeadTranslation = HeadPose.GetTranslation();

	FrameData.PropertyValues.Add(1); // HeadControlSwitch
	FrameData.PropertyValues.Add(HeadRotator.Roll);
	FrameData.PropertyValues.Add(HeadRotator.Pitch);
	FrameData.PropertyValues.Add(HeadRotator.Yaw);
	FrameData.PropertyValues.Add(HeadTranslation.X);
	FrameData.PropertyValues.Add(HeadTranslation.Y);
	FrameData.PropertyValues.Add(HeadTranslation.Z);

	FrameData.PropertyValues.Add(1); // MHFDSVersion
	FrameData.PropertyValues.Add(1); // DisableFaceOverride

#if WITH_EDITOR
	FrameData.Timestamps = InTimestamps;
#endif

	FrameData.MetaData.SceneTime = SceneTime;

	if (!bStopTask)
	{
		LiveLinkClient->PushSubjectFrameData_AnyThread({ SourceGuid, SubjectName }, MoveTemp(FrameDataStruct));
	}

	UE_LOG(LogMetaHumanLocalLiveLinkSubject, Verbose, TEXT("New frame"));

	return true;
}

bool FMetaHumanLocalLiveLinkSubject::IsRunning() const 
{ 
	return !bPipelineCompleted;
}

const bool* FMetaHumanLocalLiveLinkSubject::GetIsRunningPtr() const 
{ 
	return &bPipelineCompleted;
}

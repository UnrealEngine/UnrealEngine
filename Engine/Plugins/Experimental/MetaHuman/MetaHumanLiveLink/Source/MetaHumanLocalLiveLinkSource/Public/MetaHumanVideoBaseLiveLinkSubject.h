// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanMediaSamplerLiveLinkSubject.h"
#include "MetaHumanVideoBaseLiveLinkSubjectSettings.h"



namespace UE::MetaHuman::Pipeline
{
	class FVideoSourceNode;
	class FUEImageRotateNode;
	class FHyprsenseRealtimeNode;
}

class METAHUMANLOCALLIVELINKSOURCE_API FMetaHumanVideoBaseLiveLinkSubject : public FMetaHumanMediaSamplerLiveLinkSubject
{
public:

	FMetaHumanVideoBaseLiveLinkSubject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanVideoBaseLiveLinkSubjectSettings* InSettings);

	void SetHeadPose(bool bInHeadPose);
	void SetMonitorImage(EHyprsenseRealtimeNodeDebugImage InMonitorImage);
	void SetRotation(EMetaHumanVideoRotation InRotation);

protected:

	class FVideoSample
	{
	public:
		int32 Width = 0;
		int32 Height = 0;
		TArray<uint8> Data;
		double Time = 0;
	};

	void AddVideoSample(FVideoSample&& InVideoSample);
	void SetError(const FString& InErrorMessage);

	virtual void ExtractPipelineData(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData) override;

private:

	double StartSceneTime = 0;
	double StartSampleTime = 0;

	bool bHeadPose = true;

	TSharedPtr<UE::MetaHuman::Pipeline::FVideoSourceNode> VideoSource;
	TSharedPtr<UE::MetaHuman::Pipeline::FUEImageRotateNode> Rotation;
	TSharedPtr<UE::MetaHuman::Pipeline::FHyprsenseRealtimeNode> RealtimeMonoSolver;
};
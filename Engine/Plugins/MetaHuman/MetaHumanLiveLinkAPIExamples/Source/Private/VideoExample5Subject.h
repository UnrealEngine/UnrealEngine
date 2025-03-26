// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLocalLiveLinkSubject.h"

#include "Nodes/ImageUtilNodes.h"
#include "Nodes/HyprsenseRealtimeNode.h"
#include "Nodes/HyprsenseRealtimeSmoothingNode.h"
#include "Nodes/NeutralFrameNode.h"



// FVideoExample5Subject inherits from FMetaHumanLocalLiveLinkSubject which is a class
// below FMetaHumanVideoBaseLiveLinkSubject used in previous examples. This class 
// is common to all local realtime processing, ie both video and audio cases.
// As such the subject does not benefit from the features FMetaHumanVideoBaseLiveLinkSubject
// brings such as image rotation, monitoring and smoothing.
// This class has direct access to the processing pipeline and is responsible for
// configuring the processing to be performed. This example has a simple processing pipeline
// of reading an image sequence from disk, sending the frames to the realtime video
// processing node and smoothing the results. The use case for this would be to utilize
// other nodes in the processing pipeline, such as image resize, saving out the images, 
// post-processing the animation etc.

class FVideoExample5Subject : public FMetaHumanLocalLiveLinkSubject
{
public:

	FVideoExample5Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings, const FString& InImagePathFormat);

protected:

	virtual void ExtractPipelineData(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData);

private:

	TSharedPtr<UE::MetaHuman::Pipeline::FUEImageLoadNode> ImageSource;
	TSharedPtr<UE::MetaHuman::Pipeline::FNeutralFrameNode> NeutralFrame;
	TSharedPtr<UE::MetaHuman::Pipeline::FHyprsenseRealtimeNode> RealtimeMonoSolver;
	TSharedPtr<UE::MetaHuman::Pipeline::FHyprsenseRealtimeSmoothingNode> Smoothing;
};
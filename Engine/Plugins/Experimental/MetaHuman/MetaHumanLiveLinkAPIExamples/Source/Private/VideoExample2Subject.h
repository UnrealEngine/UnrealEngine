// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanVideoBaseLiveLinkSubject.h"



// VideoExample2Subject reads a png or jpeg image sequence and sends the 
// frames to the realtime animation for processing.
// Specify the path using the format "C:/path/to/%06d.png" 

class FVideoExample2Subject : public FMetaHumanVideoBaseLiveLinkSubject
{
public:

	FVideoExample2Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanVideoBaseLiveLinkSubjectSettings* InSettings, const FString& InImageSequencePathFormat);

protected:

	virtual void MediaSamplerMain() override;

private:

	FString ImageSequencePathFormat;
};
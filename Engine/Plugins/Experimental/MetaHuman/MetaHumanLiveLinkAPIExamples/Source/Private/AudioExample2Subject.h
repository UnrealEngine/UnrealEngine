// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanAudioBaseLiveLinkSubject.h"



// AudioExample2Subject reads WAV file and sends the 
// audio to the realtime animation for processing.

class FAudioExample2Subject : public FMetaHumanAudioBaseLiveLinkSubject
{
public:

	FAudioExample2Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanAudioBaseLiveLinkSubjectSettings* InSettings, const FString& InImageSequencePathFormat);

protected:

	virtual void MediaSamplerMain() override;

private:

	FString WAVFilename;
};
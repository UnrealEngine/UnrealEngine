// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanAudioBaseLiveLinkSubject.h"



// The Live Link Subject class. This inherits from FMetaHumanAudioBaseLiveLinkSubject
// which is the base class for audio based realtime animation. (There is a 
// corresponding class for video based realtime animation).
// Subjects that are based on FMetaHumanAudioBaseLiveLinkSubject benefit from
// a details panel that allows for simple monitoring of the audio level, and provides
// feedback on the processing such as processing rate and error messages.

class FAudioExample1Subject : public FMetaHumanAudioBaseLiveLinkSubject
{
public:

	FAudioExample1Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanAudioBaseLiveLinkSubjectSettings* InSettings);

protected:

	virtual void MediaSamplerMain() override;
};
// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanVideoBaseLiveLinkSubject.h"



// The Live Link Subject class. This inherits from FMetaHumanVideoBaseLiveLinkSubject
// which is the base class for video based realtime animation. (There is a 
// corresponding class for audio based realtime animation).
// Subjects that are based on FMetaHumanVideoBaseLiveLinkSubject benefit from
// a details panel that allows for monitoring the video, applying rotation
// to the image before processing, and provides feedback on the processing
// such as confidence value, processing rate and error messages.

class FVideoExample1Subject : public FMetaHumanVideoBaseLiveLinkSubject
{
public:

	FVideoExample1Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanVideoBaseLiveLinkSubjectSettings* InSettings);

protected:

	virtual void MediaSamplerMain() override;
};
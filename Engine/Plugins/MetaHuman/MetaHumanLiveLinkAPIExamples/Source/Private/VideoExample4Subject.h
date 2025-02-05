// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanVideoBaseLiveLinkSubject.h"
#include "VideoExample4SubjectSettings.h"



// Similar to VideoExample1Subject but fill in the image using the Colour parameter

class FVideoExample4Subject : public FMetaHumanVideoBaseLiveLinkSubject
{
public:

	FVideoExample4Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UVideoExample4SubjectSettings* InSettings);

	void SetColour(const FColor& InColour);

protected:

	virtual void MediaSamplerMain() override;

private:

	FCriticalSection Mutex;
	FColor Colour;
};
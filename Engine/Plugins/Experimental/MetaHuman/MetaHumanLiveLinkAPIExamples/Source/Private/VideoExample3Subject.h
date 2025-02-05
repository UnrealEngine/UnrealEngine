// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanVideoBaseLiveLinkSubject.h"

#include "Sockets.h"



// VideoExample3Subject reads data from the supplied socket

class FVideoExample3Subject : public FMetaHumanVideoBaseLiveLinkSubject
{
public:

	FVideoExample3Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanVideoBaseLiveLinkSubjectSettings* InSettings, FSocket *InSocket);

protected:

	virtual void MediaSamplerMain() override;

private:

	FSocket* Socket = nullptr;
};
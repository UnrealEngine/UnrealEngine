// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLocalLiveLinkSource.h"

#include "Common/TcpListener.h"



// VideoExample3Source creates a server socket to accept incoming connections.
// A new subject is created for each connection.

class FVideoExample3Source : public FMetaHumanLocalLiveLinkSource
{
public:

	FVideoExample3Source();

	virtual FText GetSourceType() const override;

protected:

	virtual TSharedPtr<FMetaHumanLocalLiveLinkSubject> CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings) override;

private:

	TUniquePtr<FTcpListener> Listener;
	FSocket* ClientSocket = nullptr;

	bool OnNewConnection(FSocket* InSocket, const FIPv4Endpoint& InEndpoint);

	int32 SubjectCount = 0;
};

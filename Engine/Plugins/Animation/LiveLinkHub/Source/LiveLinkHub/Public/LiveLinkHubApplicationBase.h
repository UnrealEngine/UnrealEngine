// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"
#include "WorkflowOrientedApp/WorkflowCentricApplication.h"

class FLiveLinkHubApplicationMode;

/** Base class for the live link hub application, meant to expose a limited interface to modes that extend FLiveLinkHubApplicationMode. */
class FLiveLinkHubApplicationBase : public FWorkflowCentricApplication
{
public:
	virtual ~FLiveLinkHubApplicationBase() {}

	/** Add a LiveLinkHub application mode. */
	LIVELINKHUB_API virtual void AddLiveLinkHubApplicationMode(FName ModeName, TSharedRef<FLiveLinkHubApplicationMode> Mode) = 0;

	/** Push tab factories for the given mode. */
	LIVELINKHUB_API virtual void PushTabFactories(const class FWorkflowAllowedTabSet& FactorySetToPush, TSharedPtr<FLiveLinkHubApplicationMode> ApplicationMode) = 0;
};



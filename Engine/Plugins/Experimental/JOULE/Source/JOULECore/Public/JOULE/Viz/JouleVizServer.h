// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace JOULE
{
	struct FJouleVizCapture;
}

class IHttpRouter;
struct FHttpRouteHandleInternal;

class FJouleVizServer
{
public:
	JOULECORE_API explicit FJouleVizServer(TSharedPtr<JOULE::FJouleVizCapture> InCapture);
	JOULECORE_API ~FJouleVizServer();

	bool IsValid() const
	{
		return Router.IsValid();
	}

	int32 GetPort() const
	{
		return Port;
	}

	FString GetUrl() const
	{
		return FString::Printf(TEXT("http://127.0.0.1:%d/viewer/index.html"), Port);
	}

private:
	/** The one capture every route reads from */
	TSharedPtr<JOULE::FJouleVizCapture> Capture;

	/** The bound router, null when no port could be bound */
	TSharedPtr<IHttpRouter> Router;

	/** The bound routes; == TArray<FHttpRouteHandle> */
	TArray<TSharedPtr<const FHttpRouteHandleInternal>> Routes;

	/** The port the listener bound on */
	int32 Port = 0;

	/** The legacy single-file viewer page, snapshotted at construction */
	FString ViewerHtml;
};

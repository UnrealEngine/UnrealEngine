// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class IHttpRouter;
struct FHttpRouteHandleInternal;

namespace JOULE
{
	struct FJouleVizCapture;

	inline constexpr uint32 GVizFirstPort = 8791;
	inline constexpr int32 GVizPortTries = 64;

	class FJouleVizServer
	{
	public:
		JOULEVIZ_API explicit FJouleVizServer(TSharedPtr<FJouleVizCapture> InCapture, uint32 FirstPort = GVizFirstPort,
		                                        int32 Tries = GVizPortTries);
		JOULEVIZ_API ~FJouleVizServer();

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
		TSharedPtr<FJouleVizCapture> Capture;

		/** The bound router, null when no port could be bound */
		TSharedPtr<IHttpRouter> Router;

		/** The bound routes; == TArray<FHttpRouteHandle> */
		TArray<TSharedPtr<const FHttpRouteHandleInternal>> Routes;

		/** The port the listener bound on */
		int32 Port = 0;
	};
}

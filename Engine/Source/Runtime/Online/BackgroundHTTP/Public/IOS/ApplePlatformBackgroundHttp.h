// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#pragma once

#include "CoreMinimal.h"

#include "Interfaces/IBackgroundHttpRequest.h"
#include "Interfaces/IBackgroundHttpManager.h"
#include "Interfaces/IBackgroundHttpResponse.h"

#define UE_API BACKGROUNDHTTP_API

/**
 * Apple specific Background Http implementations
 * Intended usage is to use FPlatformBackgroundHttp
 */
class FApplePlatformBackgroundHttp
{
public:
	/**
	 * Platform initialization step
	 */
	static UE_API void Initialize();

	/**
	 * Platform shutdown step
	 */
	static UE_API void Shutdown();

	/**
	 * Creates a platform-specific Background HTTP manager.
	 * Un-implemented platforms should create a FGenericPlatformBackgroundHttpManager
	 */
	static UE_API FBackgroundHttpManagerPtr CreatePlatformBackgroundHttpManager();

	/**
	 * Creates a new Background Http request instance for the current platform
	 * that will continue to download when the application is in the background
	 *
	 * @return request object
	 */
	static UE_API FBackgroundHttpRequestPtr ConstructBackgroundRequest();

	/**
	 * Creates a new Background Http Response instance for the current platform
	 * This normally is called by the request and associated with itself.
	 *
	 * @return response object
	 */
	static UE_API FBackgroundHttpResponsePtr ConstructBackgroundResponse(int32 ResponseCode, const FString& TempFilePath);
};

//Setup Platform Implementation calls to point here at the Apple Implementation
typedef FApplePlatformBackgroundHttp FPlatformBackgroundHttp;

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GenericPlatform/GenericPlatformHttp.h"

#define UE_API HTTP_API

@class NSURLSessionTask;
@class NSURLSession;

/**
 * Platform specific Http implementations
 */
class FApplePlatformHttp : public FGenericPlatformHttp
{
public:
	/**
	 * Platform initialization step
	 */
	static UE_API void Init();

	/**
	 * Creates a platform-specific HTTP manager.
	 *
	 * @return NULL if default implementation is to be used
	 */
	static UE_API FHttpManager* CreatePlatformHttpManager();

	/**
	 * Platform shutdown step
	 */
	static UE_API void Shutdown();

	/**
	 * Creates a new Http request instance for the current platform
	 *
	 * @return request object
	 */
	static UE_API IHttpRequest* ConstructRequest();

	static UE_API bool IsBackgroundRequestFeatureEnabled();

	static UE_API TSharedPtr<class FAppleHttpRequest>& Add(NSURLSessionTask* Task, const TSharedPtr<class FAppleHttpRequest>& Request);
	static UE_API bool Find(NSURLSessionTask* Task, OUT TSharedPtr<class FAppleHttpRequest>& Request);
	static UE_API bool RemoveAndCopyValue(NSURLSessionTask* Task, OUT TSharedPtr<class FAppleHttpRequest>& Request);

private:
    /** Session used to create Apple based requests */
    static inline NSURLSession* Session = nullptr;
	static inline NSURLSession* BackgroundSession = nullptr;

	static UE_API FRWLock TaskRequestMapLock;
	static UE_API TMap<NSURLSessionTask*, TSharedPtr<class FAppleHttpRequest>> TaskRequestMap;

	static UE_API void InitWithNSUrlSession();
	static UE_API void ShutdownWithNSUrlSession();
};


typedef FApplePlatformHttp FPlatformHttp;

#undef UE_API

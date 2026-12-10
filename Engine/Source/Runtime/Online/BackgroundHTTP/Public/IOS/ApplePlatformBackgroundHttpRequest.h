// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Interfaces/IBackgroundHttpRequest.h"
#include "BackgroundHttpRequestImpl.h"

#define UE_API BACKGROUNDHTTP_API

/**
 * Contains implementation of Apple specific background http requests
 */
class FApplePlatformBackgroundHttpRequest 
	: public FBackgroundHttpRequestImpl
{
public:
	UE_API FApplePlatformBackgroundHttpRequest();
	virtual ~FApplePlatformBackgroundHttpRequest() = default;

	UE_API virtual void PauseRequest() override;
	UE_API virtual void ResumeRequest() override;

#if !UE_BUILD_SHIPPING
	UE_API virtual void GetDebugText(TArray<FString>& Output) override;
#endif

protected:
	void SetInternalDownloadId(uint64 Id) {DownloadId = Id;}
	uint64 GetInternalDownloadId() const {return DownloadId;}

	UE_API void UpdateProgress();
	UE_API void ResetProgressTracking();
	UE_API void RotateURLList();

	static UE_API float BackgroundRequestPriorityToNSURLSessionPriority(const EBackgroundHTTPPriority Priority);
	float GetNSURLSessionPriority() const
	{
		return BackgroundRequestPriorityToNSURLSessionPriority(GetRequestPriority());
	}

	friend class FApplePlatformBackgroundHttpManager;
private:
	uint64 DownloadId;

	uint64 LastReportedDownloadedBytes = 0;
	
	int MetricsWaitCounter = -1;
};

typedef TSharedPtr<class FApplePlatformBackgroundHttpRequest, ESPMode::ThreadSafe> FAppleBackgroundHttpRequestPtr;

#undef UE_API

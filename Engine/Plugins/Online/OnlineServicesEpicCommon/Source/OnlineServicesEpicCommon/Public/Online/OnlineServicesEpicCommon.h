// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Online/OnlineServicesCommon.h"

using IEOSPlatformHandlePtr = TSharedPtr<class IEOSPlatformHandle>;

namespace UE::Online {

class ONLINESERVICESEPICCOMMON_API FOnlineServicesEpicCommon : public FOnlineServicesCommon
{
public:
	using Super = FOnlineServicesCommon;

	FOnlineServicesEpicCommon(const FString& InServiceConfigName, FName InInstanceName, FName InInstanceConfigName);
	virtual ~FOnlineServicesEpicCommon() = default;

	virtual bool PreInit();
	virtual void UpdateConfig() override;

	IEOSPlatformHandlePtr GetEOSPlatformHandle() const { return EOSPlatformHandle; }

	/** Enable EOSSDK to tick as fast as it can while this operation is outstanding. Expected usage is to call this before calling an SDK function. */
	void AddEOSSDKFastTick(FOnlineAsyncOp& InAsyncOp);
	/** Remove fast ticking of EOSSDK for an operation. Expected usage is to call this after an SDK function's completion delegate triggers. If this is not called, the fast tick will be removed when the operation destructs. */
	void RemoveEOSSDKFastTick(FOnlineAsyncOp& InAsyncOp);

protected:
	void WarnIfEncryptionKeyMissing(const FString& InterfaceName) const;
	
	virtual void FlushTick(float DeltaSeconds) override;

	IEOSPlatformHandlePtr EOSPlatformHandle;

	bool bEnableAsyncOpFastTick = true;
};

/* UE::Online */ }

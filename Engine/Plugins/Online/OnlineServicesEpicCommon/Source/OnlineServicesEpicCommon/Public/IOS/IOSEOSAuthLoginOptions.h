// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/EOSAuthLoginOptionsCommon.h"

#include "GenericPlatform/GenericPlatformMisc.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"

namespace UE::Online
{

namespace Private
{
// Wraps EOS_IOS_Auth_CredentialsOptions so that eos_ios.h (which imports UIKit) stays out of this header.
struct FIOSEOSAuthCredentialsOptions;
}

/**
 * Allows all device orientations while an AccountPortal login is in progress, as the EOSSDK web authentication sheet
 * requires portrait, and restores the previous allowed orientation when reset or destroyed.
 */
class FIOSEOSAuthLoginPlatformScope
{
public:
	FIOSEOSAuthLoginPlatformScope() = default;
	ONLINESERVICESEPICCOMMON_API explicit FIOSEOSAuthLoginPlatformScope(EOS_ELoginCredentialType CredentialType);
	ONLINESERVICESEPICCOMMON_API FIOSEOSAuthLoginPlatformScope(FIOSEOSAuthLoginPlatformScope&& Other);
	ONLINESERVICESEPICCOMMON_API ~FIOSEOSAuthLoginPlatformScope();

	ONLINESERVICESEPICCOMMON_API void Reset();

private:
	TOptional<EDeviceScreenOrientation> OriginalOrientation;
};

class FIOSEOSAuthLoginOptions : public FEOSAuthLoginOptionsCommon
{
public:
	ONLINESERVICESEPICCOMMON_API FIOSEOSAuthLoginOptions(FIOSEOSAuthLoginOptions&& Other);
	ONLINESERVICESEPICCOMMON_API FIOSEOSAuthLoginOptions& operator=(FIOSEOSAuthLoginOptions&& Other);
	ONLINESERVICESEPICCOMMON_API ~FIOSEOSAuthLoginOptions();

	using FPlatformLoginScope = FIOSEOSAuthLoginPlatformScope;
	FPlatformLoginScope BeginPlatformLogin() const { return FPlatformLoginScope(CredentialsData.Type); }

protected:
	ONLINESERVICESEPICCOMMON_API FIOSEOSAuthLoginOptions();

	static ONLINESERVICESEPICCOMMON_API bool InitSystemAuthCredentialOptions(FIOSEOSAuthLoginOptions& Options);

private:
	// Heap allocated so CredentialsData.SystemAuthCredentialsOptions stays valid when the options are moved.
	TUniquePtr<Private::FIOSEOSAuthCredentialsOptions> CredentialsOptions;
};

using FPlatformEOSAuthLoginOptions = FIOSEOSAuthLoginOptions;

}

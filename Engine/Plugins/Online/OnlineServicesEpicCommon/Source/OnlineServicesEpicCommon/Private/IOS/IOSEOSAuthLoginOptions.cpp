// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IOS/IOSEOSAuthLoginOptions.h"

#include "EOSShared.h"
#include "HAL/PlatformMisc.h"
#include "IOS/IOSAppDelegate.h"

#include "eos_ios.h"

#import <AuthenticationServices/AuthenticationServices.h>

@interface EOSAuthPresentationContext : NSObject <ASWebAuthenticationPresentationContextProviding>
@end

@implementation EOSAuthPresentationContext

- (ASPresentationAnchor)presentationAnchorForWebAuthenticationSession:(ASWebAuthenticationSession *)session API_AVAILABLE(ios(13.0))
{
	return [[IOSAppDelegate GetDelegate] window];
}

@end

namespace UE::Online
{

namespace Private
{

struct FIOSEOSAuthCredentialsOptions
{
	EOS_IOS_Auth_CredentialsOptions Options = {};
};

// The presentation context is stateless, so a single instance is shared by every login and intentionally never released.
static EOSAuthPresentationContext* GetSharedEOSAuthPresentationContext()
{
	static EOSAuthPresentationContext* Instance = [[EOSAuthPresentationContext alloc] init];
	return Instance;
}

}

FIOSEOSAuthLoginPlatformScope::FIOSEOSAuthLoginPlatformScope(EOS_ELoginCredentialType CredentialType)
{
	// Only AccountPortal presents the web authentication sheet.
	// TODO move this into ASWebAuthenticationSession callbacks if EOSSDK makes them available.
	if (CredentialType == EOS_ELoginCredentialType::EOS_LCT_AccountPortal)
	{
		check(IsInGameThread());
		OriginalOrientation = FPlatformMisc::GetAllowedDeviceOrientation();
		FPlatformMisc::SetAllowedDeviceOrientation(EDeviceScreenOrientation::FullSensor);
	}
}

FIOSEOSAuthLoginPlatformScope::FIOSEOSAuthLoginPlatformScope(FIOSEOSAuthLoginPlatformScope&& Other)
	: OriginalOrientation(MoveTemp(Other.OriginalOrientation))
{
	Other.OriginalOrientation.Reset();
}

FIOSEOSAuthLoginPlatformScope::~FIOSEOSAuthLoginPlatformScope()
{
	Reset();
}

void FIOSEOSAuthLoginPlatformScope::Reset()
{
	if (OriginalOrientation.IsSet())
	{
		check(IsInGameThread());
		// Leave the orientation alone if something else changed it while the login was in progress.
		if (FPlatformMisc::GetAllowedDeviceOrientation() == EDeviceScreenOrientation::FullSensor)
		{
			FPlatformMisc::SetAllowedDeviceOrientation(OriginalOrientation.GetValue());
		}
		OriginalOrientation.Reset();
	}
}

FIOSEOSAuthLoginOptions::FIOSEOSAuthLoginOptions() = default;
FIOSEOSAuthLoginOptions::~FIOSEOSAuthLoginOptions() = default;

FIOSEOSAuthLoginOptions::FIOSEOSAuthLoginOptions(FIOSEOSAuthLoginOptions&& Other)
{
	*this = MoveTemp(Other);
}

FIOSEOSAuthLoginOptions& FIOSEOSAuthLoginOptions::operator=(FIOSEOSAuthLoginOptions&& Other)
{
	// The base copies CredentialsData, whose SystemAuthCredentialsOptions points into the heap allocation that moves with CredentialsOptions.
	// Any unconsumed bridged reference previously held by this object refers to the immortal shared context, so dropping it is harmless.
	FEOSAuthLoginOptionsCommon::operator=(MoveTemp(Other));
	CredentialsOptions = MoveTemp(Other.CredentialsOptions);
	Other.CredentialsData.SystemAuthCredentialsOptions = nullptr;
	return *this;
}

bool FIOSEOSAuthLoginOptions::InitSystemAuthCredentialOptions(FIOSEOSAuthLoginOptions& Options)
{
	UE_EOS_CHECK_API_MISMATCH(EOS_IOS_AUTH_CREDENTIALSOPTIONS_API_LATEST, 2);
	Options.CredentialsOptions = MakeUnique<Private::FIOSEOSAuthCredentialsOptions>();
	Options.CredentialsOptions->Options.ApiVersion = EOS_IOS_AUTH_CREDENTIALSOPTIONS_API_LATEST;
	// EOSSDK takes ownership of this +1 reference and releases it when the value is consumed by EOS_Auth_Login.
	// Because the shared instance keeps its own reference forever, options that are destroyed without being consumed
	// only leak a reference count on an immortal object, so no destructor or "consumed" notification is needed.
	Options.CredentialsOptions->Options.PresentationContextProviding = const_cast<void*>(CFBridgingRetain(Private::GetSharedEOSAuthPresentationContext()));
	Options.CredentialsData.SystemAuthCredentialsOptions = &Options.CredentialsOptions->Options;
	return true;
}

}

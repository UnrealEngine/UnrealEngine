// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationVendor.h"

#include "LocalizationVendorSmartling.h"
#include "LocalizationVendorSmartlingConfig.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationVendor, Log, All);

namespace UE::Localization::Pipeline
{

namespace Private
{
	static const FName SmartlingVendorId = TEXT("Smartling");

	// See the note in LocalizationStepRegistry.cpp: both registries keep a host resolver, and in a
	// unity build they share a translation unit.
	static TFunction<TUniquePtr<ILocalizationVendor>(FName, const FVendorContext&)> VendorHostResolver;

	static SmartlingCredentials::FResolver SmartlingResolver;
}

namespace SmartlingCredentials
{

void SetResolver(FResolver InResolver)
{
	Private::SmartlingResolver = MoveTemp(InResolver);
}

bool Resolve(const FName VendorId, FSmartlingConfig& OutConfig)
{
	return Private::SmartlingResolver && Private::SmartlingResolver(VendorId, OutConfig) && OutConfig.IsValid();
}

}

TUniquePtr<ILocalizationVendor> FVendorRegistry::Create(const FName VendorId, const FVendorContext& Context)
{
	// Smartling itself, or a Smartling_<Project> id, the shape .ulocproject files use to pick a particular Smartling
	// project. Case-sensitive, as UAT's provider ids are. Only when an account resolves for it: otherwise the host may
	// supply a vendor of that name itself.
	const FString VendorIdString = VendorId.ToString();
	const bool bIsSmartlingId = VendorIdString.Equals(Private::SmartlingVendorId.ToString(), ESearchCase::CaseSensitive)
		|| VendorIdString.StartsWith(TEXT("Smartling_"), ESearchCase::CaseSensitive);

	if (FSmartlingConfig SmartlingConfig;
		bIsSmartlingId && SmartlingCredentials::Resolve(VendorId, SmartlingConfig))
	{
		return MakeUnique<FSmartlingVendor>(Context, MoveTemp(SmartlingConfig));
	}

	if (Private::VendorHostResolver)
	{
		if (TUniquePtr<ILocalizationVendor> Vendor = Private::VendorHostResolver(VendorId, Context))
		{
			return Vendor;
		}
	}

	if (bIsSmartlingId)
	{
		// Named rather than counted: the usual causes are a provider the host does not account for, and a secret that
		// never reached this process's environment.
		UE_LOGF(LogLocalizationVendor, Error, "No Smartling account is available for '%ls'. Either nothing registered one for this provider, or its API key is not set in the environment.", *VendorIdString);
	}

	return nullptr;
}

void FVendorRegistry::SetHostResolver(TFunction<TUniquePtr<ILocalizationVendor>(FName, const FVendorContext&)> InResolver)
{
	Private::VendorHostResolver = MoveTemp(InResolver);
}

}

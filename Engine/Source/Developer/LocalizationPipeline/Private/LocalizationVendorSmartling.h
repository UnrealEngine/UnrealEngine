// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Internationalization/LocKeyFuncs.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "HttpFwd.h"
#include "LocalizationVendor.h"
#include "LocalizationVendorSmartlingConfig.h"
#include "Misc/DateTime.h"

namespace UE::Localization::Pipeline
{

/** A Smartling access token and what is known about how long it stays usable. */
struct FSmartlingAuthenticationToken
{
	FString AccessToken;
	FString RefreshToken;
	FString TokenType;
	int32 ExpiresInSeconds = 0;
	int32 RefreshExpiresInSeconds = 0;
	FDateTime LastSuccessfulUpdateTime = FDateTime::MinValue();

	bool IsSet() const
	{
		return !AccessToken.IsEmpty();
	}
};

/** Exchanges .po files with Smartling over its Files API. Downloads run concurrently, one request per culture and
 * split platform, because an eighteen-culture target would otherwise pay eighteen sequential round trips. */
class FSmartlingVendor final : public ILocalizationVendor
{
public:
	FSmartlingVendor(FVendorContext InContext, FSmartlingConfig InConfig);

	//~ Begin ILocalizationVendor interface
	virtual FString GetVendorId() const override
	{
		return TEXT("Smartling");
	}

	virtual bool Initialize() override;
	virtual FVendorResult DownloadProject(const FVendorTarget& Target, const FProjectImportExportInfo& ImportInfo) override;
	virtual FVendorResult UploadProject(const FVendorTarget& Target, const FProjectImportExportInfo& ExportInfo) override;
	//~ End ILocalizationVendor interface

private:
	/** One file to move, resolved to both its local path and its name at Smartling. */
	struct FFileTransfer
	{
		FString Culture;
		FString Platform;
		FString LocalFilePath;
		FString SmartlingFilename;
		FString SmartlingFileUri;
	};

	/** Works out the local path and Smartling names for one culture and optional split platform. */
	FFileTransfer MakeFileTransfer(const FVendorTarget& Target, const FString& Culture, const FString& Platform, const FProjectImportExportInfo& Info) const;

	/** Ensures the access token is usable, refreshing or re-authenticating as needed. Smartling tokens expire
	 * mid-run on a large project, so this is checked before each batch rather than once at the start. */
	bool EnsureAuthenticated();

	/** Called when Smartling refuses a token. Refreshes it only once its lifetime has run out, as UAT does. */
	void RenewAuthentication();

	bool RequestAuthenticationToken();
	bool RefreshAuthenticationToken();

	/** Adds the bearer token to a request. */
	void ApplyAuthorization(const FHttpRequestRef& Request) const;

	/** The file URIs the Smartling project currently holds, or null if the lookup failed. Kept once fetched: otherwise
	 * every culture of a never-uploaded target costs a failed download round trip. A failed lookup is tried again by
	 * the next target. */
	const TSet<FString, FLocKeySetFuncs>* GetOrFetchExistingFileUris();
	bool FetchExistingFileUris(TSet<FString, FLocKeySetFuncs>& OutFileUris);

	FVendorContext Context;
	FSmartlingConfig Config;
	FSmartlingAuthenticationToken AuthenticationToken;

	/** Case-sensitive, as file URIs are to Smartling and to UAT. */
	TSet<FString, FLocKeySetFuncs> ExistingFileUris;
	bool bExistingFileUrisAreValid = false;
};

}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IVirtualizationBackend.h"

#include "Containers/StringView.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"
#include "VirtualizationLoreConnection.h"

namespace UE::Virtualization
{

/**
 * Pull-only backend that reads payloads by lookup key from a Lore repository.
 * It reaches Lore only through ILoreService, whose one production implementation calls the LoreCore module.
 * ----------------------------------------------------------------------------
 *
 * Ini file setup:
 * 'Name'=(Type=Lore, RemoteUrl="lores://host", RepositoryName="group/repo")
 *
 * Required Values:
 *
 * RemoteUrl [string]:				The Lore remote to read from.
 * RepositoryName [string]:			The name of the repository that holds the payload keys.
 *
 * Optional Values:
 *
 * ConnectWaitSeconds [double]:		How long connecting may block the caller, 0 to 300. Connecting continues
 *									in the background after it. [Default=0.8]
 * Required [bool]:					When true a failure to connect is logged as an error and every connect
 *									attempt may block the caller for ConnectWaitSeconds. Otherwise it is logged
 *									as a display message and ConnectWaitSeconds is the total for the whole
 *									session. [Default=false]
 * ----------------------------------------------------------------------------
 * Initialize fails only when the entry is malformed; Lore being unavailable or a missing login surfaces at connect.
 */
class FLoreBackend final : public IVirtualizationBackend
{
public:
	explicit FLoreBackend(FStringView ProjectName, FStringView ConfigName, FStringView InDebugName);
	virtual ~FLoreBackend() = default;

	/** Must be called before Initialize. */
	void SetEnvironmentForTesting(FLoreConnectionEnvironment InEnvironment);

private:
	/* IVirtualizationBackend implementation */

	virtual bool Initialize(const FString& ConfigEntry) override;
	virtual EConnectionStatus OnConnect() override;
	virtual bool PushData(TArrayView<FPushRequest> Requests, EPushFlags Flags) override;
	virtual bool PullData(TArrayView<FPullRequest> Requests, EPullFlags Flags, FText& OutErrors) override;
	virtual bool DoesPayloadExist(const FIoHash& Id) override;
	virtual bool DoPayloadsExist(TArrayView<const FIoHash> PayloadIds, TArray<bool>& OutResults) override;

	TOptional<FLoreConnectionEnvironment> EnvironmentOverride;
	TUniquePtr<FLoreConnection> Connection;
};

/** Reads the values of a config entry; false with a message when a required one is missing or one is no number or out of range. */
bool ParseLoreBackendEntry(const FString& ConfigEntry, FLoreConnectionSettings& OutSettings, FString& OutError);

} // namespace UE::Virtualization

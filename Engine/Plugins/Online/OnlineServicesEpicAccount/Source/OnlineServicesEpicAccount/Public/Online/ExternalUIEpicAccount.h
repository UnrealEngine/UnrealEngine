// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EOSSharedTypes.h"
#include "Online/ExternalUICommon.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_ui_types.h"

namespace UE::Online {

struct FExternalUIProcessDisplaySettingsUpdatedImpl
{
	static constexpr TCHAR Name[] = TEXT("ProcessDisplaySettingsUpdatedImpl");

	struct Params
	{
		/** True when any portion of the overlay is visible. */
		bool bIsVisible = false;
		/**
		 * True when the overlay has switched to exclusive input mode.
		 * While in exclusive input mode, no keyboard or mouse input will be sent to the game.
		 */
		bool bIsExclusiveInput = false;
	};

	struct Result
	{
	};
};

struct FExternalUIEpicAccountConfig
{
	/** Is ShowLoginUI enabled? */
	bool bShowLoginUIEnabled = true;
};

class FOnlineServicesEpicCommon;

class FExternalUIEpicAccount : public FExternalUICommon
{
public:
	using Super = FExternalUICommon;

	ONLINESERVICESEPICACCOUNT_API FExternalUIEpicAccount(FOnlineServicesEpicCommon& InOwningSubsystem);
	ONLINESERVICESEPICACCOUNT_API virtual ~FExternalUIEpicAccount();

	ONLINESERVICESEPICACCOUNT_API virtual void Initialize() override;
	ONLINESERVICESEPICACCOUNT_API virtual void PreShutdown() override;
	ONLINESERVICESEPICACCOUNT_API virtual void UpdateConfig() override;

	ONLINESERVICESEPICACCOUNT_API virtual TOnlineAsyncOpHandle<FExternalUIShowLoginUI> ShowLoginUI(FExternalUIShowLoginUI::Params&& Params) override;
	ONLINESERVICESEPICACCOUNT_API virtual TOnlineAsyncOpHandle<FExternalUIShowFriendsUI> ShowFriendsUI(FExternalUIShowFriendsUI::Params&& Params) override;

protected:
	ONLINESERVICESEPICACCOUNT_API void RegisterEventHandlers();
	ONLINESERVICESEPICACCOUNT_API void UnregisterEventHandlers();

	ONLINESERVICESEPICACCOUNT_API void HandleDisplaySettingsUpdated(const EOS_UI_OnDisplaySettingsUpdatedCallbackInfo* Data);

	ONLINESERVICESEPICACCOUNT_API TOnlineAsyncOpHandle<FExternalUIProcessDisplaySettingsUpdatedImpl> ProcessDisplaySettingsUpdatedImplOp(FExternalUIProcessDisplaySettingsUpdatedImpl::Params&& Params);

	/** Handle to EOS UI */
	EOS_HUI UIHandle = nullptr;
	FEOSEventRegistrationPtr OnDisplaySettingsUpdated;
	bool bLastReportedExclusiveInput = false;
	/** Config */
	FExternalUIEpicAccountConfig Config;
};

namespace Meta {

BEGIN_ONLINE_STRUCT_META(FExternalUIProcessDisplaySettingsUpdatedImpl::Params)
	ONLINE_STRUCT_FIELD(FExternalUIProcessDisplaySettingsUpdatedImpl::Params, bIsVisible),
	ONLINE_STRUCT_FIELD(FExternalUIProcessDisplaySettingsUpdatedImpl::Params, bIsExclusiveInput)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FExternalUIProcessDisplaySettingsUpdatedImpl::Result)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FExternalUIEpicAccountConfig)
	ONLINE_STRUCT_FIELD(FExternalUIEpicAccountConfig, bShowLoginUIEnabled)
END_ONLINE_STRUCT_META()

/* Meta */ }

/* UE::Online */ }

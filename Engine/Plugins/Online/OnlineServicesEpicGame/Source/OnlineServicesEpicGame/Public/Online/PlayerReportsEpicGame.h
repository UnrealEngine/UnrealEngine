// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Online/OnlineComponent.h"
#include "Online/OnlineServicesEpicGameInterfaces/PlayerReports.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_reports_types.h"

enum class EPlayerReportCategory : uint8;
namespace UE::Online { template <typename Result> class TDefaultErrorResultInternal; }
template <typename ResultType> class TFuture;

namespace UE::Online {

class FOnlineServicesEpicCommon;

class FPlayerReportsEpicGame : public TOnlineComponent<IPlayerReports>
{
public:
	using Super = TOnlineComponent<IPlayerReports>;

	ONLINESERVICESEPICGAME_API FPlayerReportsEpicGame(FOnlineServicesEpicCommon& InOwningSubsystem);
	virtual ~FPlayerReportsEpicGame() = default;

	// IOnlineComponent
	ONLINESERVICESEPICGAME_API virtual void Initialize() override;
	ONLINESERVICESEPICGAME_API virtual void RegisterCommands() override;

	// IPlayerReports	
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FSendPlayerReport> SendPlayerReport(FSendPlayerReport::Params&& Params) override; 

private:
	EOS_HReports PlayerReportsHandle = nullptr;
};

FString ToLogString(const FSendPlayerReport::Result& PlayerReports);
/* UE::Online */ }



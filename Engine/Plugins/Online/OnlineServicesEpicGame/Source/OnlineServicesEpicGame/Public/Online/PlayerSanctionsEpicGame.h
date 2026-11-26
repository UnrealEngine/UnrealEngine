// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Online/OnlineComponent.h"
#include "Online/OnlineServicesEpicGameInterfaces/PlayerSanctions.h"


#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_sanctions_types.h"


namespace UE::Online {

class FOnlineServicesEpicCommon;

class FPlayerSanctionsEpicGame : public TOnlineComponent<IPlayerSanctions>
{
public:
	using Super = TOnlineComponent<IPlayerSanctions>;

	ONLINESERVICESEPICGAME_API FPlayerSanctionsEpicGame(FOnlineServicesEpicCommon& InOwningSubsystem);
	virtual ~FPlayerSanctionsEpicGame() = default;

	// IOnlineComponent
	ONLINESERVICESEPICGAME_API virtual void Initialize() override;
	ONLINESERVICESEPICGAME_API virtual void RegisterCommands() override;

	// IPlayerSanctions
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FCreatePlayerSanctionAppeal> CreatePlayerSanctionAppeal(FCreatePlayerSanctionAppeal::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FReadActivePlayerSanctions> ReadEntriesForUser(FReadActivePlayerSanctions::Params&& Params) override;

private:
	EOS_HSanctions PlayerSanctionsHandle = nullptr;
};

FString ToLogString(const FReadActivePlayerSanctions::Result& ReadPlayerSanctionResult);
FString ToLogString(const FReadActivePlayerSanctions::Result& ReadPlayerSanctionResult);

/* UE::Online */ }



// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Online/OnlineComponent.h"
#include "OnlineServicesEOSGSInterfaces/PlayerSanctions.h"


#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_sanctions_types.h"


namespace UE::Online {

class FOnlineServicesEOSGS;

class ONLINESERVICESEOSGS_API FPlayerSanctionsEOSGS : public TOnlineComponent<IPlayerSanctions>
{
public:
	using Super = TOnlineComponent<IPlayerSanctions>;

	FPlayerSanctionsEOSGS(FOnlineServicesEOSGS& InOwningSubsystem);
	virtual ~FPlayerSanctionsEOSGS() = default;

	// IOnlineComponent
	virtual void Initialize() override;
	virtual void RegisterCommands() override;

	// IPlayerSanctions
	virtual TOnlineAsyncOpHandle<FCreatePlayerSanctionAppeal> CreatePlayerSanctionAppeal(FCreatePlayerSanctionAppeal::Params&& Params) override;
	virtual TOnlineAsyncOpHandle<FReadActivePlayerSanctions> ReadEntriesForUser(FReadActivePlayerSanctions::Params&& Params) override;

private:
	EOS_HSanctions PlayerSanctionsHandle = nullptr;
};

FString ToLogString(const FReadActivePlayerSanctions::Result& ReadPlayerSanctionResult);
FString ToLogString(const FReadActivePlayerSanctions::Result& ReadPlayerSanctionResult);

/* UE::Online */ }



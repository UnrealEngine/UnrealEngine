// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IpNetDriver.h"
#include "NetDriverEOS.generated.h"

class ISocketSubsystem;

UCLASS(Transient, Config=Engine)
class SOCKETSUBSYSTEMEOS_API UNetDriverEOS
	: public UIpNetDriver
{
	GENERATED_BODY()

public:
	UNetDriverEOS(const FObjectInitializer& ObjectInitializer);

//~ Begin UNetDriver Interface
	virtual bool IsAvailable() const override;
	virtual bool InitBase(bool bInitAsClient, FNetworkNotify* InNotify, const FURL& URL, bool bReuseAddressAndPort, FString& Error) override;
	virtual bool InitConnect(FNetworkNotify* InNotify, const FURL& ConnectURL, FString& Error) override;
	virtual bool InitListen(FNetworkNotify* InNotify, FURL& LocalURL, bool bReuseAddressAndPort, FString& Error) override;
	virtual ISocketSubsystem* GetSocketSubsystem() override;
	virtual void Shutdown() override;
	virtual int GetClientPort() override;
//~ End UNetDriver Interface

	UWorld* FindWorld() const;

public:
	UPROPERTY()
	bool bIsPassthrough = false;

	UE_DEPRECATED(5.6, "bIsUsingP2PSockets is deprecated. All code that used it now operates as if it were true")
	UPROPERTY(Config, meta=(DeprecatedProperty, DeprecationMessage="This property is obsolete. All code that used it now operates as if it were true"))
	bool bIsUsingP2PSockets = true;
};

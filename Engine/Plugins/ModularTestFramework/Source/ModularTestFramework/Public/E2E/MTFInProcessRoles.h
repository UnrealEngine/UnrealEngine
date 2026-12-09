// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "E2E/MTFRoles.h"

#include "MTFInProcessRoles.generated.h"

class UGameInstance;

namespace UE::MTF::Private
{
	struct FMTFLocalStateChannels;
}

UCLASS(MinimalAPI)
class UMTFServerRole_InProcess : public UMTFServerRole
{
	GENERATED_BODY()

public:
	// GI is stable across seamless travel; cached UWorld would go stale.
	UPROPERTY(Transient)
	TWeakObjectPtr<UGameInstance> GameInstance;

	MODULARTESTFRAMEWORK_API virtual UWorld* GetHandlerWorld() const override;

	MODULARTESTFRAMEWORK_API virtual bool IsReady() const override;

	// State channels set inside this role's ops (E2E/MTFStateChannels.h); the states land in this role's own buffers, no wire. No gap repair: nothing is lost.
	MODULARTESTFRAMEWORK_API virtual bool SupportsStatePush() const override;
	MODULARTESTFRAMEWORK_API virtual int32 DrainStatePushes(FName Channel, TArray<FMTFStatePushPayload>& OutStates) override;
	MODULARTESTFRAMEWORK_API virtual int64 GetStatePushSequence(FName Channel) const override;
	MODULARTESTFRAMEWORK_API virtual double GetSecondsSinceStatePush(FName Channel) const override;
	MODULARTESTFRAMEWORK_API virtual int64 GetStatePushWorkerFrame(FName Channel) const override;

	MODULARTESTFRAMEWORK_API virtual void BeginDestroy() override;

	// Module internal (FMTFLocalOpScope, the InProcess backend): the role's channels, created on first use.
	UE::MTF::Private::FMTFLocalStateChannels& GetLocalStateChannels();
	void ClearLocalStateChannels();

protected:
	MODULARTESTFRAMEWORK_API virtual void OnBackendShutdown() override;

private:
	TSharedPtr<UE::MTF::Private::FMTFLocalStateChannels> LocalStateChannels;
};

UCLASS(MinimalAPI)
class UMTFClientRole_InProcess : public UMTFClientRole
{
	GENERATED_BODY()

public:
	UPROPERTY(Transient)
	TWeakObjectPtr<UGameInstance> GameInstance;

	MODULARTESTFRAMEWORK_API virtual UWorld* GetHandlerWorld() const override;

	MODULARTESTFRAMEWORK_API virtual bool Connect(UMTFServerRole* Server) override;
	MODULARTESTFRAMEWORK_API virtual bool Disconnect() override;
	MODULARTESTFRAMEWORK_API virtual bool IsConnected() const override;

	// Same state push surface as UMTFServerRole_InProcess.
	MODULARTESTFRAMEWORK_API virtual bool SupportsStatePush() const override;
	MODULARTESTFRAMEWORK_API virtual int32 DrainStatePushes(FName Channel, TArray<FMTFStatePushPayload>& OutStates) override;
	MODULARTESTFRAMEWORK_API virtual int64 GetStatePushSequence(FName Channel) const override;
	MODULARTESTFRAMEWORK_API virtual double GetSecondsSinceStatePush(FName Channel) const override;
	MODULARTESTFRAMEWORK_API virtual int64 GetStatePushWorkerFrame(FName Channel) const override;

	MODULARTESTFRAMEWORK_API virtual void BeginDestroy() override;

	UE::MTF::Private::FMTFLocalStateChannels& GetLocalStateChannels();
	void ClearLocalStateChannels();

protected:
	MODULARTESTFRAMEWORK_API virtual void OnBackendShutdown() override;

private:
	TSharedPtr<UE::MTF::Private::FMTFLocalStateChannels> LocalStateChannels;
};

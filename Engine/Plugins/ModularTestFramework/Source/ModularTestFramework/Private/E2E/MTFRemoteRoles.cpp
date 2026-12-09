// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "E2E/MTFRemoteRoles.h"

#include "E2E/MTFBuiltInOps.h"
#include "E2E/MTFOpTransport.h"
#include "E2E/MTFStateChannels.h"
#include "E2E/MTFWireMessages.h"
#include "E2E/MTFWireSession.h"
#include "E2E/MTFWorkerLaunchStrategy.h"

namespace
{
#if !UE_BUILD_SHIPPING
	int32 GRepairedStatePushMessageCountForTest = 0;
#endif

	TFuture<FMTFOpReplyResult> DispatchOverWire(FMTFWireSession* WireSession, const FMessageAddress& WorkerAddress, uint64 OpHash, bool bServerSide, TArray<uint8> ArgBytes)
	{
		if (WireSession == nullptr)
		{
			FMTFOpReplyResult Result;
			Result.bSucceeded = false;
			Result.ErrorText = TEXT("WireSession not bound");
			return MakeFulfilledPromise<FMTFOpReplyResult>(MoveTemp(Result)).GetFuture();
		}

		return WireSession->DispatchOpByHash(WorkerAddress, OpHash, bServerSide, MoveTemp(ArgBytes));
	}

	int32 DrainStatePushesWithRepair(FMTFWireSession* WireSession, const FMessageAddress& WorkerAddress, FName Channel, TArray<FMTFStatePushPayload>& OutStates, TFunctionRef<TArray<FMTFWorkerStatePush>(int64)> FetchMessagesSince)
	{
		if (WireSession == nullptr)
		{
			return 0;
		}

		bool bStaleGap = false;
		int32 DrainedCount = WireSession->DrainStatePushes(WorkerAddress, Channel, OutStates, /*bSkipStaleGap=*/false, bStaleGap);
		if (bStaleGap)
		{
			const int64 AfterMessageSequence = WireSession->GetLastContiguousStatePushMessageSequence(WorkerAddress);
			TArray<FMTFWorkerStatePush> Repaired = FetchMessagesSince(AfterMessageSequence);
#if !UE_BUILD_SHIPPING
			GRepairedStatePushMessageCountForTest += Repaired.Num();
#endif
			for (FMTFWorkerStatePush& Message : Repaired)
			{
				WireSession->AddStatePushMessage(WorkerAddress, MoveTemp(Message), /*bRepaired=*/true);
			}

			bool bIgnoredStaleGap = false;
			DrainedCount += WireSession->DrainStatePushes(WorkerAddress, Channel, OutStates, /*bSkipStaleGap=*/true, bIgnoredStaleGap);
		}
		return DrainedCount;
	}
}

bool UMTFServerRole_Remote::IsReady() const
{
	// IsRoleSettled alone reports ready while bConfigured is still false post-spawn or mid-ServerTravel. Gate on Configured + Settled to match the client IsConnected shape.
	return WireSession != nullptr
		&& WireSession->IsRoleConfigured(UE::MTF::E2E::NAME_Server)
		&& WireSession->IsRoleSettled(UE::MTF::E2E::NAME_Server);
}

void UMTFServerRole_Remote::SetWireContext(FMTFWireSession* InWireSession, const FMessageAddress& InWorkerAddress)
{
	WireSession = InWireSession;
	WorkerAddress = InWorkerAddress;
}

void UMTFServerRole_Remote::ConfigureHandlerInstance(UMTFServerOpHandler* Handler)
{
	if (Handler != nullptr && WireSession != nullptr)
	{
		Handler->ConfigureAsProxy(MakePimpl<FMTFOpTransport>(WireSession, WorkerAddress));
	}
}

void UMTFServerRole_Remote::OnBackendShutdown()
{
	// Handler transports hold the same raw FMTFWireSession* about to be freed; drop them all.
	DropAllHandlers();
	WireSession = nullptr;
	WorkerAddress = FMessageAddress();
}

TFuture<FMTFOpReplyResult> UMTFServerRole_Remote::DispatchOpHashedOverWireAsync(uint64 OpHash, bool bServerSide, TArray<uint8> ArgBytes)
{
	return DispatchOverWire(WireSession, WorkerAddress, OpHash, bServerSide, MoveTemp(ArgBytes));
}

bool UMTFServerRole_Remote::IsProxyMode() const
{
	return WireSession != nullptr;
}

bool UMTFServerRole_Remote::IsWorkerLive(double SilentCap) const
{
	if (WireSession == nullptr)
	{
		return false;
	}

	const double SecondsSinceSignal = WireSession->SecondsSinceLastLivenessSignal(UE::MTF::E2E::NAME_Server);
	if (SecondsSinceSignal >= TNumericLimits<double>::Max())
	{
		return true;
	}

	return SecondsSinceSignal <= SilentCap;
}

bool UMTFClientRole_Remote::IsConnected() const
{
	if (WireSession == nullptr)
	{
		return false;
	}

	const FName ClientRoleTag = UE::MTF::E2E::ClientRoleName(GetIndex());

	// Wait for game-net (USOCK_Open) before tests run; bus handshake alone races replication tests.
	return WireSession->IsWorkerGameNetConnected(ClientRoleTag) && WireSession->IsRoleSettled(ClientRoleTag);
}

void UMTFClientRole_Remote::SetWireContext(FMTFWireSession* InWireSession, const FMessageAddress& InWorkerAddress)
{
	WireSession = InWireSession;
	WorkerAddress = InWorkerAddress;
}

void UMTFClientRole_Remote::ConfigureHandlerInstance(UMTFClientOpHandler* Handler)
{
	if (Handler != nullptr && WireSession != nullptr)
	{
		Handler->ConfigureAsProxy(MakePimpl<FMTFOpTransport>(WireSession, WorkerAddress));
	}
}

void UMTFClientRole_Remote::OnBackendShutdown()
{
	DropAllHandlers();
	WireSession = nullptr;
	WorkerAddress = FMessageAddress();
}

TFuture<FMTFOpReplyResult> UMTFClientRole_Remote::DispatchOpHashedOverWireAsync(uint64 OpHash, bool bServerSide, TArray<uint8> ArgBytes)
{
	return DispatchOverWire(WireSession, WorkerAddress, OpHash, bServerSide, MoveTemp(ArgBytes));
}

bool UMTFClientRole_Remote::IsProxyMode() const
{
	return WireSession != nullptr;
}

bool UMTFClientRole_Remote::IsWorkerLive(double SilentCap) const
{
	if (WireSession == nullptr)
	{
		return false;
	}

	const double SecondsSinceSignal = WireSession->SecondsSinceLastLivenessSignal(UE::MTF::E2E::ClientRoleName(GetIndex()));
	if (SecondsSinceSignal >= TNumericLimits<double>::Max())
	{
		return true;
	}

	return SecondsSinceSignal <= SilentCap;
}

bool UMTFServerRole_Remote::SupportsStatePush() const
{
	return (WireSession != nullptr) && UE::MTF::IsStatePushEnabled();
}

int32 UMTFServerRole_Remote::DrainStatePushes(FName Channel, TArray<FMTFStatePushPayload>& OutStates)
{
	return DrainStatePushesWithRepair(WireSession, WorkerAddress, Channel, OutStates, [this](int64 AfterMessageSequence)
	{
		UMTFBuiltInServerOps* Ops = GetOps<UMTFBuiltInServerOps>();
		return (Ops != nullptr) ? Ops->GetStatePushMessagesSince(AfterMessageSequence) : TArray<FMTFWorkerStatePush>();
	});
}

int64 UMTFServerRole_Remote::GetStatePushSequence(FName Channel) const
{
	return (WireSession != nullptr) ? WireSession->GetLatestStatePushSequence(WorkerAddress, Channel) : 0;
}

double UMTFServerRole_Remote::GetSecondsSinceStatePush(FName Channel) const
{
	return (WireSession != nullptr) ? WireSession->SecondsSinceStatePush(WorkerAddress, Channel) : TNumericLimits<double>::Max();
}

bool UMTFClientRole_Remote::SupportsStatePush() const
{
	return (WireSession != nullptr) && UE::MTF::IsStatePushEnabled();
}

int32 UMTFClientRole_Remote::DrainStatePushes(FName Channel, TArray<FMTFStatePushPayload>& OutStates)
{
	return DrainStatePushesWithRepair(WireSession, WorkerAddress, Channel, OutStates, [this](int64 AfterMessageSequence)
	{
		UMTFBuiltInClientOps* Ops = GetOps<UMTFBuiltInClientOps>();
		return (Ops != nullptr) ? Ops->GetStatePushMessagesSince(AfterMessageSequence) : TArray<FMTFWorkerStatePush>();
	});
}

int64 UMTFClientRole_Remote::GetStatePushSequence(FName Channel) const
{
	return (WireSession != nullptr) ? WireSession->GetLatestStatePushSequence(WorkerAddress, Channel) : 0;
}

double UMTFClientRole_Remote::GetSecondsSinceStatePush(FName Channel) const
{
	return (WireSession != nullptr) ? WireSession->SecondsSinceStatePush(WorkerAddress, Channel) : TNumericLimits<double>::Max();
}

int64 UMTFServerRole_Remote::GetStatePushWorkerFrame(FName Channel) const
{
	return (WireSession != nullptr) ? WireSession->GetLatestStatePushWorkerFrame(WorkerAddress, Channel) : 0;
}

int64 UMTFClientRole_Remote::GetStatePushWorkerFrame(FName Channel) const
{
	return (WireSession != nullptr) ? WireSession->GetLatestStatePushWorkerFrame(WorkerAddress, Channel) : 0;
}

#if !UE_BUILD_SHIPPING
int32 UE::MTF::GetRepairedStatePushMessageCountForTest()
{
	return GRepairedStatePushMessageCountForTest;
}
#endif

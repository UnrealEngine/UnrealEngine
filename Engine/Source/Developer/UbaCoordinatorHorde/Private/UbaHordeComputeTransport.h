// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Compute/ComputeTransport.h"
#include "UbaHordeMetaClient.h"

class FEvent;
class FSocket;

class FUbaHordeComputeTransport final : public FComputeTransport
{
public:
	// Performs a non-blocking connect with bounded total time. CancelEvent (if non-null) is
	// polled during the wait so shutdown can abort an in-flight connect immediately.
	FUbaHordeComputeTransport(const FHordeRemoteMachineInfo &Info, std::atomic<bool>& InHasErrors, FEvent* InCancelEvent = nullptr);
	~FUbaHordeComputeTransport() override final;
	
	// Sends data to the remote
	size_t Send(const void* Data, size_t Size) override final;

	// Receives data from the remote
	size_t Recv(void* Data, size_t Size) override final;

	// Indicates to the remote that no more data will be sent.
	void MarkComplete() override final;

	// Indicates that no more data will be sent or received, and that any blocking reads/writes should stop.
	void Close() override final;

	bool IsValid() const override final;

private:
	FSocket* Socket;
	std::atomic<bool> bIsClosed;
	std::atomic<bool>& bHasErrors;
	FEvent* CancelEvent;
};

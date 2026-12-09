// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/WeakObjectPtr.h"

struct FUpdateNodeBase;
namespace verse{ class execution_subscription; }

/**
 * The handle to a node registered with the execution manager, returned by its Register* calls.
 * The owner uses it to signal or unregister the node, and other registrations name it in their dependencies
 * (RunAfter, RunBefore, SignaledBy). It stamps the node's pool-slot generation at creation, so a handle kept past
 * the node's release reads as inactive (IsActive) rather than pointing at a recycled slot.
 * A connected handle must be unregistered, or Reset, before it is destroyed: the destructor ensures otherwise.
 */
struct FUpdateConnector
{
	FUpdateConnector() = default;

	FUpdateConnector(const FUpdateConnector& Other)
		: UpdateNode(Other.UpdateNode), Object(Other.Object), SerialNumber(Other.SerialNumber)
	{
	}

	FUpdateConnector(FUpdateConnector&& Other)
		: UpdateNode(Other.UpdateNode), Object(Other.Object), SerialNumber(Other.SerialNumber)
	{
		Other.Reset();
	}

	FUpdateConnector& operator= (FUpdateConnector&& Other)
	{
		if (this != &Other)
		{
			UpdateNode = Other.UpdateNode;
			Object = Other.Object;
			SerialNumber = Other.SerialNumber;
			Other.Reset();
		}
		return *this;
	}

	FUpdateConnector& operator= (const FUpdateConnector& Other)
	{
		UpdateNode = Other.UpdateNode;
		Object = Other.Object;
		SerialNumber = Other.SerialNumber;
		return *this;
	}

	bool IsConnected() const
	{
		return UpdateNode != nullptr;
	}

	// True while the connected node's pool slot still belongs to the generation this connector was
	// created against: a released (and possibly recycled) node is no longer live for this handle.
	// Defined in ExecutionManager.h, it needs the full FUpdateNodeBase definition.
	bool IsActive() const;

	~FUpdateConnector()
	{
		//@todo-ec: Decide if we validate it's been successfully disconnected or if we auto-disconnect here
		// During engine exit it is impossible to access the execution manager to unregister. Allow a connection during shutdown.
		ensureAlwaysMsgf(!IsConnected() || IsEngineExitRequested(), TEXT("A connector or a subscription is being destory but it is still connected!"));
	}	
		
	bool operator== (const FUpdateConnector& Other) const
	{
		return UpdateNode == Other.UpdateNode &&
			   SerialNumber == Other.SerialNumber &&
			   Object.HasSameIndexAndSerialNumber(Other.Object);
	}


protected:

	// Defined in ExecutionManager.h: stamps SerialNumber from the node, which is only
	// forward-declared here
	FUpdateConnector(FUpdateNodeBase& Node, UObject* InObject = nullptr);

	void Reset()
	{
		UpdateNode = nullptr;
		Object.Reset();
		SerialNumber = 0;
	}


	friend class FExecutionManager;
	friend class FExecutionCaptureRecorder;
	friend class FExecutionCapturePlayer;
	friend struct FUpdateSyncNode;
	friend struct FUObjectUpdateNode;
	friend struct FExecutionTestUtils;
	friend class verse::execution_subscription;
	friend inline uint32 GetTypeHash(const FUpdateConnector& Value)
	{
		return HashCombineFast(GetTypeHash(Value.UpdateNode), GetTypeHash(Value.Object));
	}

	FUpdateNodeBase* UpdateNode = nullptr;
	TWeakObjectPtr<UObject>		Object;
	// Generation of UpdateNode's pool slot when this connector was created (see IsActive)
	uint32						SerialNumber = 0;
};

/**
 * A non-owning copy of a connector, for bookkeeping that may outlive the node: the same handle, but its destructor
 * resets silently instead of ensuring. Check IsActive before acting on one.
 */
struct FUpdateConnectorWeak : public FUpdateConnector
{	
	~FUpdateConnectorWeak()
	{
		Reset(); // avoid the check
	}

	FUpdateConnectorWeak(FUpdateNodeBase& Node, UObject* InObject = nullptr)
		: FUpdateConnector(Node, InObject)
	{
	}

	FUpdateConnectorWeak(const FUpdateConnector& Other)
		: FUpdateConnector(Other)
	{
	}

	FUpdateConnectorWeak()
	{
	}
};

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/WeakObjectPtr.h"

struct FUpdateNodeBase;
struct FUpdateConnector;
namespace verse{ class execution_subscription; }

struct FUpdateConnectorRef
{
	FUpdateConnectorRef(FUpdateConnector& InConnector)
	{
		Connector = &InConnector;
	}

	operator FUpdateConnector& ()
	{
		return *Connector;
	}

	operator const FUpdateConnector& () const 
	{
		return *Connector;
	}
	

private:

	friend FUpdateConnector;
	FUpdateConnector* Connector;
};

struct FUpdateConnector
{
	FUpdateConnector() = default;

	FUpdateConnector(const FUpdateConnector& Other)
		: UpdateNode(Other.UpdateNode), Object(Other.Object)
	{
	}

	FUpdateConnector(FUpdateConnector&& Other)
		: UpdateNode(Other.UpdateNode), Object(Other.Object)
	{		
		Other.Reset();
	}

	FUpdateConnector& operator= (FUpdateConnector&& Other)
	{
		if (this != &Other)
		{
			UpdateNode = Other.UpdateNode;
			Object = Other.Object;
			Other.Reset();
		}
		return *this;
	}
	
	FUpdateConnector& operator= (const FUpdateConnector& Other)
	{
		UpdateNode = Other.UpdateNode;
		Object = Other.Object;
		return *this;
	}

	bool IsConnected() const
	{
		return UpdateNode != nullptr;
	}

	~FUpdateConnector()
	{
		//@todo-ec: Decide if we validate it's been successfully disconnected or if we auto-disconnect here
		// During engine exit it is impossible to access the execution manager to unregister. Allow a connection during shutdown.
		ensureAlwaysMsgf(!IsConnected() || IsEngineExitRequested(), TEXT("A connector or a subscription is being destory but it is still connected!"));
	}	
		
	bool operator== (const FUpdateConnector& Other) const	
	{
		return UpdateNode == Other.UpdateNode &&
			   Object == Other.Object;
	}


protected:

	FUpdateConnector(FUpdateNodeBase& Node, UObject* InObject = nullptr)
		: UpdateNode(&Node), Object(InObject)
	{
	}

	void Reset()
	{
		UpdateNode = nullptr;
		Object.Reset();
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
};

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

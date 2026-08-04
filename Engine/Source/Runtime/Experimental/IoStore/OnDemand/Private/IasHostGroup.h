// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/CriticalSection.h"
#include "IO/IoStatus.h"
#include "OnDemandBackendStatus.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

namespace UE::IoStore
{

class FOnDemandHostGroup;

class FIASHostGroup final
{
	struct FImpl;
	using FSharedImpl = TSharedPtr<FImpl, ESPMode::ThreadSafe>;

public:
	/** Creates a host group the provided urls and test path. */
	static TIoStatusOr<FIASHostGroup> Create(FName Name, TConstArrayView<FAnsiString> HostUrls, FAnsiStringView TestPath);

	FIASHostGroup();
	~FIASHostGroup() = default;

	FName GetName() const;
	const FAnsiString& GetTestPath() const;

	bool IsResolved() const;
	bool IsConnected() const;

	void Connect(int32 HostIndex);
	bool Disconnect();

	enum class EReconnectionResult : uint8
	{
		AlreadyConnected = 0,
		Reconnected,
		FailedToConnect,
	};

	EReconnectionResult AttemptReconnection(bool bForce, uint32 TimeoutMs, std::atomic_bool& CancellationToken);

	void OnSuccessfulResponse();
	bool OnFailedResponse();

	FAnsiStringView GetPrimaryHostUrl() const;
	int32 GetPrimaryHostIndex() const;

	const FOnDemandHostGroup& GetUnderlyingHostGroup() const;

	TConstArrayView<FAnsiString> GetHostUrls() const;
private:
	friend class FHostGroupManager;
	FIASHostGroup(FSharedImpl&& Impl);

	void SetPrimaryHost(int32 Index) const;
	void TrySetTestPath(FAnsiStringView TestPath);

	FSharedImpl Impl;
};

class FHostGroupManager final
{
	FHostGroupManager() = default;
	~FHostGroupManager() = default;

public:
	DECLARE_TS_MULTICAST_DELEGATE(FOnHostGroupDisconnectedDelegate);

	static FHostGroupManager& Get(); 

	// TODO: Note that currently we have no way to remove FIASHostGroups

	enum class ERegisterResult : uint8
	{
		/** A new host group was created and registered. */
		Created = 0,
		/** A host group using the same name was already registered, no new host group was created. */
		AlreadyRegistered,
	};

	struct FRegisterResult
	{
		FIASHostGroup HostGroup;
		ERegisterResult Result = ERegisterResult::Created;
	};

	/**
	 * Registers and returns a host group with the given urls and test path. If a hostgroup with that name
	 * already exists then the pre-existing one will be returned instead.
	 */
	TIoStatusOr<FRegisterResult> Register(FName Name, TConstArrayView<FAnsiString> HostUrls, FAnsiStringView TestPath);

	FIASHostGroup Find(FName Name);
	void TrySetTestPath(FName Name, FAnsiStringView TestPath);

	/** Returns true if we have tried to resolve at least one hostgroup and false if there are currently no hostgroups */
	bool ResolveInitialConnection(uint32 TimeoutMs, std::atomic_bool& CancellationToken);

	/** Returns the number of registered host groups. */
	int32 GetNumHostGroups() const
	{
		return HostGroups.Num();
	}

	void ForEachHostGroup(TFunctionRef<void (const FIASHostGroup&)> Callback) const;

	void Tick(uint32 TimeoutMs, std::atomic_bool& CancellationToken);

	void DisconnectAll(); 
	uint32 GetNumDisconnctedHosts() const;

	FOnHostGroupDisconnectedDelegate& OnHostGroupDisconncted()
	{
		return HostGroupDisconnectedDelegate;
	}

private:

	FIASHostGroup* FindInternal(FName Name);

	TArray<FIASHostGroup> HostGroups;

	FOnHostGroupDisconnectedDelegate HostGroupDisconnectedDelegate;

	mutable FRWLock Mutex;
};

} //namespace UE::IoStore

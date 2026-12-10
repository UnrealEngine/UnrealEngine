// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/TimerHandle.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"

class FTimerManager;

class FTimerManagerMigrationAccessor
{
public:
	static ENGINE_API void Serialize(FTimerManager& TimerManager, FArchive& Ar, UObject* MigrationOwner, const FTimerHandle& LocalHandle);
	static ENGINE_API void PostMigrate(FTimerManager& TimerManager, const struct FUObjectMigrationContext& MigrationContext, UObject* MigrationOwner, FTimerHandle& LocalHandle, TDelegate<void(), FNotThreadSafeNotCheckedDelegateUserPolicy> const& Delegate);
};

class FTimerManagerMigrationStats
{
public:
	static void PrintToLog(const FTimerManager& TimerManager);
};

struct FSerializedRemoteTimer
{
	struct FTimerDataSnapshot
	{
		uint8 Status = 0;	// Stores the value of ETimerStatus
		double Rate = 0.0f;
		bool bLoop = false;
		bool bMaxOncePerFrame = false;
	};

	/** 
	 * The timer handle on the server that currently owns the handle.
	 */
	FTimerHandle OwnerHandle;

	/** 
	 * The timer handle on the server that sent this serialized data.
	 */
	FTimerHandle RemoteHandle;
	
	/** 
	 * The timer remaining on the handle.
	 */
	double TimeRemaining = 0.0f;

	/** 
	 * A snapshot of data from FTimerData.
	 */
	FTimerDataSnapshot TimerData;

	friend FArchive& operator<<(FArchive& Ar, FSerializedRemoteTimer& SerializedRemoteTimer)
	{
		Ar << SerializedRemoteTimer.TimerData.Status;
		Ar << SerializedRemoteTimer.TimerData.Rate;
		Ar << SerializedRemoteTimer.TimerData.bLoop;
		Ar << SerializedRemoteTimer.TimerData.bMaxOncePerFrame;
		Ar << SerializedRemoteTimer.TimeRemaining;
		Ar << SerializedRemoteTimer.OwnerHandle;
		Ar << SerializedRemoteTimer.RemoteHandle;
		return Ar;
	}
};

/**
 * This class is responsible for migrating timers, associated with a UObject, between servers.
 */
class FTimerManagerMigration
{
public:
	FTimerManagerMigration(FTimerManager* InTimerManager);
	
	/** 
	 * Serialize all the data required to migrate a timer between servers.
	 *
	* MigrationOwner is the UObject that serializes and migrates the timer handles (i.e. the caller of TimerSerialize()).
	 * 
	 * Should be called from UObject::Serialize() and won't make any changes to the timer manager.
	 */
	void TimerSerialize(FArchive& Ar, UObject* MigrationOwner, const FTimerHandle& LocalHandle);

	/** 
	 * Perform any post migration logic on a serialized timer.
	 *
	* MigrationOwner is the UObject that serializes and migrates the timer handles (i.e. the caller of TimerPostMigrate()).
	 *
	 * Should be called from UObject::PostMigrate() and in the same order as the calls to TimerSerialize() for that same owner.
	 */
	void TimerPostMigrate(const struct FUObjectMigrationContext& MigrationContext, UObject* MigrationOwner, FTimerHandle& LocalHandle, TDelegate<void(), FNotThreadSafeNotCheckedDelegateUserPolicy> const& Delegate);

	/** 
	 * Hooks into FTimerManager public functions that need specific behavior for borrowed timers.
	 *
	 * These functions will return true if the timer represented by the timer handle is borrowed
	 * and the corresponding functions in FTimerManager should return immediately.
	 */
	bool BorrowedSetTimer(const void* MigrationOwner, FTimerHandle& OutHandle, const float Rate, const struct FTimerManagerTimerParameters& Parameters);
	bool BorrowedPauseTimer(const FTimerHandle LocalHandle);
	bool BorrowedUnPauseTimer(const FTimerHandle LocalHandle);
	bool BorrowedClearTimer(const FTimerHandle LocalHandle);
	void BorrowedClearAllTimers(const void* MigrationOwner);

private:
	
	/**
	 * Functions to handle timers migrating away from the local server.
	 */
	void ProcessRemoteTimerHandle_Send_Loan(const void* MigrationOwner, const FTimerHandle LocalHandle, const FSerializedRemoteTimer& SerializedRemoteTimer);
	void ProcessRemoteTimerHandle_Send_ReturnBorrowed(const void* MigrationOwner, const FTimerHandle LocalHandle);
	void ProcessRemoteTimerHandle_Send_ReassignOwnership(const void* MigrationOwner, const FTimerHandle LocalHandle);
	void ProcessRemoteTimerHandle_Send_ReassignBorrowed(const void* MigrationOwner, const FTimerHandle LocalHandle);

	/**
	 * Functions to handle timers migrating to the local server.
	 *
	 * These functions must return the local handle that represents the timer on this server.
	 */
	FTimerHandle ProcessRemoteTimerHandle_Recv_Borrowed(const void* MigrationOwner, const FSerializedRemoteTimer& SerializedRemoteTimer);
	FTimerHandle ProcessRemoteTimerHandle_Recv_ReturnedLoan(const FSerializedRemoteTimer& SerializedRemoteTimer, TDelegate<void(), FNotThreadSafeNotCheckedDelegateUserPolicy> const& Delegate);
	FTimerHandle ProcessRemoteTimerHandle_Recv_AssignedOwnership(const FSerializedRemoteTimer& SerializedRemoteTimer, TDelegate<void(), FNotThreadSafeNotCheckedDelegateUserPolicy> const& Delegate);

	/**
	 * Register and deregister borrowed timers with internal data structures.
	 */
	void RegisterBorrowedTimer(const void* MigrationOwner, const FTimerHandle LocalHandle, const FTimerHandle OwnerHandle);
	void DeregisterBorrowedTimer(const void* MigrationOwner, const FTimerHandle LocalHandle);
		
	/** 
	 * Return true if this timer handle was borrowed from another server.
	 */
	bool IsBorrowedTimer(FTimerHandle LocalHandle);

	/**
	 * Return the owning timer handle for a local borrowed timer handle.
	 *
	 * The owning timer handle is the timer handle on the server that currently owns the handle.
	 *
	 * If the local handle is borrowed, this function returns true and populates OutOwnerHandle with the owning
	 * handle, otherwise it returns false and OutOwnerHandle remains unchanged.
	 */
	bool GetBorrowedTimerOwnerHandle(FTimerHandle LocalHandle, FTimerHandle& OutOwnerHandle);

	struct FTimerData* SetupTimerData(const FTimerHandle Handle, const FSerializedRemoteTimer& RemoteTimer);

	/**
	 * Put a received timer into the container its status belongs in, and take a departing one back out again.
	 *
	 * FTimerData::Status and the timer manager's active heap, paused set and pending set have to agree, because Tick
	 * trusts the status without revalidating it. SetupTimerData only writes the status, and RemoveTimer only frees the
	 * Timers slot, so a received timer is not usable until RegisterReceivedTimer has run, and a departing one leaves
	 * its handle behind in a container that outlives it unless UnregisterDepartingTimer runs first.
	 *
	 * Borrowed timers are deliberately absent from all three containers. They still pass through
	 * UnregisterDepartingTimer, where every branch is a no-op for a handle that was never registered.
	 */
	void RegisterReceivedTimer(const FTimerHandle LocalHandle, struct FTimerData& TimerData);
	void UnregisterDepartingTimer(const FTimerHandle LocalHandle, const struct FTimerData& TimerData);

	FTimerHandle CreateTempValidHandle(FTimerHandle LocalTimerHandle);

	friend FTimerManagerMigrationStats;

	FTimerManager* TimerManager;

	/** All timers serialized in and out of the server. */
	TMap<const void*, TArray<FSerializedRemoteTimer>> SerializedTimers;

	/** 
	 * All timers borrowed locally from a remote server mapped to the handle on the server that owns the timer.
	 *
	 * All timer handles are assumed to be valid.
	 */
	TMap<FTimerHandle, FTimerHandle> BorrowedTimers;
	
	/** 
	 * All valid timers borrowed from a remote server that were cleared.
	 *
	 * All timer handles are assumed to be valid.
	 */
	TSet<FTimerHandle> BorrowedObjectsToClear;
	
	/** 
	 * Map a borrowed object to all associated borrowed timers.
	 *
	 * All timer handles are assumed to be valid.
	 */
	TMap<const void*, TSet<FTimerHandle>> BorrowedObjectToTimers;

	/** 
	 * All of the borrowed objects that potentially have timers attached.
	 */
	TSet<const void*> BorrowedObjects;
};
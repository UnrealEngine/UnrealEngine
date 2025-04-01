// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/UniquePtr.h"
#include "UObject/RemoteExecutor.h"
#include "UObject/RemoteObjectTypes.h"

enum class EObjectMigrationSide : uint8
{
	/** We are receiving (migrating-in) an object */
	Receive,

	/** We are sending (migrating-out) an object */
	Send,
};

/**
* Possible types of migration that have happened when you have received an Object
*/
enum class EObjectMigrationRecvType : uint8
{
	Invalid,

	/** Received an object without changing ownership (implies it will be sent back to the server that owns it eventually) */
	Borrowed,

	/** We are receiving an Object we have previously loaned-out (we already own it) */
	ReturnedLoan,

	/** We received objects and must take ownership of the them (we have no choice) */
	AssignedOwnership
};
COREUOBJECT_API const TCHAR* ToString(EObjectMigrationRecvType Value);

/**
	* Possible types of migration that are happening when you are sending an Object
	*/
enum class EObjectMigrationSendType : uint8
{
	Invalid,

	/** Loaned-out an object while retaining ownership (implies we want this back, we still own it) */
	Loan,

	/** This borrowed object is being returned (sent back) to the server that loaned it out */
	ReturnBorrowed,

	/** Reassign objects to relinquish ownership and assign them to the destination server */
	ReassignOwnership
};
COREUOBJECT_API const TCHAR* ToString(EObjectMigrationSendType Value);

/** Structure that holds context for what we're intending to do during migration */
struct COREUOBJECT_API FUObjectMigrationContext
{
	/** The Object that is being migrated, it may not be the top-level UObject */
	FRemoteObjectId ObjectId;

	/** The ServerId on the other side of the migration */
	FRemoteServerId RemoteServerId;

	/** The (New) Owner of the ObjectId as a result of this migration */
	FRemoteServerId OwnerServerId;

	/** The Server that this Object's Physics reside on */
	FRemoteServerId PhysicsServerId;

	/** The RequestId that corresponds to this migration request */
	FRemoteTransactionId RequestId;

	/** Which side of the migration does this context apply to? Sending or Receiving? */
	EObjectMigrationSide MigrationSide;

	/** Whether this migration is part of a multi-server commit */
	bool bForMultiServerCommit = false;

	/** Are the values of this context valid? */
	bool IsValid() const;

	/**
	* During migration, figure out the role of the object being received
	*/
	EObjectMigrationRecvType GetObjectMigrationRecvType(const UObjectBase* Object) const;
	EObjectMigrationRecvType GetObjectMigrationRecvType(FRemoteObjectId ObjectId) const;

	/**
	* During migration, figure out the role of the object being sent
	*/
	EObjectMigrationSendType GetObjectMigrationSendType(const UObjectBase* Object) const;
	EObjectMigrationSendType GetObjectMigrationSendType(FRemoteObjectId ObjectId) const;
};

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Serialization/BasePackageWriter.h"
#include "Serialization/PackageStore.h"

class IPackageStoreWriter;
class FZenStoreWriter;

namespace UE::PackageStoreWriter
{

/** Extra information stored in the oplog entry for a package that is not needed for staging the package. */
struct FOplogCookInfo
{
	struct FAttachment
	{
		const UTF8CHAR* Key;
		FIoHash Hash;
	};

	FName PackageName;
	TArray<FAttachment> Attachments;
	bool bUpToDate = false;
};

/**
 * Package commit event arguments
 */
struct FCommitEventArgs
{
	FName PlatformName;
	FName PackageName;
	TArray<UE::PackageWriter::FAdditionalFileInfo> AdditionalFiles;
	/** Backpointer, non-null during OnCommit, to the PackageWriter sending the event, provides TryReadEntry. */
	IPackageStoreWriter* PackageWriter = nullptr;
	bool bPackageCommitted = false;
};

} // namespace UE::PackageStoreWriter

class IPackageStoreWriter : public FBaseCookedPackageWriter
{
public:
	/** Identify as a member of this interface from the ICookedPackageWriter api. */
	virtual IPackageStoreWriter* AsPackageStoreWriter() override
	{
		return this;
	}

	/** Downcast function for IPackageStoreWriter that is of class FZenStoreWriter. */
	virtual FZenStoreWriter* AsZenStoreWriter()
	{
		return nullptr;
	}

	using FOplogCookInfo = UE::PackageStoreWriter::FOplogCookInfo;

	/**
	 * Returns all cooked package store entries. The Reader callback is executed inside the PackageStoreWriter's lock;
	 * it must not call any other functions on the PackageStoreWriter.
	 */
	virtual void GetEntries(TFunction<void(TArrayView<const FPackageStoreEntryResource>, TArrayView<const FOplogCookInfo>)>&& Reader) override = 0;

	/**
	 * View the locally stored data for a single package that is present in the oplog. The Reader callback is executed inside
	 * the PackageStoreWriter's lock; it must not call any other functions on the PackageStoreWriter. Returns true if the package is
	 * found and the Reader was called, otherwise returns false.
	 */
	virtual bool TryReadEntry(FName PackageName,
		TFunctionRef<void(const FPackageStoreEntryResource& Entry, const FOplogCookInfo& CookInfo)> Reader) = 0;

	/**
	 * For MultiprocessCook, record a package that was committed to the oplog by a different process, so that queries
	 * about it that used cached data - TryReadEntry, GetCommitStatus, GetOplogAttachments - are correct.
	 *
	 * CookInfo.Attachments[].Key must come from FZenStoreHttpClient::FindOrAddAttachmentId, not an arbitrary pointer.
	 */
	virtual void AddCommittedEntryFromOtherProcess(FPackageStoreEntryResource&& Entry, FOplogCookInfo&& CookInfo) = 0;

	struct FEntryCreatedEventArgs
	{
		FName PlatformName;
		const FPackageStoreEntryResource& Entry;
	};

	DECLARE_TS_MULTICAST_DELEGATE_OneParam(FEntryCreatedEvent, const FEntryCreatedEventArgs&);
	virtual FEntryCreatedEvent& OnEntryCreated() = 0;

	using FCommitEventArgs = UE::PackageStoreWriter::FCommitEventArgs;

	/**
	 * Broadcasted after a package has been committed, i.e cooked.
	 */
	DECLARE_TS_MULTICAST_DELEGATE_OneParam(FCommitEvent, const FCommitEventArgs&);
	virtual FCommitEvent& OnCommit() = 0;

	struct FMarkUpToDateEventArgs
	{
		FName PlatformName;
		TArray<int32> PackageIndexes;
		TArrayView<const FPackageStoreEntryResource> Entries;
		TArrayView<const FOplogCookInfo> CookInfos;
		TArray<FAdditionalFileInfo> AdditionalFiles;
	};
	/**
	 * Broadcasted after a set of packages have been found to be up to date.
	 */
	DECLARE_TS_MULTICAST_DELEGATE_OneParam(FMarkUpToDateEvent, const FMarkUpToDateEventArgs&);
	virtual FMarkUpToDateEvent& OnMarkUpToDate() = 0;
};
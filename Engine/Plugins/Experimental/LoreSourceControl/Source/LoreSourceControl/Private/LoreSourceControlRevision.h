// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ISourceControlRevision.h"

class FLoreSourceControlRevision : public ISourceControlRevision
{
public:

	FLoreSourceControlRevision();
	virtual ~FLoreSourceControlRevision() = default;

	/** ISourceControlRevision interface */
	virtual bool Get( FString& InOutFilename, EConcurrency::Type InConcurrency = EConcurrency::Synchronous) const override;
	virtual bool GetAnnotated( TArray<FAnnotationLine>& OutLines ) const override;
	virtual bool GetAnnotated( FString& InOutFilename ) const override;
	virtual const FString& GetFilename() const override;
	virtual int32 GetRevisionNumber() const override;
	virtual const FString& GetRevision() const override;
	virtual const FString& GetDescription() const override;
	virtual const FString& GetUserName() const override;
	virtual const FString& GetClientSpec() const override;
	virtual const FString& GetAction() const override;
	virtual TSharedPtr<ISourceControlRevision, ESPMode::ThreadSafe> GetBranchSource() const override;
	virtual const FDateTime& GetDate() const override;
	virtual int32 GetCheckInIdentifier() const override;
	virtual int32 GetFileSize() const override;

public:

	/** The local filename the this revision refers to */
	FString FileName;

	/** The action (edit, add etc.) that was performed for at this revision */
	FString FileAction;

	/** The size of the asset for this revision */
	uint64 FileSize;

	/** The repository the revision belongs to, which for a file inside a link is the linked repository */
	FString RepositoryId;

	/** The revision id of this file */
	FString RevisionId;

	/** The revision number of this file */
	uint64 RevisionNumber;

	/** The description of this revision */
	FString RevisionMessage;

	/** The user that made the change for this revision */
	FString RevisionCreatedBy;

	/** The user that committed the change for this revision */
	FString RevisionCommittedBy;

	/** The user that merged the change for this revision */
	FString RevisionMergedBy;

	/** The date of this revision */
	FDateTime RevisionCreatedAt;

	/** The parent id of the revision */
	FString ParentIdSelf;

	/** The parent merge id of the revision */
	FString ParentIdMerge;
};

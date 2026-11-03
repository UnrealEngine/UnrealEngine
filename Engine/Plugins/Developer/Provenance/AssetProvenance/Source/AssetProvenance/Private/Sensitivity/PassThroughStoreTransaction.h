// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Sensitivity/Interface/ISensitiveDataStoreTransaction.h"

namespace UE::AssetProvenance::Sensitivity
{
class ISensitiveDataWriter;

/** The transaction of a writer without transactions: stores straight away, and commits or cancels nothing. */
class FPassThroughStoreTransaction : public ISensitiveDataStoreTransaction
{
public:

	explicit FPassThroughStoreTransaction(ISensitiveDataWriter& InWriter UE_LIFETIMEBOUND);

	//~ Begin ISensitiveDataStoreTransaction Interface
	virtual TFuture<TValueOrError<FSensitiveRecordUrls, FSensitiveDataStoreError>> Store(FSensitiveDataRecords InData) override;
	virtual TFuture<TValueOrError<void, FSensitiveDataStoreError>> Commit() override;
	virtual TFuture<TValueOrError<void, FSensitiveDataStoreError>> Cancel() override;
	virtual bool CanCancel() const override { return false; }
	//~ End ISensitiveDataStoreTransaction Interface

private:

	/** Outlives this transaction, per ISensitiveDataWriter::CreateStoreTransaction. */
	ISensitiveDataWriter& Writer;
};
}

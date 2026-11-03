// Copyright Epic Games, Inc. All Rights Reserved.

#include "Sensitivity/PassThroughStoreTransaction.h"

#include "Sensitivity/Interface/ISensitiveDataWriter.h"

namespace UE::AssetProvenance::Sensitivity
{
FPassThroughStoreTransaction::FPassThroughStoreTransaction(ISensitiveDataWriter& InWriter)
	: Writer(InWriter)
{}

TFuture<TValueOrError<FSensitiveRecordUrls, FSensitiveDataStoreError>> FPassThroughStoreTransaction::Store(FSensitiveDataRecords InData)
{
	return Writer.Store(MoveTemp(InData));
}

TFuture<TValueOrError<void, FSensitiveDataStoreError>> FPassThroughStoreTransaction::Commit()
{
	return MakeFulfilledPromise<TValueOrError<void, FSensitiveDataStoreError>>(MakeValue()).GetFuture();
}

TFuture<TValueOrError<void, FSensitiveDataStoreError>> FPassThroughStoreTransaction::Cancel()
{
	return MakeFulfilledPromise<TValueOrError<void, FSensitiveDataStoreError>>(MakeValue()).GetFuture();
}
}

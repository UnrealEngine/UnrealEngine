// Copyright Epic Games, Inc. All Rights Reserved.

#include "Sensitivity/Interface/ISensitiveDataWriter.h"

#include "Sensitivity/PassThroughStoreTransaction.h"

namespace UE::AssetProvenance::Sensitivity
{
TUniquePtr<ISensitiveDataStoreTransaction> ISensitiveDataWriter::CreateStoreTransaction()
{
	return MakeUnique<FPassThroughStoreTransaction>(*this);
}
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Sensitivity/Data/Salt.h"

#include "HAL/UnrealMemory.h"
#include "Sensitivity/SaltGenerationUtils.h"

namespace UE::AssetProvenance::Sensitivity
{
TOptional<FSalt> FSalt::Generate()
{
	const TUniquePtr<FEncryptionContext> Context = SaltGenerationUtils::CreateContext();
	return Context ? SaltGenerationUtils::Generate(*Context) : TOptional<FSalt>();
}

TOptional<FSalt> FSalt::FromBytes(TConstArrayView<uint8> InBytes)
{
	if (InBytes.Num() != NumBytes)
	{
		return {};
	}

	FSalt Salt;
	FMemory::Memcpy(Salt.Bytes.GetData(), InBytes.GetData(), NumBytes);
	return Salt;
}
}

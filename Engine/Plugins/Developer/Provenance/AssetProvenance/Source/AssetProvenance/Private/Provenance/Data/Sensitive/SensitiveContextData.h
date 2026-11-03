// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "SensitiveContextData.generated.h"

/**
 * What the asset level embeds as FSensitivitySignArgs::ContextData, so that its retriever can find the storage service
 * again. The only context data that retriever reads.
 */
USTRUCT()
struct FAssetProvenance_SensitiveContextData
{
	GENERATED_BODY()

	/** The name the storage service was registered under. Looked up again when reading. */
	UPROPERTY()
	FName Service;

	/** Returned by ISensitiveDataWriter::GetServiceData; passed back to ISensitiveDataStorageService::OpenSensitiveDataReader. */
	UPROPERTY()
	FInstancedStruct ServiceData;
};

namespace UE::AssetProvenance
{
using FSensitiveContextData = FAssetProvenance_SensitiveContextData;
}

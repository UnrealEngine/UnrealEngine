// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureManagerExtractionConfig.h"
#include "CaptureManagerTakeMetadata.h"

#define UE_API CAPTUREMETADATAEXTRACTION_API

namespace UE::CaptureManager
{

class FStopToken;

enum class ETakeArchiveExtractionError : uint8
{
	MetadataFileNotFound,
	MetadataFormatNotRecognized,
	Canceled,
};

// Media probing is best-effort; failure leaves optional metadata unset.
//
// A canceled extraction returns ETakeArchiveExtractionError::Canceled rather than
// incomplete metadata. Pass nullptr to disable cancellation.
UE_API TValueOrError<FTakeMetadata, ETakeArchiveExtractionError> ExtractTakeArchiveMetadata(const FString& InMetadataFilePath, const FExtractionConfig& InConfig, const FStopToken* InStopToken = nullptr);

} // namespace UE::CaptureManager

#undef UE_API

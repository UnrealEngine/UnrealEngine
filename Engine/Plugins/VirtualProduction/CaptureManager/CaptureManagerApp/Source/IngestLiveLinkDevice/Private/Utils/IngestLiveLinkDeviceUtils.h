// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureCommunicationManagerModule.h"
#include "CaptureManagerTakeMetadata.h"
#include "Ingest/IngestCapability_Options.h"
#include "MediaSample.h"

namespace UE::CaptureManager::Private
{

TSharedRef<FCommunicationManager> GetCommunicationManager();
EMediaTexturePixelFormat ConvertPixelFormat(EIngestCapability_ImagePixelFormat InImagePixelFormat);
EMediaOrientation ConvertImageRotation(EIngestCapability_ImageRotation InImageRotation);
FString ErrorOriginToString(FTakeMetadataParserError::EOrigin InOrigin);

}
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Misc/Optional.h"
#include "Provenance/Interface/Asset/EUnstorableSensitiveDataOutcome.h"

namespace UE::AssetProvenance
{
enum class ECaptureAsIngredientErrorCode : uint8;
enum class ECaptureAsIngredientUnrealAssetErrorCode : uint8;
enum class ESignAndEmbedErrorCode : uint8;
enum class ESignAndEmbedToWithSettingsErrorCode : uint8;
enum class ESignAndEmbedUnrealAssetErrorCode : uint8;
enum class ESignToSidecarErrorCode : uint8;
enum class ESignToSidecarWithSettingsErrorCode : uint8;
enum class ESignToSidecarUnrealAssetErrorCode : uint8;
enum class ESignUnrealAssetErrorCode : uint8;
enum class ESensitiveSigningError : uint8;
enum class ESensitiveProvenanceRetrievalErrorCode : uint8;
}

namespace UE::AssetProvenance::Sensitivity
{
enum class ESensitiveDataRetrievalErrorCode : uint8;
}

namespace UE::AssetProvenance::ErrorCodeUtils
{
ECaptureAsIngredientUnrealAssetErrorCode ToCaptureAsIngredientUnrealAssetErrorCode(ECaptureAsIngredientErrorCode InErrorCode);

/** For a capture that had to sign first: passes on the sensitive-data codes, and reports every other failure as GenericError. */
ECaptureAsIngredientUnrealAssetErrorCode ToCaptureAsIngredientUnrealAssetErrorCode(ESignUnrealAssetErrorCode InErrorCode);

/** NothingToSign and SourceControlRefused become GenericError: SignAndEmbedTo never returns them. */
ESignAndEmbedToWithSettingsErrorCode ToSignAndEmbedToWithSettingsErrorCode(ESignAndEmbedErrorCode InErrorCode);
ESignAndEmbedToWithSettingsErrorCode ToSignAndEmbedToWithSettingsErrorCode(ESensitiveSigningError InError);
ESignToSidecarWithSettingsErrorCode ToSignToSidecarWithSettingsErrorCode(ESignToSidecarErrorCode InErrorCode);
ESignToSidecarWithSettingsErrorCode ToSignToSidecarWithSettingsErrorCode(ESensitiveSigningError InError);

ESignAndEmbedUnrealAssetErrorCode ToSignAndEmbedUnrealAssetErrorCode(ESignAndEmbedToWithSettingsErrorCode InErrorCode);
ESignToSidecarUnrealAssetErrorCode ToSignToSidecarUnrealAssetErrorCode(ESignToSidecarWithSettingsErrorCode InErrorCode);
ESignUnrealAssetErrorCode ToSignUnrealAssetErrorCode(ESignAndEmbedErrorCode InErrorCode);
ESignUnrealAssetErrorCode ToSignUnrealAssetErrorCode(ESensitiveSigningError InError);

/** @return What to report for an asset not signed because of InError, or unset when its sensitive data is not the reason. */
TOptional<EUnstorableSensitiveDataOutcome> ToUnstorableSensitiveDataOutcome(ESensitiveSigningError InError);
/** @see ToUnstorableSensitiveDataOutcome(ESensitiveSigningError) */
TOptional<EUnstorableSensitiveDataOutcome> ToUnstorableSensitiveDataOutcome(ESignAndEmbedToWithSettingsErrorCode InErrorCode);
/** @see ToUnstorableSensitiveDataOutcome(ESensitiveSigningError) */
TOptional<EUnstorableSensitiveDataOutcome> ToUnstorableSensitiveDataOutcome(ESignToSidecarWithSettingsErrorCode InErrorCode);

ESensitiveProvenanceRetrievalErrorCode ToSensitiveProvenanceRetrievalErrorCode(Sensitivity::ESensitiveDataRetrievalErrorCode InErrorCode);
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Utils/ErrorCodeUtils.h"

#include "Misc/AssertionMacros.h"
#include "Provenance/Errors/CaptureAsIngredientError.h"
#include "Provenance/Errors/CaptureAsIngredientUnrealAssetError.h"
#include "Provenance/Errors/SensitiveProvenanceRetrievalError.h"
#include "Provenance/Errors/SignAndEmbedError.h"
#include "Provenance/Errors/SignAndEmbedToWithSettingsError.h"
#include "Provenance/Errors/SignAndEmbedUnrealAssetError.h"
#include "Provenance/Errors/SignToSidecarError.h"
#include "Provenance/Errors/SignToSidecarWithSettingsError.h"
#include "Provenance/Errors/SignToSidecarUnrealAssetError.h"
#include "Provenance/Errors/SignUnrealAssetError.h"
#include "Provenance/Sensitive/ESensitiveSigningError.h"
#include "Sensitivity/Errors/SensitiveDataRetrievalError.h"

namespace UE::AssetProvenance::ErrorCodeUtils
{
ECaptureAsIngredientUnrealAssetErrorCode ToCaptureAsIngredientUnrealAssetErrorCode(ECaptureAsIngredientErrorCode InErrorCode)
{
	static_assert(static_cast<int32>(ECaptureAsIngredientErrorCode::Count) == 2, "ECaptureAsIngredientErrorCode gained a value; handle it below.");
	switch (InErrorCode)
	{
	case ECaptureAsIngredientErrorCode::NeedsManifest:
		return ECaptureAsIngredientUnrealAssetErrorCode::NeedsManifest;
	case ECaptureAsIngredientErrorCode::GenericError:
		return ECaptureAsIngredientUnrealAssetErrorCode::GenericError;
	default:
		checkNoEntry();
		return ECaptureAsIngredientUnrealAssetErrorCode::GenericError;
	}
}

ECaptureAsIngredientUnrealAssetErrorCode ToCaptureAsIngredientUnrealAssetErrorCode(ESignUnrealAssetErrorCode InErrorCode)
{
	static_assert(static_cast<int32>(ESignUnrealAssetErrorCode::Count) == 12, "ESignUnrealAssetErrorCode gained a value; handle it below.");
	switch (InErrorCode)
	{
	case ESignUnrealAssetErrorCode::SensitiveDataNotStorable:
		return ECaptureAsIngredientUnrealAssetErrorCode::SensitiveDataNotStorable;
	case ESignUnrealAssetErrorCode::SensitiveDataServiceNotRegistered:
		return ECaptureAsIngredientUnrealAssetErrorCode::SensitiveDataServiceNotRegistered;
	case ESignUnrealAssetErrorCode::SensitiveDataStoreFailed:
		return ECaptureAsIngredientUnrealAssetErrorCode::SensitiveDataStoreFailed;
	case ESignUnrealAssetErrorCode::SensitiveDataStale:
		return ECaptureAsIngredientUnrealAssetErrorCode::SensitiveDataStale;
	case ESignUnrealAssetErrorCode::SensitiveDataRecordMissing:
		return ECaptureAsIngredientUnrealAssetErrorCode::SensitiveDataRecordMissing;
	case ESignUnrealAssetErrorCode::NoProvenance:
	case ESignUnrealAssetErrorCode::NothingToSign:
	case ESignUnrealAssetErrorCode::SigningNotConfigured:
	case ESignUnrealAssetErrorCode::IoError:
	case ESignUnrealAssetErrorCode::SourceControlRefused:
	case ESignUnrealAssetErrorCode::GenericError:
	case ESignUnrealAssetErrorCode::Stale:
		// GenericError rather than NeedsManifest: there is a manifest, and signing it is what went wrong.
		return ECaptureAsIngredientUnrealAssetErrorCode::GenericError;
	default:
		checkNoEntry();
		return ECaptureAsIngredientUnrealAssetErrorCode::GenericError;
	}
}

ESignAndEmbedToWithSettingsErrorCode ToSignAndEmbedToWithSettingsErrorCode(ESignAndEmbedErrorCode InErrorCode)
{
	static_assert(static_cast<int32>(ESignAndEmbedErrorCode::Count) == 9, "ESignAndEmbedErrorCode gained a value; handle it below.");
	switch (InErrorCode)
	{
	case ESignAndEmbedErrorCode::NoProvenance:
		return ESignAndEmbedToWithSettingsErrorCode::NoProvenance;
	case ESignAndEmbedErrorCode::SigningNotConfigured:
		return ESignAndEmbedToWithSettingsErrorCode::SigningNotConfigured;
	case ESignAndEmbedErrorCode::IoError:
		return ESignAndEmbedToWithSettingsErrorCode::IoError;
	case ESignAndEmbedErrorCode::SensitiveDataNotStorable:
		return ESignAndEmbedToWithSettingsErrorCode::SensitiveDataNotStorable;
	case ESignAndEmbedErrorCode::SensitiveDataStale:
		return ESignAndEmbedToWithSettingsErrorCode::SensitiveDataStale;
	case ESignAndEmbedErrorCode::SensitiveDataRecordMissing:
		return ESignAndEmbedToWithSettingsErrorCode::SensitiveDataRecordMissing;
	case ESignAndEmbedErrorCode::NothingToSign:
		[[fallthrough]];
	case ESignAndEmbedErrorCode::SourceControlRefused:
		[[fallthrough]];
	case ESignAndEmbedErrorCode::GenericError:
		return ESignAndEmbedToWithSettingsErrorCode::GenericError;
	default:
		checkNoEntry();
		return ESignAndEmbedToWithSettingsErrorCode::GenericError;
	}
}

ESignAndEmbedToWithSettingsErrorCode ToSignAndEmbedToWithSettingsErrorCode(ESensitiveSigningError InError)
{
	static_assert(static_cast<int32>(ESensitiveSigningError::Count) == 4, "ESensitiveSigningError gained a value; handle it below.");
	switch (InError)
	{
	case ESensitiveSigningError::NotStorable:
		return ESignAndEmbedToWithSettingsErrorCode::SensitiveDataNotStorable;
	case ESensitiveSigningError::ServiceNotRegistered:
		return ESignAndEmbedToWithSettingsErrorCode::SensitiveDataServiceNotRegistered;
	case ESensitiveSigningError::StoreFailed:
		return ESignAndEmbedToWithSettingsErrorCode::SensitiveDataStoreFailed;
	case ESensitiveSigningError::SaltUnavailable:
		return ESignAndEmbedToWithSettingsErrorCode::GenericError;
	default:
		checkNoEntry();
		return ESignAndEmbedToWithSettingsErrorCode::GenericError;
	}
}

ESignToSidecarWithSettingsErrorCode ToSignToSidecarWithSettingsErrorCode(ESignToSidecarErrorCode InErrorCode)
{
	static_assert(static_cast<int32>(ESignToSidecarErrorCode::Count) == 7, "ESignToSidecarErrorCode gained a value; handle it below.");
	switch (InErrorCode)
	{
	case ESignToSidecarErrorCode::NoProvenance:
		return ESignToSidecarWithSettingsErrorCode::NoProvenance;
	case ESignToSidecarErrorCode::SigningNotConfigured:
		return ESignToSidecarWithSettingsErrorCode::SigningNotConfigured;
	case ESignToSidecarErrorCode::IoError:
		return ESignToSidecarWithSettingsErrorCode::IoError;
	case ESignToSidecarErrorCode::SensitiveDataNotStorable:
		return ESignToSidecarWithSettingsErrorCode::SensitiveDataNotStorable;
	case ESignToSidecarErrorCode::SensitiveDataStale:
		return ESignToSidecarWithSettingsErrorCode::SensitiveDataStale;
	case ESignToSidecarErrorCode::SensitiveDataRecordMissing:
		return ESignToSidecarWithSettingsErrorCode::SensitiveDataRecordMissing;
	case ESignToSidecarErrorCode::GenericError:
		return ESignToSidecarWithSettingsErrorCode::GenericError;
	default:
		checkNoEntry();
		return ESignToSidecarWithSettingsErrorCode::GenericError;
	}
}

ESignToSidecarWithSettingsErrorCode ToSignToSidecarWithSettingsErrorCode(ESensitiveSigningError InError)
{
	static_assert(static_cast<int32>(ESensitiveSigningError::Count) == 4, "ESensitiveSigningError gained a value; handle it below.");
	switch (InError)
	{
	case ESensitiveSigningError::NotStorable:
		return ESignToSidecarWithSettingsErrorCode::SensitiveDataNotStorable;
	case ESensitiveSigningError::ServiceNotRegistered:
		return ESignToSidecarWithSettingsErrorCode::SensitiveDataServiceNotRegistered;
	case ESensitiveSigningError::StoreFailed:
		return ESignToSidecarWithSettingsErrorCode::SensitiveDataStoreFailed;
	case ESensitiveSigningError::SaltUnavailable:
		return ESignToSidecarWithSettingsErrorCode::GenericError;
	default:
		checkNoEntry();
		return ESignToSidecarWithSettingsErrorCode::GenericError;
	}
}

ESignAndEmbedUnrealAssetErrorCode ToSignAndEmbedUnrealAssetErrorCode(ESignAndEmbedToWithSettingsErrorCode InErrorCode)
{
	static_assert(static_cast<int32>(ESignAndEmbedToWithSettingsErrorCode::Count) == 9,
		"ESignAndEmbedToWithSettingsErrorCode gained a value; handle it below."
		);
	switch (InErrorCode)
	{
	case ESignAndEmbedToWithSettingsErrorCode::NoProvenance:
		return ESignAndEmbedUnrealAssetErrorCode::NoProvenance;
	case ESignAndEmbedToWithSettingsErrorCode::SigningNotConfigured:
		return ESignAndEmbedUnrealAssetErrorCode::SigningNotConfigured;
	case ESignAndEmbedToWithSettingsErrorCode::IoError:
		return ESignAndEmbedUnrealAssetErrorCode::IoError;
	case ESignAndEmbedToWithSettingsErrorCode::SensitiveDataNotStorable:
		return ESignAndEmbedUnrealAssetErrorCode::SensitiveDataNotStorable;
	case ESignAndEmbedToWithSettingsErrorCode::SensitiveDataServiceNotRegistered:
		return ESignAndEmbedUnrealAssetErrorCode::SensitiveDataServiceNotRegistered;
	case ESignAndEmbedToWithSettingsErrorCode::SensitiveDataStoreFailed:
		return ESignAndEmbedUnrealAssetErrorCode::SensitiveDataStoreFailed;
	case ESignAndEmbedToWithSettingsErrorCode::SensitiveDataStale:
		return ESignAndEmbedUnrealAssetErrorCode::SensitiveDataStale;
	case ESignAndEmbedToWithSettingsErrorCode::SensitiveDataRecordMissing:
		return ESignAndEmbedUnrealAssetErrorCode::SensitiveDataRecordMissing;
	case ESignAndEmbedToWithSettingsErrorCode::GenericError:
		return ESignAndEmbedUnrealAssetErrorCode::GenericError;
	default:
		checkNoEntry();
		return ESignAndEmbedUnrealAssetErrorCode::GenericError;
	}
}

ESignToSidecarUnrealAssetErrorCode ToSignToSidecarUnrealAssetErrorCode(ESignToSidecarWithSettingsErrorCode InErrorCode)
{
	static_assert(static_cast<int32>(ESignToSidecarWithSettingsErrorCode::Count) == 9,
		"ESignToSidecarWithSettingsErrorCode gained a value; handle it below."
		);
	switch (InErrorCode)
	{
	case ESignToSidecarWithSettingsErrorCode::NoProvenance:
		return ESignToSidecarUnrealAssetErrorCode::NoProvenance;
	case ESignToSidecarWithSettingsErrorCode::SigningNotConfigured:
		return ESignToSidecarUnrealAssetErrorCode::SigningNotConfigured;
	case ESignToSidecarWithSettingsErrorCode::IoError:
		return ESignToSidecarUnrealAssetErrorCode::IoError;
	case ESignToSidecarWithSettingsErrorCode::SensitiveDataNotStorable:
		return ESignToSidecarUnrealAssetErrorCode::SensitiveDataNotStorable;
	case ESignToSidecarWithSettingsErrorCode::SensitiveDataServiceNotRegistered:
		return ESignToSidecarUnrealAssetErrorCode::SensitiveDataServiceNotRegistered;
	case ESignToSidecarWithSettingsErrorCode::SensitiveDataStoreFailed:
		return ESignToSidecarUnrealAssetErrorCode::SensitiveDataStoreFailed;
	case ESignToSidecarWithSettingsErrorCode::SensitiveDataStale:
		return ESignToSidecarUnrealAssetErrorCode::SensitiveDataStale;
	case ESignToSidecarWithSettingsErrorCode::SensitiveDataRecordMissing:
		return ESignToSidecarUnrealAssetErrorCode::SensitiveDataRecordMissing;
	case ESignToSidecarWithSettingsErrorCode::GenericError:
		return ESignToSidecarUnrealAssetErrorCode::GenericError;
	default:
		checkNoEntry();
		return ESignToSidecarUnrealAssetErrorCode::GenericError;
	}
}

ESignUnrealAssetErrorCode ToSignUnrealAssetErrorCode(ESignAndEmbedErrorCode InErrorCode)
{
	static_assert(static_cast<int32>(ESignAndEmbedErrorCode::Count) == 9, "ESignAndEmbedErrorCode gained a value; handle it below.");
	switch (InErrorCode)
	{
	case ESignAndEmbedErrorCode::NoProvenance:
		return ESignUnrealAssetErrorCode::NoProvenance;
	case ESignAndEmbedErrorCode::NothingToSign:
		return ESignUnrealAssetErrorCode::NothingToSign;
	case ESignAndEmbedErrorCode::SigningNotConfigured:
		return ESignUnrealAssetErrorCode::SigningNotConfigured;
	case ESignAndEmbedErrorCode::IoError:
		return ESignUnrealAssetErrorCode::IoError;
	case ESignAndEmbedErrorCode::SourceControlRefused:
		return ESignUnrealAssetErrorCode::SourceControlRefused;
	case ESignAndEmbedErrorCode::SensitiveDataNotStorable:
		return ESignUnrealAssetErrorCode::SensitiveDataNotStorable;
	case ESignAndEmbedErrorCode::SensitiveDataStale:
		return ESignUnrealAssetErrorCode::SensitiveDataStale;
	case ESignAndEmbedErrorCode::SensitiveDataRecordMissing:
		return ESignUnrealAssetErrorCode::SensitiveDataRecordMissing;
	case ESignAndEmbedErrorCode::GenericError:
		return ESignUnrealAssetErrorCode::GenericError;
	default:
		checkNoEntry();
		return ESignUnrealAssetErrorCode::GenericError;
	}
}

ESignUnrealAssetErrorCode ToSignUnrealAssetErrorCode(ESensitiveSigningError InError)
{
	static_assert(static_cast<int32>(ESensitiveSigningError::Count) == 4, "ESensitiveSigningError gained a value; handle it below.");
	switch (InError)
	{
	case ESensitiveSigningError::NotStorable:
		return ESignUnrealAssetErrorCode::SensitiveDataNotStorable;
	case ESensitiveSigningError::ServiceNotRegistered:
		return ESignUnrealAssetErrorCode::SensitiveDataServiceNotRegistered;
	case ESensitiveSigningError::StoreFailed:
		return ESignUnrealAssetErrorCode::SensitiveDataStoreFailed;
	case ESensitiveSigningError::SaltUnavailable:
		return ESignUnrealAssetErrorCode::GenericError;
	default:
		checkNoEntry();
		return ESignUnrealAssetErrorCode::GenericError;
	}
}

TOptional<EUnstorableSensitiveDataOutcome> ToUnstorableSensitiveDataOutcome(ESensitiveSigningError InError)
{
	static_assert(static_cast<int32>(ESensitiveSigningError::Count) == 4, "ESensitiveSigningError gained a value; handle it below.");
	switch (InError)
	{
	case ESensitiveSigningError::NotStorable:
		return EUnstorableSensitiveDataOutcome::NotSigned;
	case ESensitiveSigningError::ServiceNotRegistered:
		return EUnstorableSensitiveDataOutcome::ServiceNotRegistered;
	case ESensitiveSigningError::StoreFailed:
		[[fallthrough]];
	case ESensitiveSigningError::SaltUnavailable:
		return {};
	default:
		checkNoEntry();
		return {};
	}
}

TOptional<EUnstorableSensitiveDataOutcome> ToUnstorableSensitiveDataOutcome(ESignAndEmbedToWithSettingsErrorCode InErrorCode)
{
	static_assert(static_cast<int32>(ESignAndEmbedToWithSettingsErrorCode::Count) == 9,
		"ESignAndEmbedToWithSettingsErrorCode gained a value; handle it below."
		);
	switch (InErrorCode)
	{
	case ESignAndEmbedToWithSettingsErrorCode::SensitiveDataNotStorable:
		return EUnstorableSensitiveDataOutcome::NotSigned;
	case ESignAndEmbedToWithSettingsErrorCode::SensitiveDataServiceNotRegistered:
		return EUnstorableSensitiveDataOutcome::ServiceNotRegistered;
	case ESignAndEmbedToWithSettingsErrorCode::NoProvenance:
		[[fallthrough]];
	case ESignAndEmbedToWithSettingsErrorCode::SigningNotConfigured:
		[[fallthrough]];
	case ESignAndEmbedToWithSettingsErrorCode::IoError:
		[[fallthrough]];
	case ESignAndEmbedToWithSettingsErrorCode::SensitiveDataStoreFailed:
		[[fallthrough]];
	case ESignAndEmbedToWithSettingsErrorCode::SensitiveDataStale:
		[[fallthrough]];
	case ESignAndEmbedToWithSettingsErrorCode::SensitiveDataRecordMissing:
		[[fallthrough]];
	case ESignAndEmbedToWithSettingsErrorCode::GenericError:
		return {};
	default:
		checkNoEntry();
		return {};
	}
}

TOptional<EUnstorableSensitiveDataOutcome> ToUnstorableSensitiveDataOutcome(ESignToSidecarWithSettingsErrorCode InErrorCode)
{
	static_assert(static_cast<int32>(ESignToSidecarWithSettingsErrorCode::Count) == 9,
		"ESignToSidecarWithSettingsErrorCode gained a value; handle it below."
		);
	switch (InErrorCode)
	{
	case ESignToSidecarWithSettingsErrorCode::SensitiveDataNotStorable:
		return EUnstorableSensitiveDataOutcome::NotSigned;
	case ESignToSidecarWithSettingsErrorCode::SensitiveDataServiceNotRegistered:
		return EUnstorableSensitiveDataOutcome::ServiceNotRegistered;
	case ESignToSidecarWithSettingsErrorCode::NoProvenance:
		[[fallthrough]];
	case ESignToSidecarWithSettingsErrorCode::SigningNotConfigured:
		[[fallthrough]];
	case ESignToSidecarWithSettingsErrorCode::IoError:
		[[fallthrough]];
	case ESignToSidecarWithSettingsErrorCode::SensitiveDataStoreFailed:
		[[fallthrough]];
	case ESignToSidecarWithSettingsErrorCode::SensitiveDataStale:
		[[fallthrough]];
	case ESignToSidecarWithSettingsErrorCode::SensitiveDataRecordMissing:
		[[fallthrough]];
	case ESignToSidecarWithSettingsErrorCode::GenericError:
		return {};
	default:
		checkNoEntry();
		return {};
	}
}

ESensitiveProvenanceRetrievalErrorCode ToSensitiveProvenanceRetrievalErrorCode(Sensitivity::ESensitiveDataRetrievalErrorCode InErrorCode)
{
	using Sensitivity::ESensitiveDataRetrievalErrorCode;

	static_assert(static_cast<int32>(ESensitiveDataRetrievalErrorCode::Count) == 4, "ESensitiveDataRetrievalErrorCode gained a value.");
	switch (InErrorCode)
	{
	case ESensitiveDataRetrievalErrorCode::NotFound:
		return ESensitiveProvenanceRetrievalErrorCode::NotFound;
	case ESensitiveDataRetrievalErrorCode::PermissionDenied:
		return ESensitiveProvenanceRetrievalErrorCode::PermissionDenied;
	case ESensitiveDataRetrievalErrorCode::Unavailable:
		return ESensitiveProvenanceRetrievalErrorCode::Unavailable;
	case ESensitiveDataRetrievalErrorCode::GenericError:
		return ESensitiveProvenanceRetrievalErrorCode::GenericError;
	default:
		checkNoEntry();
		return ESensitiveProvenanceRetrievalErrorCode::GenericError;
	}
}
}

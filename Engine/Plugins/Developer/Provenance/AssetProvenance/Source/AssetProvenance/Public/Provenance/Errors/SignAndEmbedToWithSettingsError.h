// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

namespace UE::AssetProvenance
{
enum class ESignAndEmbedToWithSettingsErrorCode : uint8
{
	/** There is no work-in-progress manifest to sign. */
	NoProvenance,

	/** The settings needed to sign are incomplete, or the credentials they point at could not be read. */
	SigningNotConfigured,

	/** One of the files could not be read or written. */
	IoError,

	/** The working manifest holds sensitive data, no storage service is configured, and the settings do not allow dropping it. */
	SensitiveDataNotStorable,

	/** The project settings name a storage service that is not registered. */
	SensitiveDataServiceNotRegistered,

	/** The storage service could not store or commit the sensitive data. Nothing was rolled forward. */
	SensitiveDataStoreFailed,

	/** The working manifest changed after its sensitive data was collected. */
	SensitiveDataStale,

	/** A sensitive value has no stored record. Nothing was signed. */
	SensitiveDataRecordMissing,

	/** Some otherwise unspecified error happened while signing or embedding. */
	GenericError,

	Count
};

struct FSignAndEmbedToWithSettingsError
{
	/** Why signing failed. */
	ESignAndEmbedToWithSettingsErrorCode ErrorCode;

	FSignAndEmbedToWithSettingsError(ESignAndEmbedToWithSettingsErrorCode InErrorCode)
		: ErrorCode(InErrorCode)
	{}
};
}

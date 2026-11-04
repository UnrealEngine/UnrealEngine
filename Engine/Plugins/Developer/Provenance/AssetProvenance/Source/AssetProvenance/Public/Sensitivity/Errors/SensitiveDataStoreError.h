// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::AssetProvenance::Sensitivity
{
enum class ESensitiveDataStoreErrorCode : uint8
{
	/** The backend could not be reached or did not answer in time. */
	Unavailable,

	/** The backend refused the current user. */
	PermissionDenied,

	/** Some otherwise unspecified error happened while storing. */
	GenericError,

	Count
};

struct FSensitiveDataStoreError
{
	/** Why storing failed. */
	ESensitiveDataStoreErrorCode ErrorCode;

	/** What the backend said, for the log. */
	FString Message;
};
}

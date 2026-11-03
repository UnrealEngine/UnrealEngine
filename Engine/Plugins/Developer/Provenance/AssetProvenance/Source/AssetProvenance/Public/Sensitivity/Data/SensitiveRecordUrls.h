// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Sensitivity/Data/SensitiveURL.h"

namespace UE::AssetProvenance::Sensitivity
{
/** The URLs of one batch of sensitive data. */
struct FSensitiveRecordUrls
{
	/** Entry i belongs to FSensitiveDataRecords::Strings[i]. */
	TArray<FSensitiveURL> StringUrls;

	/** Entry i belongs to FSensitiveDataRecords::Blobs[i]. */
	TArray<FSensitiveURL> BlobUrls;
};
}

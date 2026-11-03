// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Sensitivity/Data/SensitiveRecordBase.h"

namespace UE::AssetProvenance::Sensitivity
{
/** A sensitive value stored as bytes: custom data. */
struct FSensitiveRecord_Blob : FSensitiveRecordBase
{
	/** Must come back exactly as stored; any change fails validation. */
	TArray<uint8> Blob;
};
}

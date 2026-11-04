// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Sensitivity/Data/SensitiveRecordBase.h"

namespace UE::AssetProvenance::Sensitivity
{
/** A sensitive value stored as text: a prompt. */
struct FSensitiveRecord_String : FSensitiveRecordBase
{
	/** Must come back exactly as stored; any change fails validation. */
	FString String;
};
}

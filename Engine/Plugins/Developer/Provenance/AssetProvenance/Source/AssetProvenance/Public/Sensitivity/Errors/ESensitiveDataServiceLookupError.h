// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace UE::AssetProvenance::Sensitivity
{
/** Why the storage service the project settings name could not be used. */
enum class ESensitiveDataServiceLookupError : uint8
{
	/** The settings name no storage service. */
	NotConfigured,

	/** The settings name a storage service that is not registered, for example because its plugin is not loaded. */
	NotRegistered,

	Count
};
}

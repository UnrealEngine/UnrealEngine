// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__epic_clang__) && __epic_clang__)

namespace AutoRTFM
{

// Enumerator used to control validity assertions for containers
// (bounds checking, etc).
enum class EContainerValidation
{
	Enabled,
	Disabled
};

}

#endif  // (defined(__epic_clang__) && __epic_clang__)

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"

// Describes the role a package plays in a Verse project
// Note: EVersePackageRole must mirror EPackageRole
enum class EVersePackageRole : uint8
{
	Source,
	External,
	GeneralCompatConstraint,
	PersistenceCompatConstraint,
	PersistenceSoftCompatConstraint
};

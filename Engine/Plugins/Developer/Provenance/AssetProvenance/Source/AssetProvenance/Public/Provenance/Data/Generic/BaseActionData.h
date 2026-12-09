// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"

namespace UE::AssetProvenance
{
/**
 * What an action of any manifest can say about itself, whoever wrote it.
 *
 * The read-side common denominator, and deliberately small: these two fields are the ones the specification
 * defines for every action, so they are the ones a manifest from another tool can be expected to carry. Anything
 * Unreal attaches lives further down. @see FUnrealActionData
 *
 * How the work was performed is not here, because what there is to say about that depends on the action: an edit names
 * a way of editing, a creation names a way of creating, and the two vocabularies do not overlap. @see
 * IGenericManifestReader, which asks about each separately.
 */
struct FBaseActionData
{
	/** Free-text account of what was done, for a person to read - not validated against what actually changed. */
	FString Description;

	/** When the action occurred. */
	TOptional<FDateTime> TimeUtc;
};
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/PlatformMath.h"
#include "Misc/EnumClassFlags.h"

namespace UE::Cook
{

enum class ECookType
{
	Unknown,
	OnTheFly,
	ByTheBook
};

enum class ECookingDLC
{
	Unknown,
	Yes,
	No,
};

/**
 * The cookcommandlet can run in MPCook mode, where it creates worker processes to use more parallelism and
 * reduce wall time of the cook. This enum is reported or received by some API functions on the cooker, and describes
 * whether the current process the cooker and caller are in is the MPCook coordinator, or an MPCook worker, or a cooker
 * running as a singleprocess without MPCook.
 */
enum class EProcessType
{
	SingleProcess,
	Coordinator,
	Worker,

	/** Used only when passed as a filter: matches either Coordinator or Worker. */
	AllMPCook,

	/** Legacy alias of Coordinator. */
	Director = Coordinator,
};

/* The Result of the Cook-Save of a package */
enum class ECookResult : uint8
{
	/* CookResults have not yet been set */
	NotAttempted,
	/* The package was saved with success. */
	Succeeded,
	/* The package was processed but SavePackage failed. */
	Failed,
	/** The package is a NeverCook package that needs to be added to cookresults for dependency tracking. */
	NeverCookPlaceholder,
	/** No information for this platform (used in CookWorker replication) */
	Invalid,
	Count,
	NumBits = FPlatformMath::ConstExprCeilLogTwo(ECookResult::Count),
};

/** Validation options used when cooking (@see ECookByTheBookOptions for the validation flags used when initializing the cooker) */
enum class ECookValidationOptions
{
	/** No flags */
	None = 0,
	/** Run asset validation (EditorValidatorSubsystem) on assets loaded during cook */
	RunAssetValidation = 1<<0,
	/** Run map validation (MapCheck) on maps loaded during cook */
	RunMapValidation = 1<<1,
	/** Consider validation errors (from RunAssetValidation or RunMapValidation) as fatal (preventing the package from being cooked) */
	ValidationErrorsAreFatal = 1<<2,
};
ENUM_CLASS_FLAGS(ECookValidationOptions);

/**
 * Setting that determines what kind of references are followed to decide what gets cooked.
 * @see comments on [CookSettings]:RequiredReachability in BaseEditor.ini.
 */
enum class ERequiredReachability : uint8
{
	Editor,
	UsedInGame,
	/**
	 * We are supposed to cook only references from the output cooked package, but we don't know that up-front during
	 * a full recook. So instead we guess based on the UsedInGame references from AssetRegistry. We do a second
	 * search of the references from each cooked package as we find them, and mark those packages as the ReferencedSet.
	 * Some of our initially guessed packages are unnecessarily cooked; those are not added to the ReferencedSet.
	 */
	TargetPlatform,
	Count,
};

/** Whether an object needs to be cooked for a target platform; reported by ECookEvent::NeedsCook. */
enum class ENeedsCook : uint8
{
	Yes,
	No,
	/**
	 * The decision depends on data in the instance, and no instance was provided. Callers treat the object
	 * conservatively as needed.
	 */
	NeedsInstanceData,
	/** Not yet decided by any class in the hierarchy; later classes or the default decide instead. */
	Unspecified,
};

}


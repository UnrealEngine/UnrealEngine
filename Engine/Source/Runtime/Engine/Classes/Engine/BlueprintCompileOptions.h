// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/EnumClassFlags.h"

enum class EBlueprintCompileOptions
{
	None = 0x0,

	/** This flag has several effects, but its behavior is to 'make things work' when regenerating a blueprint on load */
	IsRegeneratingOnLoad = 0x1,
	/** Skips garbage collection at the end of compile, useful if caller will collect garbage themselves */
	SkipGarbageCollection = 0x2,
	/** Prevents intermediate products from being garbage collected, useful for debugging macro/node expansion */
	SaveIntermediateProducts = 0x4,
	/** Indicates that the skeleton is up to date, and therefore the skeleton compile pass can be skipped */
	SkeletonUpToDate = 0x8,
	/** Indicates this is a batch compile and that BroadcastCompiled and BroadcastBlueprintCompiled should be skipped */
	BatchCompile = 0x10,
	/** Skips saving blueprints even if save on compile is enabled */
	SkipSave = 0x20,
	/** Skips creating a reinstancer and running reinstancing routines - useful if calling code is performing reinstancing */
	SkipReinstancing = 0x40,
	/** Simply regenerates the skeleton class */
	RegenerateSkeletonOnly = 0x80,
	/** Skips class-specific validation of the default object - in some cases we may not have a fully-initialized CDO after reinstancing */
	SkipDefaultObjectValidation = 0x100,
	/** Skips Find-in-Blueprint search data update - in some cases (e.g. creating new assets) this is being deferred until after compilation */
	SkipFiBSearchMetaUpdate = 0x200,
	/** Allow the delta serialization during FBlueprintCompileReinstancer::CopyPropertiesForUnrelatedObjects */
	UseDeltaSerializationDuringReinstancing = 0x400,
	/** Skips the new variable defaults detection - in some cases we do not want to use the defaults from the generated class such as during a reparent */
	SkipNewVariableDefaultsDetection = 0x800,
	/** Directs reinstancing to find and replace external references to the regenerated CDO during reference replacement - in general, this is not needed */
	IncludeCDOInReferenceReplacement = 0x1000,
	/** Disables the native property init fast path when constructing instances of this class, and skips custom property list generation at compile/load time */
	DisableNativePropertyInitFastPath = 0x2000,
};
ENUM_CLASS_FLAGS(EBlueprintCompileOptions)

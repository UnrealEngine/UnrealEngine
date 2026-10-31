// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class UClass;
class UStruct;

/**
 * Runtime side of the BPVerse dialect (uLang::EVerseDialect::BPVerse): Verse that derives from reflected UE classes or
 * Blueprint classes (bound at name lookup by Verse::ScriptReflection through `using { /Script/<Module> }` or
 * `using { /<Root>/<Dir> }`) and overrides engine events such as ReceiveBeginPlay. Such classes are entered by the
 * engine through UObject::ProcessEvent with no Verse content scope guard active, and the dialect gives them one scope
 * per actor (Verse::ActorContentScopes).
 *
 * A package is compiled as BPVerse when it reaches UE reflection: it imports a `/Script/` module or a content path, or
 * depends on a package that does (CSourceProject::ApplyPackageDialects, once the project has turned on the
 * `verse.UObjectBinding` console variable). The class generator stamps every class of a BPVerse package with
 * VCLASS_BPVerseDialect. Nothing here applies to a class without that flag, so ordinary Verse, in the same build or
 * not, is untouched.
 */
namespace Verse::BPVerseDialect
{
	/** True if Class, or the nearest UVerseClass among its superclasses (a Blueprint child of a Verse class), carries VCLASS_BPVerseDialect. */
	bool IsBPVerseDialectClass(const UClass* Class);

	/** The `verse.BPVerse.ActorScopes` console variable: per-actor scopes and the entry thunk's guard are in effect. */
	bool AreActorScopesEnabled();

	/**
	 * Installs the dialect entry thunk as the native function pointer of every non-native UFunction of a dialect
	 * class: of LinkedStruct itself if it is such a UFunction, of all its functions if it is such a UClass. Called by
	 * the UObject generator right after it binds and links a struct, and for a class loaded from a cooked _Verse package
	 * by FVerseVMEngineEnvironment::PostLoadVerseClass once its functions are post-loaded and bound (a game has no
	 * generator; VCLASS_BPVerseDialect is serialized with the class); a no-op for anything that is not a dialect class
	 * or one of its functions, and for coroutine task classes, which are only ever entered from a Verse task's Update.
	 * The thunk runs the function under the actor's content scope and then continues to UObject::ProcessInternal. It is
	 * reached from UObject::ProcessEvent and, because the Blueprint VM honours a redirected native pointer for script
	 * functions, from script-to-script calls too.
	 */
	void InstallEntryThunks(UStruct* LinkedStruct);
}

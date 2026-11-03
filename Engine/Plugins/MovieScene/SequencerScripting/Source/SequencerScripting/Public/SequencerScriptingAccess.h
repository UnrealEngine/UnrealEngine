// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

class UObject;
class UMovieSceneSequence;
class UMovieSceneSection;

namespace UE::SequencerScripting
{
	/**
	 * Reports a scripting failure: raises a script error when a reflected script frame is active and
	 * the build supports raising, otherwise logs it as a Kismet execution error.
	 * Does not unwind; callers must return afterwards.
	 */
	SEQUENCERSCRIPTING_API void RaiseScriptingChannelError(const FString& Message);

	/**
	 * Checks the editor policy of the first asset in Object's outer chain: its path must be allowed and visible
	 * and, when bRequireWritable is set, writable. Objects in the transient package always pass; an object with no
	 * asset in its outer chain is judged by its own package path.
	 * The decision is cached per asset and access mode until the frame advances or an asset permission list changes,
	 * and is re-evaluated when the asset is renamed, moved or its package flags change. Changing the state a registered
	 * object-path delegate reads does not invalidate it; call InvalidateAssetAccessCache after such a change.
	 * Does not raise; on failure fills OutError.
	 */
	SEQUENCERSCRIPTING_API bool IsAssetAccessibleForScripting(const UObject* Object, bool bRequireWritable, FString& OutError);

	/** Discards every cached asset access decision. Game thread only; a call from another thread is ignored. */
	SEQUENCERSCRIPTING_API void InvalidateAssetAccessCache();

	/** Releases the permission list bindings behind the access cache. Called when the module shuts down. */
	SEQUENCERSCRIPTING_API void ShutdownAssetAccessCache();

	/**
	 * Applies IsAssetAccessibleForScripting and, when bRequireWritable is set, rejects objects whose owning
	 * movie scene is read-only or whose owning section is locked. A sequence is checked against its own movie scene.
	 * Does not raise; on failure fills OutError.
	 */
	SEQUENCERSCRIPTING_API bool IsObjectAccessibleForScripting(const UObject* Object, bool bRequireWritable, FString& OutError);

	/**
	 * Raises NullMessage when Object is null; otherwise applies IsObjectAccessibleForScripting and raises its
	 * error on failure. Returns true when Object may be used.
	 */
	SEQUENCERSCRIPTING_API bool CheckObjectAccessForScripting(const UObject* Object, bool bRequireWritable, const TCHAR* NullMessage);

	/**
	 * Checks a live channel's owning section and sequence, their access policy, and positive frame rates.
	 * Raises on failure.
	 */
	SEQUENCERSCRIPTING_API bool CheckScriptingChannelAccess(const UMovieSceneSequence* Sequence, const UMovieSceneSection* Section, bool bRequireWritable);

	/**
	 * Checks that a script may make ReferencingObject point at ReferencedObject, as the editor's asset pickers would allow:
	 * the asset ReferencedObject belongs to must be allowed and visible, and pass the asset reference filter for the asset
	 * ReferencingObject belongs to (e.g. UEFN refuses content of another project). Null, native and transient objects pass.
	 * Raises on failure.
	 */
	SEQUENCERSCRIPTING_API bool CheckAssetReferenceForScripting(const UObject* ReferencingObject, const UObject* ReferencedObject);
}

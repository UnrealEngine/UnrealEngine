// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

struct FSoftObjectPath;

namespace UE::Niagara::Diff::Tests
{
	/** Returns the number of failed cases, load errors included. bWithViewModel opens an editable view model on each original first, as the system editor would. */
	int32 RunSelfTests(const FString& PackagePath, int32 MaxSystems, bool bWithViewModel);

	/** Diffs every script under PackagePath against a reloaded copy of itself; returns the number of failures, load errors included. */
	int32 RunScriptSelfTests(const FString& PackagePath, int32 MaxScripts);

	/** Returns the number of failed cases. */
	int32 RunMutationTests(const FSoftObjectPath& SystemPath);

	/** For each mutation case, takes every reported change back in each direction and checks the systems then match; returns the number of failed cases. */
	int32 RunMergeTests(const FSoftObjectPath& SystemPath);

	/** Takes every change between two systems in each direction, as the diff window's root does, on copies of both; returns the number of failed directions. */
	int32 RunTakeAllTests(const FSoftObjectPath& OldPath, const FSoftObjectPath& NewPath);

	/** Applies known edits to a copy of a script and checks the reported differences; returns the number of failed cases. */
	int32 RunScriptMutationTests(const FSoftObjectPath& ScriptPath);

	/** Diffs every emitter under PackagePath against a reloaded copy of itself; returns the number of failures, load errors included. */
	int32 RunEmitterSelfTests(const FString& PackagePath, int32 MaxEmitters);

	/** Applies known edits to a copy of an emitter and checks the reported differences; returns the number of failed cases. */
	int32 RunEmitterMutationTests(const FSoftObjectPath& EmitterPath);

	/** Throws every stack edit at a read-only view model and checks the system is untouched; returns the number of failures. */
	int32 RunReadOnlyTests(const FSoftObjectPath& SystemPath);

	/** Checks the UNiagaraDiffLibrary entry points and the diff windows directly; returns the number of failures. */
	int32 RunUnitTests();

	/** Shuts down the Slate application the tests start when run from a commandlet; without it the process can hang on exit. */
	void ShutdownHeadlessSlate();

	/** Saves Base/Edited system pairs built from the templates into PackagePath for trying the diff window; returns false on failure. */
	bool CreateTestContent(const FString& PackagePath);
}

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

struct FSoftObjectPath;

namespace UE::Niagara::Diff::Tests
{
	/** Returns the number of failed cases, load errors included. bWithViewModel opens an editable view model on each original first, as the system editor would. */
	int32 RunSelfTests(const FString& PackagePath, int32 MaxSystems, bool bWithViewModel);

	/** Returns the number of failed cases. */
	int32 RunMutationTests(const FSoftObjectPath& SystemPath);

	/** Throws every stack edit at a read-only view model and checks the system is untouched; returns the number of failures. */
	int32 RunReadOnlyTests(const FSoftObjectPath& SystemPath);

	/** Checks the graph fingerprint and the UNiagaraDiffLibrary entry points directly; returns the number of failures. */
	int32 RunUnitTests();

	/** Shuts down the Slate application the tests start when run from a commandlet; without it the process can hang on exit. */
	void ShutdownHeadlessSlate();

	/** Saves Base/Edited system pairs built from the templates into PackagePath for trying the diff window; returns false on failure. */
	bool CreateTestContent(const FString& PackagePath);
}

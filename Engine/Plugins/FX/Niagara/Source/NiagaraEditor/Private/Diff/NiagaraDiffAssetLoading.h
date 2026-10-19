// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

class UNiagaraSystem;
struct FSoftObjectPath;

namespace UE::Niagara::Diff
{
	/** Loads an independent copy of a saved system the same way a depot revision is loaded for diffing. */
	UNiagaraSystem* LoadSystemCopy(const FSoftObjectPath& SystemPath);

	/** Loads a system from any .uasset file, inside or outside the project, into a temp package. */
	UNiagaraSystem* LoadSystemFromFile(const FString& FilePath);
}

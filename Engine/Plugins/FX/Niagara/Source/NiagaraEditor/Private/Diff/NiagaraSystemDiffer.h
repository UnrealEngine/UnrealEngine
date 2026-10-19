// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Diff/NiagaraDiffTypes.h"

class UNiagaraSystem;

namespace UE::Niagara::Diff
{
	/** Builds the full difference tree between two revisions of a system, with empty containers pruned. */
	TSharedRef<FNiagaraDiffEntry> DiffSystems(UNiagaraSystem& OldSystem, UNiagaraSystem& NewSystem);
}

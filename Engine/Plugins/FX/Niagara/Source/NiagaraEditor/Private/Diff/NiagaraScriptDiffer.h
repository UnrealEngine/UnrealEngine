// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Diff/NiagaraDiffTypes.h"

class UEdGraphPin;
class UNiagaraGraph;
class UNiagaraScript;

namespace UE::Niagara::Diff
{
	/** Builds the full difference tree between two revisions of a script, with empty containers pruned. */
	TSharedRef<FNiagaraDiffEntry> DiffScripts(UNiagaraScript& OldScript, UNiagaraScript& NewScript);

	/** Diffs one version of each script without a version level, e.g. two versions of the same script; script-level properties are only compared between different scripts. */
	TSharedRef<FNiagaraDiffEntry> DiffScriptVersions(UNiagaraScript& OldScript, const FGuid& OldVersionGuid, UNiagaraScript& NewScript, const FGuid& NewVersionGuid);

	/** Identifies a pin within its node the way the differ matches pins, for finding the pin a diff entry refers to. */
	FString GetGraphPinKey(const UEdGraphPin& Pin);

	/** Adds Parameters and Graph containers holding the differences between two script graphs. */
	void DiffScriptGraphs(const UNiagaraGraph& OldGraph, const UNiagaraGraph& NewGraph, FNiagaraDiffEntry& OutParent);
}

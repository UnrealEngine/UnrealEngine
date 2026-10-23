// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "Diff/NiagaraDiffTypes.h"
#include "Misc/Optional.h"
#include "NiagaraTypes.h"

class UEdGraphPin;
class UNiagaraGraph;
class UNiagaraScript;

namespace UE::Niagara::Diff
{
	/** Builds the full difference tree between two revisions of a script, with empty containers pruned. */
	TSharedRef<FNiagaraDiffEntry> DiffScripts(UNiagaraScript& OldScript, UNiagaraScript& NewScript);

	/** Diffs one version of each script without a version level, e.g. two versions of the same script; script-level properties are only compared between different scripts. */
	TSharedRef<FNiagaraDiffEntry> DiffScriptVersions(UNiagaraScript& OldScript, const FGuid& OldVersionGuid, UNiagaraScript& NewScript, const FGuid& NewVersionGuid);

	/** Finds a version by its "Major.Minor" text, e.g. "1.2". */
	TOptional<FNiagaraAssetVersion> FindScriptVersion(const UNiagaraScript& Script, FStringView VersionText);

	FString GetScriptVersionText(const FNiagaraAssetVersion& Version);

	/** Identifies a pin within its node the way the differ matches pins, for finding the pin a diff entry refers to. */
	FString GetGraphPinKey(const UEdGraphPin& Pin);

	/** Adds Parameters and Graph containers holding the differences between two script graphs. */
	void DiffScriptGraphs(const UNiagaraGraph& OldGraph, const UNiagaraGraph& NewGraph, FNiagaraDiffEntry& OutParent);
}

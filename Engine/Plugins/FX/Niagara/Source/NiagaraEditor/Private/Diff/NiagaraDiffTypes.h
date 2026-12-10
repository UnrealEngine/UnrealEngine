// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "DiffUtils.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "NiagaraCommon.h"
#include "Templates/SharedPointer.h"

enum class ENiagaraDiffKind : uint8
{
	Container,
	Added,
	Removed,
	Changed,
	Moved,
};

enum class ENiagaraDiffCategory : uint8
{
	Root,
	System,
	UserParameter,
	Emitter,
	StackGroup,
	Module,
	Input,
	Renderer,
	EventHandler,
	SimulationStage,
	ScratchPad,
	StatelessModule,
	Property,
	Script,
	ScriptVersion,
	ScriptParameter,
	GraphNode,
	GraphPin,
};

/** Changes to settings that aren't a reflected property on the compared object, so applying them needs their own setter. */
enum class ENiagaraDiffSetting : uint8
{
	None,
	EmitterName,
	EmitterEnabled,
	EmitterMode,
	EventSourceEmitter,
	ModuleEnabled,
	ModuleName,
	ModuleScript,
	ModuleVersion,
};

/** Stable address of the object a diff entry refers to, used to navigate to it in the UI. */
struct FNiagaraDiffLocator
{
	FGuid EmitterHandleId;
	ENiagaraScriptUsage Usage = ENiagaraScriptUsage::Function;
	FGuid UsageId;
	FGuid ModuleNodeGuid;
	/** Set Parameters modules, whose inputs are their targets rather than script inputs. */
	bool bIsAssignmentModule = false;
	FString InputPath;
	FGuid RendererMergeId;
	FGuid StatelessModuleMergeId;
	/** The old side's handle id, node guid, merge id or usage id for an emitter, module, renderer, lightweight module, simulation stage or event handler paired by name or class, which has a different id on each side. */
	FGuid OldItemId;
	/** From the struct or object the property differ compared, e.g. FVersionedNiagaraEmitterData or a renderer. */
	FPropertySoftPath PropertyPath;
	ENiagaraDiffSetting Setting = ENiagaraDiffSetting::None;
	FGuid ScriptVersionGuid;
	FGuid ScriptParameterGuid;
	/** A node matched by name rather than id has a different guid on each side; added and removed nodes only have one. */
	FGuid OldGraphNodeGuid;
	FGuid NewGraphNodeGuid;
	/** From UE::Niagara::Diff::GetGraphPinKey; a pin matched by id keeps it while its name changes, so each side has its own. */
	FString OldGraphPinKey;
	FString NewGraphPinKey;
};

struct FNiagaraDiffEntry
{
	ENiagaraDiffKind Kind = ENiagaraDiffKind::Container;
	ENiagaraDiffCategory Category = ENiagaraDiffCategory::Root;
	FText Label;
	FText OldValue;
	FText NewValue;
	FNiagaraDiffLocator Locator;

	/** Changes that don't affect the simulated or rendered result, hidden by default. */
	bool bCosmetic = false;

	TArray<TSharedRef<FNiagaraDiffEntry>> Children;

	FNiagaraDiffEntry() = default;
	FNiagaraDiffEntry(ENiagaraDiffKind InKind, ENiagaraDiffCategory InCategory, FText InLabel);

	FNiagaraDiffEntry& AddChild(ENiagaraDiffKind InKind, ENiagaraDiffCategory InCategory, FText InLabel);
	FNiagaraDiffEntry& AddChange(ENiagaraDiffCategory InCategory, FText InLabel, FText InOldValue, FText InNewValue);
	void AddChild(TSharedRef<FNiagaraDiffEntry> Child);

	/** Recursively removes containers that ended up with no children. */
	void PruneEmptyContainers();

	/** Number of non-container entries in this subtree. */
	int32 CountDifferences(bool bIncludeCosmetic) const;

	/** Writes the tree to the log, one line per entry, indented by depth. */
	void DumpToLog(bool bIncludeCosmetic, int32 Depth = 0) const;

	/** Appends "Kind | Parent > Child > Leaf: Old -> New" strings for every non-container entry, used by tests to match expectations. */
	void GatherLeafPaths(bool bIncludeCosmetic, TArray<FString>& OutPaths, const FString& ParentPath = FString()) const;

	/** Appends this subtree as an indented Markdown list, one line per entry. */
	void AppendText(bool bIncludeCosmetic, FString& OutText, int32 Depth = 0) const;

	FString ToDisplayString() const;
};

namespace UE::Niagara::Diff
{
	/** Plain-text report of a diff for reading outside the editor, e.g. by an LLM or in a review; AssetKind names what was diffed, e.g. "system". */
	FString BuildTextReport(const FNiagaraDiffEntry& Root, const TCHAR* AssetKind, const FString& OldDescription, const FString& NewDescription, bool bIncludeCosmetic);
}

const TCHAR* LexToString(ENiagaraDiffKind Kind);
const TCHAR* LexToString(ENiagaraDiffCategory Category);

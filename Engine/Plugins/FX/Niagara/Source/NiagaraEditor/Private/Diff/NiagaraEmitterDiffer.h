// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Diff/NiagaraDiffTypes.h"
#include "UObject/NameTypes.h"

class UNiagaraEmitter;
class UNiagaraSystem;

namespace UE::Niagara::Diff
{
	/** A transient system holding a copy of one version of the emitter, as the emitter editor shows it, so the system differ and stack panes work on it. */
	UNiagaraSystem* MakeEmitterDiffSystem(UNiagaraEmitter& Emitter, const FGuid& VersionGuid, FName HandleName);

	/** Diffs the emitters in two systems from MakeEmitterDiffSystem, keeping the emitter level the stack panes navigate by; asset-level properties are only compared between different emitters. */
	TSharedRef<FNiagaraDiffEntry> DiffEmitterDiffSystems(UNiagaraSystem& OldSystem, const UNiagaraEmitter& OldEmitter, UNiagaraSystem& NewSystem, const UNiagaraEmitter& NewEmitter);

	/** Diffs one version of each emitter, e.g. two versions of the same emitter. */
	TSharedRef<FNiagaraDiffEntry> DiffEmitterVersions(UNiagaraEmitter& OldEmitter, const FGuid& OldVersionGuid, UNiagaraEmitter& NewEmitter, const FGuid& NewVersionGuid);

	/** Builds the full difference tree between two revisions of an emitter, every version included, with empty containers pruned. */
	TSharedRef<FNiagaraDiffEntry> DiffEmitters(UNiagaraEmitter& OldEmitter, UNiagaraEmitter& NewEmitter);
}

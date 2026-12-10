// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"

#include "NiagaraDiffCommandlet.generated.h"

/**
 * Prints or validates Niagara system, emitter and script diffs.
 *   -Old=<ObjectPath|File.uasset> -New=<...> [-Cosmetic] [-Out=<File>]	Prints the difference tree between two systems, emitters or scripts, optionally writing a text report.
 *   -Old=<Asset> [-New=<Asset>] -OldVersion=1.0 -NewVersion=1.1		Compares one version of each script or emitter; -New defaults to -Old and a missing version to the exposed one.
 *   -SelfTest [-Path=/Game] [-Max=N]					Diffs every system against a reloaded copy of itself; any difference is noise.
 *   -ScriptSelfTest [-Path=/Niagara] [-Max=N]			Diffs every script against a reloaded copy of itself.
 *   -EmitterSelfTest [-Path=/Niagara] [-Max=N]			Diffs every emitter against a reloaded copy of itself.
 *   -CreateTestContent [-Path=/Game/_AIGen/Diff]		Saves edited Base/Edited system pairs for trying the diff window.
 *   -MutationTest [-System=|-Script=|-Emitter=<ObjectPath>]	Applies known edits to a copy of an asset and checks the reported differences; defaults to a standard and a stateless system template, a module script and an emitter template, plus unit checks.
 */
UCLASS()
class UNiagaraDiffCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};

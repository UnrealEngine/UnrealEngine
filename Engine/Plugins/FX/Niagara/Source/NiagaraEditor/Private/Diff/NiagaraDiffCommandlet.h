// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commandlets/Commandlet.h"

#include "NiagaraDiffCommandlet.generated.h"

/**
 * Prints or validates Niagara system and script diffs.
 *   -Old=<ObjectPath|File.uasset> -New=<...> [-Cosmetic] [-Out=<File>]	Prints the difference tree between two systems or two scripts, optionally writing a text report.
 *   -Old=<Script> [-New=<Script>] -OldVersion=1.0 -NewVersion=1.1		Compares one version of each script; -New defaults to -Old and a missing version to the exposed one.
 *   -SelfTest [-Path=/Game] [-Max=N]					Diffs every system against a reloaded copy of itself; any difference is noise.
 *   -ScriptSelfTest [-Path=/Niagara] [-Max=N]			Diffs every script against a reloaded copy of itself.
 *   -CreateTestContent [-Path=/Game/_AIGen/Diff]		Saves edited Base/Edited system pairs for trying the diff window.
 *   -MutationTest [-System=<ObjectPath>|-Script=<ObjectPath>]	Applies known edits to a copy of a system or script and checks the reported differences; defaults to a standard and a stateless template and a module script, plus fingerprint and UNiagaraDiffLibrary checks.
 */
UCLASS()
class UNiagaraDiffCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};

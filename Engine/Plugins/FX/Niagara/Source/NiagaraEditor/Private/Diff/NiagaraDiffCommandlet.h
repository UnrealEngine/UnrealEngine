// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commandlets/Commandlet.h"

#include "NiagaraDiffCommandlet.generated.h"

/**
 * Prints or validates Niagara system diffs.
 *   -Old=<ObjectPath|File.uasset> -New=<...> [-Cosmetic] [-Out=<File>]	Prints the difference tree between two systems, optionally writing a text report.
 *   -SelfTest [-Path=/Game] [-Max=N]					Diffs every system against a reloaded copy of itself; any difference is noise.
 *   -CreateTestContent [-Path=/Game/_AIGen/Diff]		Saves edited Base/Edited system pairs for trying the diff window.
 *   -MutationTest [-System=<ObjectPath>]				Applies known edits to a copy of a system and checks the reported differences; defaults to a standard and a stateless template, plus fingerprint and UNiagaraDiffLibrary checks.
 */
UCLASS()
class UNiagaraDiffCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};

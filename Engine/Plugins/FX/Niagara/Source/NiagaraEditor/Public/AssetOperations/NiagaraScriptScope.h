// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Misc/Guid.h"
#include "UObject/ObjectMacros.h"

#include "NiagaraScriptScope.generated.h"

/** Selects system and emitter scripts independently. An empty emitter GUID filter includes all emitters. */
USTRUCT(meta=(PythonType))
struct NIAGARAEDITOR_API FNiagaraScriptScope
{
	GENERATED_BODY()

public:

	void SetIncludeSystemScripts(bool bInclude)
	{
		bIncludeSystemScripts = bInclude;
	}

	void SetIncludeEmitterScripts(bool bInclude)
	{
		bIncludeEmitterScripts = bInclude;
	}

	void SetEmitterHandleIds(TConstArrayView<FGuid> InEmitterHandleIds)
	{
		EmitterHandleIds.Reset(InEmitterHandleIds.Num());
		EmitterHandleIds.Append(InEmitterHandleIds.GetData(), InEmitterHandleIds.Num());
	}

	bool IncludesSystemScripts() const
	{
		return bIncludeSystemScripts;
	}

	bool IncludesEmitter(const FGuid& EmitterHandleId) const
	{
		return bIncludeEmitterScripts && (EmitterHandleIds.IsEmpty() || EmitterHandleIds.Contains(EmitterHandleId));
	}

private:

	/** Includes the system spawn and update scripts. */
	UPROPERTY(meta=(PythonReadWrite))
	bool bIncludeSystemScripts = true;

	/** Includes emitter scripts that match the emitter GUID filter. */
	UPROPERTY(meta=(PythonReadWrite))
	bool bIncludeEmitterScripts = true;

	/** Filters by emitter handle GUID. Empty includes all emitters; unknown GUIDs are ignored. */
	UPROPERTY(meta=(PythonReadWrite))
	TArray<FGuid> EmitterHandleIds;
};

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NiagaraDataInterface.h"
#include "NiagaraUserParameterTestDataInterface.generated.h"

UCLASS(Transient, HideDropdown, NotBlueprintable)
class UNiagaraUserParameterTestDataInterface : public UNiagaraDataInterface
{
	GENERATED_BODY()

public:
	mutable bool bCopyAttempted = false;

private:
	virtual bool CopyToInternal(UNiagaraDataInterface* Destination) const override
	{
		bCopyAttempted = true;
		return false;
	}
};

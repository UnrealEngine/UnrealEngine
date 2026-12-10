// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

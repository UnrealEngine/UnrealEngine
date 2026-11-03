// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "UObject/Object.h"
#include "SlateDebuggerTestPermissionProvider.generated.h"

/** Settable host restriction for the subsystem's toolset tests. Not inside WITH_DEV_AUTOMATION_TESTS: UHT ignores that condition. */
UCLASS(Hidden)
class USlateDebuggerTestPermissionProvider final : public UObject, public IToolsetPermissionProvider
{
	GENERATED_BODY()
public:
	bool bRestricted = false;

	//~ Begin IToolsetPermissionProvider
	virtual TArray<FString> GetGrantedRoles() const override { return {}; }
	virtual bool IsRestricted() const override { return bRestricted; }
	//~ End IToolsetPermissionProvider
};

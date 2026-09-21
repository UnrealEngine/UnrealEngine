// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/Interface.h"

#include "ToolsetPermissionProvider.generated.h"

UINTERFACE(MinimalAPI, BlueprintType, meta = (CannotImplementInterfaceInBlueprint))
class UToolsetPermissionProvider : public UInterface
{
	GENERATED_BODY()
};

// Implemented by whatever host wants to restrict which tools are exposed. Opaque to
// ToolsetRegistry, the same way IClassViewerFilter is opaque to ClassViewerModule - this
// module never interprets what a role means, it just relays whoever registered.
class IToolsetPermissionProvider
{
	GENERATED_BODY()

public:
	// Permission roles granted to the current session, straight from the host's own
	// entitlement system. Kept separate from IsRestricted() below so it stays usable for
	// real role-based decisions later, not just restricted/unrestricted.
	UFUNCTION(BlueprintCallable, Category = "Toolset")
	virtual TArray<FString> GetGrantedRoles() const = 0;

	// Whether the host is currently restricting which tools are exposed.
	UFUNCTION(BlueprintCallable, Category = "Toolset")
	virtual bool IsRestricted() const = 0;
};

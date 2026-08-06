// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Containers/UnrealString.h"

namespace UE::ToolsetRegistry
{
	// Implemented by whatever host wants to restrict which tools are exposed. Opaque to
	// ToolsetRegistry, the same way IClassViewerFilter is opaque to ClassViewerModule - this
	// module never interprets what a role means, it just relays whoever registered.
	//
	// Registered through FToolsetRegistry::RegisterToolsetPermissionProvider, which is the only
	// thing that holds state here - this header stays a pure interface.
	class IToolsetPermissionProvider
	{
	public:
		virtual ~IToolsetPermissionProvider() = default;

		// Permission roles granted to the current session, straight from the host's own
		// entitlement system. Kept separate from IsRestricted() below so it stays usable for
		// real role-based decisions later, not just restricted/unrestricted.
		virtual TSet<FString> GetGrantedRoles() const = 0;

		// Whether the host is currently restricting which tools are exposed.
		virtual bool IsRestricted() const = 0;
	};
}

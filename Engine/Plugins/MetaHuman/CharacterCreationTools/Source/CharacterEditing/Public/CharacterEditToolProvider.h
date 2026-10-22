// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Misc/NotNull.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

#include "CharacterEditToolProvider.generated.h"

#define UE_API CHARACTEREDITING_API

class UCharacterEditToolRegistry;

/**
 * Supplies the tools for one kind of asset. A provider holds the asset-type knowledge the character editing
 * subsystem must not: which tools suit the asset, how to seed them from it and how their results are written back.
 * Registrations name provider classes; several providers can contribute tools to the same asset, so a studio adds
 * tools to a stock asset type by registering its own provider alongside the stock one.
 *
 * Creating tools must never modify the asset, so a session can start or end at any moment and leave its package clean.
 *
 * Every script entry point of a tool a provider hands out must go through UCharacterEditToolBase::CheckScriptAttached
 * (queries) or BeginScriptOperation (edits). That is what refuses calls on a detached tool, serializes operations on the
 * asset and keeps the session from timing out while a script uses the tool. The session attaches the asset's lock to
 * each tool it hands to scripts and detaches it when the session ends. Only those entry points consult the lock, so an
 * asset editor using the same tools is unaffected.
 */
UCLASS(MinimalAPI, Abstract)
class UCharacterEditToolProvider : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * The names of the tools this provider would create for InAsset, without creating them. Called on the class default
	 * object, so it must not depend on instance state, and must name exactly the tools CreateTools registers.
	 */
	virtual TArray<FName> GetToolNames(const UObject* InAsset) const PURE_VIRTUAL(UCharacterEditToolProvider::GetToolNames, return {};);

	/**
	 * The tools for InAsset, fully set up and registered under their names, or null when there are none. The registry
	 * stays the provider's: it can be made for the session, or be one the provider already keeps, such as the one an
	 * asset editor uses.
	 */
	virtual UCharacterEditToolRegistry* CreateTools(UObject* InAsset) PURE_VIRTUAL(UCharacterEditToolProvider::CreateTools, return nullptr;);

	/**
	 * Called when the session that got InTools from CreateTools ends. InAsset is null when the asset has already gone.
	 * The default shuts every tool down, for registries made for the session, leaving the tools inert for any undo
	 * record that outlives them. A provider that keeps using the registry overrides this to leave its tools running.
	 */
	UE_API virtual void ReleaseTools(UObject* InAsset, TNotNull<UCharacterEditToolRegistry*> InTools);
};

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Guid.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"

class UPackage;

#define UE_API ENGINE_API

class ULevel;

/* Struct of optional parameters passed to SpawnActor function(s). */
struct FActorSpawnParameters
{
	UE_API FActorSpawnParameters();

	/* A name to assign as the Name of the Actor being spawned. If no value is specified, the name of the spawned Actor will be automatically generated using the form [Class]_[Number]. */
	FName Name;

	/* An Actor to use as a template when spawning the new Actor. The spawned Actor will be initialized using the property values of the template Actor. If left NULL the class default object (CDO) will be used to initialize the spawned Actor. */
	AActor* Template;

	/* The Actor that spawned this Actor. (Can be left as NULL). */
	AActor* Owner;

	/* The APawn that is responsible for damage done by the spawned Actor. (Can be left as NULL). */
	APawn*	Instigator;

	/* The ULevel to spawn the Actor in, i.e. the Outer of the Actor. If left as NULL the Outer of the Owner is used. If the Owner is NULL the persistent level is used. */
	class	ULevel* OverrideLevel;

#if WITH_EDITOR
	/* The UPackage to set the Actor in. If left as NULL the Package will not be set and the actor will be saved in the same package as the persistent level. */
	class	UPackage* OverridePackage;

	/** Optional initial editor label to apply to the actor */
	FStringView InitialActorLabel;

	/** The Guid to set to this actor. Should only be set when reinstancing blueprint actors. */
	FGuid	OverrideActorGuid;
#endif

	/* The parent component to set the Actor in. */
	class   UChildActorComponent* OverrideParentComponent;

	/** Method for resolving collisions at the spawn point. Undefined means no override, use the actor's setting. */
	ESpawnActorCollisionHandlingMethod SpawnCollisionHandlingOverride;

	/** Determines whether to multiply or override root component with provided spawn transform */
	ESpawnActorScaleMethod TransformScaleMethod = ESpawnActorScaleMethod::MultiplyWithRoot;

private:

	friend class UPackageMapClient;

	friend class UNetActorFactory;

	/* Is the actor remotely owned. This should only be set true by the package map when it is creating an actor on a client that was replicated from the server. */
	uint8	bRemoteOwned:1;
	
public:

	bool IsRemoteOwned() const { return bRemoteOwned; }

	/* Determines whether spawning will not fail if certain conditions are not met. If true, spawning will not fail because the class being spawned is `bStatic=true` or because the class of the template Actor is not the same as the class of the Actor being spawned. */
	uint8	bNoFail:1;

	/* Determines whether the construction script will be run. If true, the construction script will not be run on the spawned Actor. Only applicable if the Actor is being spawned from a Blueprint. */
	uint8	bDeferConstruction:1;
	
	/* Determines whether or not the actor may be spawned when running a construction script. If true spawning will fail if a construction script is being run. */
	uint8	bAllowDuringConstructionScript:1;

#if !WITH_EDITOR
	/* Force the spawned actor to use a globally unique name (provided name should be none). */
	uint8	bForceGloballyUniqueName:1;
#else
	/* Determines whether the begin play cycle will run on the spawned actor when in the editor. */
	uint8	bTemporaryEditorActor:1;

	/* Determines whether or not the actor should be hidden from the Scene Outliner */
	uint8	bHideFromSceneOutliner:1;

	/** Determines whether to create a new package for the actor or not, if the level supports it. */
	uint16	bCreateActorPackage:1;
#endif

#if UE_WITH_REMOTE_OBJECT_HANDLE
	/* The reserved server id that determines the spawned actor's remote id. ERemoteServerIdConstants::DynamicAsset constructs
	   the actor as a local-only singleton: it is assigned a deterministic remote id (derived from its Level path
	   + Name), is never migrated, and behaves like an asset for migration (requires a stable, deterministic Name). The
	   default ERemoteServerIdConstants::Invalid generates the remote id normally. */
	ERemoteServerIdConstants RemoteServerId = ERemoteServerIdConstants::Invalid;
#endif // UE_WITH_REMOTE_OBJECT_HANDLE

	/* Modes that SpawnActor can use the supplied name when it is not None. */
	enum class ESpawnActorNameMode : uint8
	{
		/* Fatal if unavailable, application will assert */
		Required_Fatal,

		/* Report an error return null if unavailable */
		Required_ErrorAndReturnNull,

		/* Return null if unavailable */
		Required_ReturnNull,

		/* If the supplied Name is already in use the generate an unused one using the supplied version as a base */
		Requested
	};

	/* In which way should SpawnActor should treat the supplied Name if not none. */
	ESpawnActorNameMode NameMode;

	/* Flags used to describe the spawned actor/object instance. */
	EObjectFlags ObjectFlags;

	/* Custom function allowing the caller to specific a function to execute post actor construction but before other systems see this actor spawn. */
	TFunction<void(AActor*)> CustomPreSpawnInitialization;
};

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/ObjectPtr.h"

class AActor;
class UModel;

/** Describes an object that's currently hovered over in the level viewport */
struct FViewportHoverTarget
{
	/** The actor we're drawing the hover effect for, or NULL */
	TObjectPtr<AActor> HoveredActor;

	/** The BSP model we're drawing the hover effect for, or NULL */
	TObjectPtr<UModel> HoveredModel;

	/** Surface index on the BSP model that currently has a hover effect */
	uint32 ModelSurfaceIndex;


	/** Construct from an actor */
	FViewportHoverTarget( AActor* InActor )
		: HoveredActor( InActor ),
			HoveredModel( nullptr ),
			ModelSurfaceIndex( INDEX_NONE )
	{
	}

	/** Construct from an BSP model and surface index */
	FViewportHoverTarget( UModel* InModel, int32 InSurfaceIndex )
		: HoveredActor( nullptr ),
			HoveredModel( InModel ),
			ModelSurfaceIndex( InSurfaceIndex )
	{
	}

	/** Equality operator */
	bool operator==( const FViewportHoverTarget& RHS ) const
	{
		return RHS.HoveredActor == HoveredActor &&
				RHS.HoveredModel == HoveredModel &&
				RHS.ModelSurfaceIndex == ModelSurfaceIndex;
	}

	friend uint32 GetTypeHash( const FViewportHoverTarget& Key )
	{
		return Key.HoveredActor ? GetTypeHash(Key.HoveredActor) : GetTypeHash(Key.HoveredModel)+Key.ModelSurfaceIndex;
	}
};

/** Static holder for the shared viewport hover-effect state and helpers */
struct FViewportHoverEffects
{
	/** Static: Adds a hover effect to the specified object */
	static EDITORVIEWPORT_API void AddHoverEffect( const FViewportHoverTarget& InHoverTarget );

	/** Static: Removes a hover effect from the specified object */
	static EDITORVIEWPORT_API void RemoveHoverEffect( const FViewportHoverTarget& InHoverTarget );

	/** Static: Clears viewport hover effects from any objects that currently have that */
	static EDITORVIEWPORT_API void ClearHoverFromObjects();

	/** Static: List of objects we're hovering over */
	static EDITORVIEWPORT_API TSet< FViewportHoverTarget > HoveredObjects;
};

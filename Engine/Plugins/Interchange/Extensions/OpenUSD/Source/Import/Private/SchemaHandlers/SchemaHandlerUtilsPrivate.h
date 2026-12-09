// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if USE_USD_SDK

#include "SchemaHandlers/SchemaHandlerUtils.h"

// Utilities that the schema handlers of this module share, but that aren't part of the public API of the module
namespace UE::Interchange::USD
{
	/**
	 * Gives SceneNode the visibility of Prim: The static visibility, and a visibility track if the visibility is animated (by Prim itself or
	 * by an ancestor). Every scene node that gets an actor for the prim needs this (its main scene node, and others like the ones that
	 * instance skeletal meshes or LOD containers), as hiding an actor doesn't hide the actors attached to it.
	 * @param Prim - The prim being translated, which TraversalInfo describes
	 */
	void SetupSceneNodeVisibilityAndTrack(
		UInterchangeSceneNode& SceneNode,
		const UE::FUsdPrim& Prim,
		const FTraversalInfo& TraversalInfo,
		UInterchangeUsdContext& UsdContext
	);

	/**
	 * Same as the SetupMeshNodeAssetInstanceUid overload from SchemaHandlerUtils.h, but also gives the scene node that it creates to instance
	 * a skinned mesh the visibility of Prim (c.f. SetupSceneNodeVisibilityAndTrack), as that scene node is the one that gets the actor.
	 * @param Prim - The prim being translated, which TraversalInfo describes
	 */
	void SetupMeshNodeAssetInstanceUid(
		UInterchangeUsdContext& UsdContext,
		UInterchangeSceneNode* OriginalSceneNode,
		const UInterchangeMeshBaseNode* AssetNode,
		const FTraversalInfo& TraversalInfo,
		const UE::FUsdPrim& Prim
	);
}	 // namespace UE::Interchange::USD

#endif	  // USE_USD_SDK

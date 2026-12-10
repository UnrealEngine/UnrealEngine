// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "UObject/NameTypes.h"

class UScriptStruct;
struct FMassEntityManager;
struct FMassEntityQuery;
struct FMassExecutionContext;

/**
 * One kind of render state the generic render-state passes drive:
 * what an entity authors to get it, what its setup derives from that, and how.
 *
 * Every generic pass reads the table: UMassSetupRenderStateProcessor runs one query per kind and calls SetupChunk on its chunks,
 * UMassStripRenderStateProcessor removes DerivedTypes once a type in StripTriggerTypes leaves the entity,
 * and the create, dirty and destroy passes query RenderStateFragmentType and work through the FMassRenderStateHelper it holds.
 * A kind's runtime knowledge lives in its helper,
 * so this stays data plus the two chunk-level functions no fragment can carry.
 */
struct FMassRenderStateBinding
{
	/** For logs. */
	FName Name;

	/**
	 * The authored types whose removal strips DerivedTypes from the entity,
	 * for a kind whose authored state can leave the entity without the entity itself going.
	 */
	TConstArrayView<const UScriptStruct*> StripTriggerTypes;

	/**
	 * The derived fragment holding the kind's FMassRenderStateHelper,
	 * a type deriving from FMassRenderStateFragmentBase and adding no members.
	 * The create, dirty and destroy passes query it and view it through the base type.
	 * It is also one of DerivedTypes.
	 */
	const UScriptStruct* RenderStateFragmentType;

	/** The kind's created tag, the one FMassRenderStateHelper::GetSceneProxyCreatedTagType reports for its helpers. */
	const UScriptStruct* SceneProxyCreatedTagType;

	/**
	 * The fragments SetupChunk adds and the strip removes.
	 * The setup query requires them all absent and the strip query requires them all present,
	 * so a kind is set up exactly once and stripped exactly once.
	 */
	TConstArrayView<const UScriptStruct*> DerivedTypes;

	/**
	 * The authored requirements of the setup query.
	 * FTransformFragment and the absence of DerivedTypes are added by the processor.
	 */
	void (*ConfigureSetupQuery)(FMassEntityQuery& Query);

	/**
	 * Builds the derived fragments for one chunk of the setup query and queues their addition,
	 * or tags an entity the kind cannot present.
	 * May leave a chunk untouched: its entities keep matching the setup query, so a later pass sets them up.
	 */
	void (*SetupChunk)(FMassExecutionContext& Context, FMassEntityManager& EntityManager);
};

namespace UE::MassEngine::RenderState
{
	/** Every kind the passes drive, in the order the passes visit them. */
	TConstArrayView<FMassRenderStateBinding> GetBindings();
}

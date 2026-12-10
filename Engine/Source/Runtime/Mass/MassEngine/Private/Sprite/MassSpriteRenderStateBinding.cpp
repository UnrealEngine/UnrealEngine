// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sprite/MassSpriteRenderStateBinding.h"

#if WITH_EDITOR

#include "Mass/CommandBuffer.h"
#include "Mass/EntityQuery.h"
#include "Mass/ExecutionContext.h"
#include "MassEngineRenderPoseUtils.h"
#include "MassRenderStateBindings.h"
#include "Sprite/MassEngineSpriteFragments.h"
#include "Sprite/MassSpriteRenderStateFragment.h"
#include "Sprite/MassSpriteRenderStateHelper.h"

namespace UE::MassEngine::RenderState
{
	namespace Private::Sprite
	{
		static void ConfigureSetupQuery(FMassEntityQuery& Query)
		{
			Query.AddConstSharedRequirement<FMassEditorSpriteFragment>();
			Query.AddConstSharedRequirement<FMassEditorSpriteVisualizationFragment>(EMassFragmentPresence::Optional);
		}

		static void SetupChunk(FMassExecutionContext& Context, FMassEntityManager& EntityManager)
		{
			// A textureless icon gets its render state too: the create pass tags it out through the helper's texture gate,
			// which keeps it from matching this query every frame.
			const FMassEditorSpriteFragment& SpriteFragment = Context.GetConstSharedFragment<FMassEditorSpriteFragment>();
			const FMassEditorSpriteVisualizationFragment* VisualizationFragment = Context.GetConstSharedFragmentPtr<FMassEditorSpriteVisualizationFragment>();
			const UE::MassEngine::RenderPose::FChunkView RenderPoseView(Context);

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FMassEntityHandle Entity = Context.GetEntity(*EntityIt);

				FMassEditorSpriteRenderStateFragment RenderStateFragment;
				RenderStateFragment.CreateRenderStateHelper<FMassSpriteRenderStateHelper>(Entity, &EntityManager, SpriteFragment, VisualizationFragment
					, RenderPoseView.GetRenderTransform(*EntityIt));
				Context.Defer().PushCommand<FMassCommandAddFragmentInstances>(Entity, MoveTemp(RenderStateFragment));
			}
		}
	}

	const FMassRenderStateBinding& GetSpriteBinding()
	{
		// Not FTransformFragment: an icon that loses its transform keeps a proxy at its last position until the sprite fragment goes too.
		static const UScriptStruct* const StripTriggerTypes[] =
		{
			FMassEditorSpriteFragment::StaticStruct(),
		};
		static const UScriptStruct* const DerivedTypes[] =
		{
			FMassEditorSpriteRenderStateFragment::StaticStruct(),
		};
		static const FMassRenderStateBinding Binding
		{
			.Name = FName(TEXT("EditorSprite")),
			.StripTriggerTypes = StripTriggerTypes,
			.RenderStateFragmentType = FMassEditorSpriteRenderStateFragment::StaticStruct(),
			.SceneProxyCreatedTagType = FMassEditorSpriteSceneProxyCreatedTag::StaticStruct(),
			.DerivedTypes = DerivedTypes,
			.ConfigureSetupQuery = &Private::Sprite::ConfigureSetupQuery,
			.SetupChunk = &Private::Sprite::SetupChunk,
		};
		return Binding;
	}
}

#endif // WITH_EDITOR

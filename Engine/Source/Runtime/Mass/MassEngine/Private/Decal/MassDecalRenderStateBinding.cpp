// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Decal/MassDecalRenderStateBinding.h"

#include "Decal/MassDecalRenderStateFragment.h"
#include "Decal/MassDecalRenderStateHelper.h"
#include "Decal/MassEngineDecalFragments.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityQuery.h"
#include "Mass/ExecutionContext.h"
#include "MassRenderStateBindings.h"

namespace UE::MassEngine::RenderState
{
	namespace Private::Decal
	{
		static void ConfigureSetupQuery(FMassEntityQuery& Query)
		{
			Query.AddConstSharedRequirement<FMassDecalFragment>();
			Query.AddRequirement<FMassDecalInstanceFragment>(EMassFragmentAccess::ReadOnly);
		}

		static void SetupChunk(FMassExecutionContext& Context, FMassEntityManager& EntityManager)
		{
			// A decal that draws nothing gets a render state too, so the create pass can tag it out and it stops matching this query.
			const FMassDecalFragment& DecalFragment = Context.GetConstSharedFragment<FMassDecalFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FMassEntityHandle Entity = Context.GetEntity(*EntityIt);

				FMassDecalRenderStateFragment RenderStateFragment;
				FMassDecalRenderStateHelper* Helper = RenderStateFragment.CreateRenderStateHelper<FMassDecalRenderStateHelper>(Entity, &EntityManager);
				Helper->RefreshShouldCreateRenderState(DecalFragment);
				Context.Defer().PushCommand<FMassCommandAddFragmentInstances>(Entity, MoveTemp(RenderStateFragment));
			}
		}
	}

	const FMassRenderStateBinding& GetDecalBinding()
	{
		// Not FTransformFragment: a decal that loses its transform keeps its proxy at the last position until an authored fragment goes.
		static const UScriptStruct* const StripTriggerTypes[] =
		{
			FMassDecalFragment::StaticStruct(),
			FMassDecalInstanceFragment::StaticStruct(),
		};
		static const UScriptStruct* const DerivedTypes[] =
		{
			FMassDecalRenderStateFragment::StaticStruct(),
		};
		static const FMassRenderStateBinding Binding
		{
			.Name = FName(TEXT("Decal")),
			.StripTriggerTypes = StripTriggerTypes,
			.RenderStateFragmentType = FMassDecalRenderStateFragment::StaticStruct(),
			.SceneProxyCreatedTagType = FMassDecalSceneProxyCreatedTag::StaticStruct(),
			.DerivedTypes = DerivedTypes,
			.ConfigureSetupQuery = &Private::Decal::ConfigureSetupQuery,
			.SetupChunk = &Private::Decal::SetupChunk,
		};
		return Binding;
	}
}

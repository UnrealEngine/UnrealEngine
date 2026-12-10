// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Light/MassLightRenderStateBinding.h"

#include "Light/MassEngineLightFragments.h"
#include "Light/MassLightRenderStateFragment.h"
#include "Light/MassLightRenderStateHelper.h"
#include "Light/MassLocalLightProxyBuilder.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityQuery.h"
#include "Mass/ExecutionContext.h"
#include "MassEngineTypes.h"
#include "MassRenderStateBindings.h"

namespace UE::MassEngine::RenderState
{
	namespace Private::Light
	{
		static void ConfigureSetupQuery(FMassEntityQuery& Query)
		{
			Query.AddRequirement<FMassLightFragment>(EMassFragmentAccess::ReadOnly);
			Query.AddRequirement<FMassLightRadianceFragment>(EMassFragmentAccess::ReadOnly);
			Query.AddRequirement<FMassLightInfluenceFragment>(EMassFragmentAccess::ReadOnly);
			Query.AddConstSharedRequirement<FMassLightAssetsFragment>(EMassFragmentPresence::Optional);
			Query.AddTagRequirement<FMassLightUnsupportedTag>(EMassFragmentPresence::None);
		}

		// GetDefault<TComponent>() seeds each new builder, and class default objects are game-thread state.
		// The setup processor runs on the game thread.
		static void SetupChunk(FMassExecutionContext& Context, FMassEntityManager& EntityManager)
		{
			const TConstArrayView<FMassLightFragment> LightFragments = Context.GetFragmentView<FMassLightFragment>();
			const TConstArrayView<FMassLightRadianceFragment> RadianceFragments = Context.GetFragmentView<FMassLightRadianceFragment>();
			const TConstArrayView<FMassLightInfluenceFragment> InfluenceFragments = Context.GetFragmentView<FMassLightInfluenceFragment>();
			const FMassLightAssetsFragment* AssetsFragment = Context.GetConstSharedFragmentPtr<FMassLightAssetsFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FMassEntityHandle Entity = Context.GetEntity(*EntityIt);
				const FMassLightFragment& LightFragment = LightFragments[*EntityIt];

				TUniquePtr<FMassLocalLightProxyBuilder> Builder = UE::MassEngine::Light::CreateLocalLightProxyBuilder(LightFragment.LightType);
				if (!Builder)
				{
					// Survives Test and Shipping, unlike an assert, and the tag keeps the entity out of this query so it logs once.
					UE_LOGF(LogMassEngine, Error, "Unhandled EMassLightType %d on entity %d; the entity never becomes a light"
						, static_cast<int32>(LightFragment.LightType), Entity.Index);
					Context.Defer().AddTag<FMassLightUnsupportedTag>(Entity);
					continue;
				}

				FMassLightRenderStateFragment RenderStateFragment;
				FMassLightRenderStateHelper* Helper = RenderStateFragment.CreateRenderStateHelper<FMassLightRenderStateHelper>(Entity, &EntityManager, MoveTemp(Builder));
				Helper->RefreshDesc(LightFragment, RadianceFragments[*EntityIt], InfluenceFragments[*EntityIt], AssetsFragment);
				Context.Defer().PushCommand<FMassCommandAddFragmentInstances>(Entity, MoveTemp(RenderStateFragment));
			}
		}
	}

	const FMassRenderStateBinding& GetLightBinding()
	{
		// Not FTransformFragment: a light that loses its transform keeps a proxy at its last position
	// until one of the authored fragments goes too.
		static const UScriptStruct* const StripTriggerTypes[] =
		{
			FMassLightFragment::StaticStruct(),
			FMassLightRadianceFragment::StaticStruct(),
			FMassLightInfluenceFragment::StaticStruct(),
		};
		static const UScriptStruct* const DerivedTypes[] =
		{
			FMassLightRenderStateFragment::StaticStruct(),
		};
		static const FMassRenderStateBinding Binding
		{
			.Name = FName(TEXT("Light")),
			.StripTriggerTypes = StripTriggerTypes,
			.RenderStateFragmentType = FMassLightRenderStateFragment::StaticStruct(),
			.SceneProxyCreatedTagType = FMassLightSceneProxyCreatedTag::StaticStruct(),
			.DerivedTypes = DerivedTypes,
			.ConfigureSetupQuery = &Private::Light::ConfigureSetupQuery,
			.SetupChunk = &Private::Light::SetupChunk,
		};
		return Binding;
	}
}

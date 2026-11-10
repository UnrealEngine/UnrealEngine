// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mesh/MassStaticMeshRenderStateBinding.h"

#include "Engine/StaticMesh.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityQuery.h"
#include "Mass/ExecutionContext.h"
#include "MassRenderStateBindings.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassEngineMeshUtils.h"
#include "Mesh/MassRenderStateHelper.h"
#include "Mesh/MassRenderTransformFragments.h"
#include "Mesh/MassStaticMeshRenderStateHelper.h"
#include "StaticMeshSceneProxyDesc.h"

namespace UE::MassEngine::RenderState
{
	void ConfigureStaticMeshAuthoredRequirements(FMassEntityQuery& Query)
	{
		Query.AddConstSharedRequirement<FMassStaticMeshFragment>();
		Query.AddConstSharedRequirement<FMassVisualizationMeshFragment>();
		Query.AddConstSharedRequirement<FMassOverrideMaterialsFragment>(EMassFragmentPresence::Optional);
#if WITH_EDITOR
		Query.AddConstSharedRequirement<FMassEditorVisualizationFragment>(EMassFragmentPresence::Optional);
#endif // WITH_EDITOR
	}

	namespace Private::StaticMesh
	{
		static void ConfigureSetupQuery(FMassEntityQuery& Query)
		{
			ConfigureStaticMeshAuthoredRequirements(Query);
			Query.AddRequirement<FMassCustomPrimitiveDataFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
			Query.AddRequirement<FMassRenderTransformOverrideFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
			Query.AddTagRequirement<FMassRenderISMCandidateTag>(EMassFragmentPresence::None);
		}

		static void SetupChunk(FMassExecutionContext& Context, FMassEntityManager& EntityManager)
		{
			const FMassStaticMeshFragment& StaticMeshFragment = Context.GetConstSharedFragment<FMassStaticMeshFragment>();
			const FMassVisualizationMeshFragment& MeshFragment = Context.GetConstSharedFragment<FMassVisualizationMeshFragment>();
			const FMassOverrideMaterialsFragment* OverrideMaterialsFragment = Context.GetConstSharedFragmentPtr<FMassOverrideMaterialsFragment>();
#if WITH_EDITOR
			const FMassEditorVisualizationFragment* EditorFragment = Context.GetConstSharedFragmentPtr<FMassEditorVisualizationFragment>();
#endif // WITH_EDITOR
			const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();
			const TConstArrayView<FMassCustomPrimitiveDataFragment> CustomPrimitiveDataFragments = Context.GetFragmentView<FMassCustomPrimitiveDataFragment>();
			const TConstArrayView<FMassRenderTransformOverrideFragment> RenderTransformOverrideFragments = Context.GetFragmentView<FMassRenderTransformOverrideFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FMassRenderPrimitiveFragment RenderPrimitiveFragment;
				RenderPrimitiveFragment.bIsVisible = true;
				RenderPrimitiveFragment.LocalBounds = StaticMeshFragment.Mesh.Get()->GetBounds();
				const FTransformFragment RenderTransformFragment(UE::MassEngine::Mesh::GetRenderTransform(TransformFragments, RenderTransformOverrideFragments, *EntityIt));
				RenderPrimitiveFragment.WorldBounds = RenderPrimitiveFragment.LocalBounds.TransformBy(RenderTransformFragment.GetTransform());
				if (!CustomPrimitiveDataFragments.IsEmpty())
				{
					RenderPrimitiveFragment.CustomPrimitiveData = CustomPrimitiveDataFragments[*EntityIt].Data;
				}

				FMassRenderStaticMeshFragment RenderStaticMeshFragment;
				checkf(RenderStaticMeshFragment.StaticMeshSceneProxyDesc, TEXT("Expecting a valid proxy descriptor here"));

				UE::MassEngine::Mesh::InitializeStaticMeshSceneProxyDescFromFragment(StaticMeshFragment, MeshFragment, RenderTransformFragment
					, *RenderStaticMeshFragment.StaticMeshSceneProxyDesc);
#if WITH_EDITOR
				if (EditorFragment)
				{
					UE::MassEngine::Mesh::InitializePrimitiveSceneProxyDescFromEditorFragment(*EditorFragment, *RenderStaticMeshFragment.StaticMeshSceneProxyDesc);
				}
#endif // WITH_EDITOR

				FMassPrimitiveRenderStateFragment RenderStateFragment;
				RenderStateFragment.CreateRenderStateHelper<FMassStaticMeshRenderStateHelper>(Context.GetEntity(*EntityIt), &EntityManager, RenderPrimitiveFragment
					, OverrideMaterialsFragment, RenderStaticMeshFragment);

				Context.Defer().PushCommand<FMassCommandAddFragmentInstances>(Context.GetEntity(*EntityIt), MoveTemp(RenderPrimitiveFragment)
					, MoveTemp(RenderStaticMeshFragment), MoveTemp(RenderStateFragment));
			}
		}
	}

	const FMassRenderStateBinding& GetStaticMeshBinding()
	{
		// FTransformFragment is a trigger here: a static mesh that loses its transform stops presenting.
		static const UScriptStruct* const StripTriggerTypes[] =
		{
			FTransformFragment::StaticStruct(),
			FMassStaticMeshFragment::StaticStruct(),
			FMassVisualizationMeshFragment::StaticStruct(),
		};
		static const UScriptStruct* const DerivedTypes[] =
		{
			FMassPrimitiveRenderStateFragment::StaticStruct(),
			FMassRenderPrimitiveFragment::StaticStruct(),
			FMassRenderStaticMeshFragment::StaticStruct(),
		};
		static const FMassRenderStateBinding Binding
		{
			.Name = FName(TEXT("StaticMesh")),
			.StripTriggerTypes = StripTriggerTypes,
			.RenderStateFragmentType = FMassPrimitiveRenderStateFragment::StaticStruct(),
			.SceneProxyCreatedTagType = FMassSceneProxyCreatedTag::StaticStruct(),
			.DerivedTypes = DerivedTypes,
			.ConfigureSetupQuery = &Private::StaticMesh::ConfigureSetupQuery,
			.SetupChunk = &Private::StaticMesh::SetupChunk,
		};
		return Binding;
	}
}

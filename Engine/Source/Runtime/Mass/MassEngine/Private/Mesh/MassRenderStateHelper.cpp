// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mesh/MassRenderStateHelper.h"

#include "Decal/MassEngineDecalFragments.h"
#include "Engine/World.h"
#include "Light/MassEngineLightFragments.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityManager.h"
#include "MassEngineTypes.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassRenderTransformFragments.h"
#include "Sprite/MassEngineSpriteFragments.h"

// ----------------------------------------------------------------------//
// FMassRenderStateFragmentBase
//----------------------------------------------------------------------//
TSharedPtr<FMassRenderStateHelper> FMassRenderStateFragmentBase::ReleaseRenderStateHelper()
{
	if (RenderStateHelper)
	{
		RenderStateHelper->OnReleased();
	}
	return MoveTemp(RenderStateHelper);
}

// ----------------------------------------------------------------------//
// FMassRenderStateHelper
//----------------------------------------------------------------------//
FMassRenderStateHelper::FMassRenderStateHelper(const FMassEntityHandle InEntityHandle, const TNotNull<FMassEntityManager*> InEntityManager)
	: EntityHandle(InEntityHandle)
	, EntityManager(InEntityManager->AsShared())
{
}

UWorld* FMassRenderStateHelper::GetWorld() const
{
	return GetEntityManager().GetWorld();
}

void FMassRenderStateHelper::OnReleased()
{
}

FSceneInterface* FMassRenderStateHelper::GetScene() const
{
	if (const UWorld* World = GetWorld())
	{
		return World->Scene;
	}
	return nullptr;
}

FMassEntityManager& FMassRenderStateHelper::GetEntityManager() const
{
	return EntityManager.Get();
}

void FMassRenderStateHelper::RemoveSceneProxyCreatedTag()
{
	const UScriptStruct* TagType = GetSceneProxyCreatedTagType();
	FMassEntityManager& Manager = GetEntityManager();
	if (Manager.IsProcessing())
	{
		Manager.Defer().RemoveElements(EntityHandle, MakeArrayView(&TagType, 1));
	}
	else
	{
		Manager.RemoveTagFromEntity(EntityHandle, TagType);
	}
}

// ----------------------------------------------------------------------//
// UE::MassEngine::RenderState
//----------------------------------------------------------------------//
namespace UE::MassEngine::RenderState
{
	namespace Private
	{
		struct FSignalChange
		{
			FName Signal;
			EMassRenderStateChange Change;
		};

		// One entry per subscribed signal.
		// GetSubscribedSignals and GetChangeForSignal are two views of this one table.
		static TConstArrayView<FSignalChange> GetSignalChanges()
		{
			static const FSignalChange Table[] =
			{
				{ UE::Mass::Signals::TransformChanged, EMassRenderStateChange::Transform },
				{ UE::Mass::Signals::RenderTransformChanged, EMassRenderStateChange::Transform },
				{ UE::Mass::Signals::MeshChanged, EMassRenderStateChange::Mesh },
				{ UE::Mass::Signals::MeshVisualPropertyChanged, EMassRenderStateChange::MeshVisualProperty },
#if WITH_EDITOR
				{ UE::Mass::Signals::SelectionChanged, EMassRenderStateChange::Selection },
				{ UE::Mass::Signals::LevelEditingStateChanged, EMassRenderStateChange::LevelEditingState },
				{ UE::Mass::Signals::EditorSpriteVisualizationChanged, EMassRenderStateChange::EditorSpriteVisualization },
#endif // WITH_EDITOR
				{ UE::Mass::Signals::RenderStateDirty, EMassRenderStateChange::RenderStateDirty },
				{ UE::Mass::Signals::LightDynamicPropertyChanged, EMassRenderStateChange::LightDynamicProperty },
				{ UE::Mass::Signals::LightRenderStateInvalidated, EMassRenderStateChange::LightRenderStateInvalidated },
				{ UE::Mass::Signals::DecalVisualPropertyChanged, EMassRenderStateChange::DecalVisualProperty },
				{ UE::Mass::Signals::DecalRenderStateInvalidated, EMassRenderStateChange::DecalRenderStateInvalidated },
			};
			return Table;
		}
	}

	TConstArrayView<FName> GetSubscribedSignals()
	{
		static const TArray<FName> Signals = []()
			{
				TArray<FName> Result;
				for (const Private::FSignalChange& Entry : Private::GetSignalChanges())
				{
					Result.Add(Entry.Signal);
				}
				return Result;
			}();
		return Signals;
	}

	EMassRenderStateChange GetChangeForSignal(const FName SignalName)
	{
		for (const Private::FSignalChange& Entry : Private::GetSignalChanges())
		{
			if (Entry.Signal == SignalName)
			{
				return Entry.Change;
			}
		}
		return EMassRenderStateChange::None;
	}
}

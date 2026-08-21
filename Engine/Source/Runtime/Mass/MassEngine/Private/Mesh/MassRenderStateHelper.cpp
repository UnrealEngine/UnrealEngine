// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mesh/MassRenderStateHelper.h"

#include "Engine/World.h"
#include "Mass/CommandBuffer.h"
#include "MassEngineTypes.h"
#include "Mass/EntityManager.h"
#include "MassSignalSubsystem.h"
#include "Mesh/MassEngineMeshFragments.h"

// ----------------------------------------------------------------------//
// FMassRenderStateFragment
//----------------------------------------------------------------------//
TSharedPtr<FMassRenderStateHelper> FMassRenderStateFragment::ReleaseRenderStateHelper()
{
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

const FMassRenderStateFragment& FMassRenderStateHelper::GetRenderStateFragment() const
{
	return GetEntityManager().GetFragmentDataChecked<FMassRenderStateFragment>(EntityHandle);
}

FMassRenderStateFragment& FMassRenderStateHelper::GetMutableRenderStateFragment()
{
	return GetEntityManager().GetFragmentDataChecked<FMassRenderStateFragment>(EntityHandle);
}

bool FMassRenderStateHelper::IsRenderStateCreated() const
{
	return ProxyState == EProxyCreationState::Created;
}

bool FMassRenderStateHelper::ShouldCreateRenderState() const
{
	return false;
}

void FMassRenderStateHelper::CreateRenderState(FRegisterComponentContext* Context)
{
}

void FMassRenderStateHelper::DestroyRenderState(FMassDestroyRenderStateContext* Context)
{
}

void FMassRenderStateHelper::UpdateVisibility()
{
}

void FMassRenderStateHelper::MarkPrecachePSOsRequired()
{
}

void FMassRenderStateHelper::PrecachePSOs()
{
}

void FMassRenderStateHelper::InvalidatePSOPrecache()
{
}

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
void FMassRenderStateHelper::OnPrecacheFinished(int32 JobSetThatJustCompleted)
{
}
#endif // !WITH_EDITOR && UE_WITH_PSO_PRECACHING

bool FMassRenderStateHelper::IsRenderStateDelayed() const
{
	return ProxyState == EProxyCreationState::Delayed;
}

bool FMassRenderStateHelper::IsRenderStateDirty() const
{
	return bRenderStateDirty;
}

void FMassRenderStateHelper::MarkRenderStateDirty()
{
	if ((IsRenderStateCreated() || IsRenderStateDelayed()) && !bRenderStateDirty)
	{
		check(IsInGameThread());

		// Destroy now and clear the created tag so the owning create path rebuilds next pass.
		// Deferring the destruction is not safe: dirty can mean the proxy's cached material state
		// (e.g. the raw MaterialUB captured in its Nanite shading pipelines) already references a uniform buffer released by a shader recompile,
		// and any dispatch before a deferred rebuild binds freed memory.
		// Destroying within the notifying frame guarantees no further dispatch through the stale material state;
		// the rebuild lands on the next create pass, the same one-frame proxy gap the RenderStateDirty signal path always had.
		DestroyRenderState(nullptr);
		// Set after the destroy call, which resets the flag: dirty means "destroyed, rebuild pending" until the create path clears it.
		bRenderStateDirty = true;

		// This can be reached from engine callbacks outside any Mass processing window (e.g. FStaticMeshCompilingManager -> PostStaticMeshCompilation),
		// where nothing is guaranteed to flush a deferred command; remove the tag synchronously in that case so the recreate cannot be lost.
		FMassEntityManager& Manager = GetEntityManager();
		if (Manager.IsProcessing())
		{
			Manager.Defer().RemoveTag<FMassSceneProxyCreatedTag>(EntityHandle);
		}
		else
		{
			Manager.RemoveTagFromEntity(EntityHandle, FMassSceneProxyCreatedTag::StaticStruct());
		}

		if (UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(GetWorld()))
		{
			SignalSubsystem->SignalEntity(UE::Mass::Signals::RenderStateDirty, EntityHandle);
		}
	}
}
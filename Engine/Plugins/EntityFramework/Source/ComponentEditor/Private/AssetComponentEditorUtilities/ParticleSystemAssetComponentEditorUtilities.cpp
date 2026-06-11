// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetComponentEditorUtilities/ParticleSystemAssetComponentEditorUtilities.h"

#include "Assets/AssetTypes.h"
#include "ParticleSystemEntityComponent.h"
#include "Editor/EditorEngine.h"
#include "Engine/Selection.h"
#include "Editor.h"
#include "EntityProxyActor.h"
#include "NiagaraComponent.h"

FParticleSystemAssetComponentEditorUtilities::FParticleSystemAssetComponentEditorUtilities()
{
	FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FParticleSystemAssetComponentEditorUtilities::OnPostEngineInit);
}

FParticleSystemAssetComponentEditorUtilities::~FParticleSystemAssetComponentEditorUtilities()
{
	FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);

	if (GEditor)
	{
		GEditor->OnExecParticleInvoked().RemoveAll(this);
	}
}

FTopLevelAssetPath FParticleSystemAssetComponentEditorUtilities::GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const
{
	const verse::particle_system_component* ParticleSystemComponent = Cast<verse::particle_system_component>(InComponent);
	return ParticleSystemComponent != nullptr
		? FTopLevelAssetPath(ParticleSystemComponent->GetParticleSystem()->GetAssetPath().ToString())
		: FTopLevelAssetPath();
}

FName FParticleSystemAssetComponentEditorUtilities::GetAssetPropertyName() const
{
	return "ParticleSystem";
}

void FParticleSystemAssetComponentEditorUtilities::OnPostEngineInit()
{
	if (GEditor)
	{
		GEditor->OnExecParticleInvoked().AddRaw(this, &FParticleSystemAssetComponentEditorUtilities::OnExecParticleInvoked);
	}
}

void FParticleSystemAssetComponentEditorUtilities::OnExecParticleInvoked(const TCHAR* Str)
{
	// Very similar logic to UEditorEngine::Exec_Particle
	if (FParse::Command(&Str, TEXT("RESET")))
	{
		if (FParse::Command(&Str, TEXT("SELECTED")))
		{
			// We need to get the select proxy actor's entity and look for particle components
			for (FSelectionIterator It(GEditor->GetSelectedActorIterator()); It; ++It)
			{
				AActor* Actor = CastChecked<AActor>(*It);
				if (AEntityProxyActor* EntityActor = Cast<AEntityProxyActor>(Actor))
				{
					verse::entity* Entity = EntityActor->GetEntity();
					verse::particle_system_component* ParticleComponent = Entity ? Entity->GetComponentByType<verse::particle_system_component>() : nullptr;
					if (ParticleComponent)
					{
						ParticleComponent->ResetInLevel();
					}
				}
			}
		}
		//else if (FParse::Command(&Str, TEXT("ALL")))
		//-TODO: Implement this one we remove the AParticleSystemProxyActor from particle_system_component
	}
}

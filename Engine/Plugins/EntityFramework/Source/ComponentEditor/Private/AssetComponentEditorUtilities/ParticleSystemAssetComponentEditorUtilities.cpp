// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetComponentEditorUtilities/ParticleSystemAssetComponentEditorUtilities.h"

#include "Assets/AssetTypes.h"
#include "ParticleSystemEntityComponent.h"
#include "Editor/EditorEngine.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementObjectInterface.h"
#include "Editor.h"
#include "Entity.h"
#include "EntityProxyActor.h"
#include "LevelEditorSubsystem.h"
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
		? FTopLevelAssetPath(ParticleSystemComponent->GetParticleSystem()->GetSoftObjectPath().ToString())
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
			ULevelEditorSubsystem* LevelEditorSubsystem = ensure(GEditor) ? GEditor->GetEditorSubsystem<ULevelEditorSubsystem>() : nullptr;
			UTypedElementSelectionSet* SelectionSet = ensure(LevelEditorSubsystem) ? LevelEditorSubsystem->GetSelectionSet() : nullptr;
			if (SelectionSet)
			{
				SelectionSet->ForEachSelectedElement<ITypedElementObjectInterface>([](const TTypedElement<ITypedElementObjectInterface>& InObjectElement)
				{
					UObject* Object = InObjectElement.GetObject();
					verse::entity* Entity = Cast<verse::entity>(Object);
					if (!Entity)
					{
						if (AEntityProxyActor* ProxyActor = Cast<AEntityProxyActor>(Object))
						{
							Entity = ProxyActor->GetEntity();
						}
					}
					verse::particle_system_component* ParticleComponent = Entity ? Entity->GetComponentByType<verse::particle_system_component>() : nullptr;
					if (ParticleComponent)
					{
						ParticleComponent->ResetInLevel();
					}
					return true; // continue iterating
				});
			}
		}
		//else if (FParse::Command(&Str, TEXT("ALL")))
		//-TODO: Implement this one we remove the AParticleSystemProxyActor from particle_system_component
	}
}

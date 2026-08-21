// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h" 

#include "Collision/CollisionMaterial.h"
#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl_Static.h"
#include "MeshEntityComponentImpl_Mass.h"
#include "Engine/StaticMesh.h"
#include "Origin.h"
#include "SceneGraphMassCVarNames.h"
#include "PresentationOrigin.h"

#include "Component.gen.ipp"

namespace UE::SceneGraphConfig
{
	static bool bMassRenderingEnabled = false;

	static void RegisterMeshComponentDefaultImplementation()
	{
		verse::mesh_component::UnregisterDefaultImplementation("StaticMesh");

		IConsoleVariable* CreateMassEntityOverrideCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.CreateMassEntityOverride"));

		if (bMassRenderingEnabled || FParse::Param(FCommandLine::Get(), TEXT("UseSceneGraphMassRendering")))
		{
			verse::mesh_component::RegisterDefaultImplementation("StaticMesh",
				[](verse::mesh_component& Owner) -> TUniquePtr<FMeshEntityComponentBaseImpl>
				{
					return MakeUnique<FMeshEntityComponentImpl_Mass>(Owner);
				});

			if (CreateMassEntityOverrideCVar)
			{
				CreateMassEntityOverrideCVar->Set(true);
			}
		}
		else
		{
			verse::mesh_component::RegisterDefaultImplementation("StaticMesh",
				[](verse::mesh_component& Owner) -> TUniquePtr<FMeshEntityComponentBaseImpl>
				{
					return MakeUnique<FMeshEntityComponentImpl_Static>(Owner);
				});

			if (CreateMassEntityOverrideCVar)
			{
				CreateMassEntityOverrideCVar->Set(false);
			}
		}
	}

	static FAutoConsoleVariableRef CVarMassRenderingEnabled(
		MassRenderingEnabledCVarName, bMassRenderingEnabled,
		TEXT("Whether to enable mass rendering or fallback to old implementation."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* InVariable)
		{
			RegisterMeshComponentDefaultImplementation();
		}));
}  // UE::SceneGraphConfig

class FComponentModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	UClass* MeshComponentClass = nullptr;
	UClass* PresentationOriginClass = nullptr;
};

void FComponentModule::StartupModule()
{
	MeshComponentClass = verse::mesh_component::StaticClass();
	IPrimitiveComponent::AddImplementer({MeshComponentClass, [](UObject* Obj) -> TArray<IPrimitiveComponent*>
	{
		verse::mesh_component* component = Cast<verse::mesh_component>(Obj);
		if (IPrimitiveComponent* Interface = component ? component->GetPrimitiveComponentInterface() : nullptr)
		{
			return { Interface };
		}
		return {};
	}});
	IStaticMeshComponent::AddImplementer({MeshComponentClass, [](UObject* Obj) -> TArray<IStaticMeshComponent*>
	{
		verse::mesh_component* component = Cast<verse::mesh_component>(Obj);
		if (IStaticMeshComponent* Interface = component ? component->GetStaticMeshComponentInterface() : nullptr)
		{
			return { Interface };
		}
		return {};
	}});

	UE::SceneGraphConfig::RegisterMeshComponentDefaultImplementation();

	// Register presentation_origin to handle transform's graph dependency.
	PresentationOriginClass = verse::presentation_origin::StaticClass();
	FOriginConnectorRegistry::Register(
		PresentationOriginClass,
		[](UObject* Obj) -> const FUpdateConnector*
		{
			verse::presentation_origin* Origin = Cast<verse::presentation_origin>(Obj);
			return Origin ? &Origin->GetOriginChangedConnector() : nullptr;
		},
		UE::HashStringFNV1a32("verse::presentation_origin"));
}

void FComponentModule::ShutdownModule()
{
	IPrimitiveComponent::RemoveImplementer(MeshComponentClass);
	IStaticMeshComponent::RemoveImplementer(MeshComponentClass);
	verse::mesh_component::UnregisterDefaultImplementation("StaticMesh");

	FOriginConnectorRegistry::Unregister(PresentationOriginClass);
}

IMPLEMENT_MODULE(FComponentModule, Component)

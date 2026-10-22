// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h" 

#include "Collision/CollisionMaterial.h"
#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl.h"
#include "MeshEntityComponentImpl_Static.h"
#include "MeshEntityComponentImpl_Mass.h"
#include "Engine/StaticMesh.h"
#include "Origin.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphMassWorldSupport.h"
#include "PresentationOrigin.h"

#include "Component.gen.ipp"

namespace UE::SceneGraphConfig
{
	static bool bMassRenderingEnabled = true;

	static void RegisterMeshComponentDefaultImplementation()
	{
		verse::mesh_component::UnregisterDefaultImplementation("StaticMesh");

		IConsoleVariable* CreateMassEntityOverrideCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.CreateMassEntityOverride"));

		if (bMassRenderingEnabled || FParse::Param(FCommandLine::Get(), TEXT("UseSceneGraphMassRendering")))
		{
			verse::mesh_component::RegisterDefaultImplementation("StaticMesh",
				[](verse::mesh_component& Owner) -> TUniquePtr<FMeshEntityComponentBaseImpl>
				{
					// The Mass implementation needs the world's Mass entity manager.
					// Asset editor previews and thumbnails have none today.
					if (!UE::SceneGraphMass::DoesWorldHostMassEntities(&Owner))
					{
						return MakeUnique<FMeshEntityComponentImpl_Static>(Owner);
					}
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

	UClass* PresentationOriginClass = nullptr;
	FComponentInterfaceImplementerHandle PrimitiveComponentImplementer;
	FComponentInterfaceImplementerHandle StaticMeshComponentImplementer;
};

void FComponentModule::StartupModule()
{
	UClass* MeshComponentClass = verse::mesh_component::StaticClass();
	// Other modules register the interfaces of their own implementation types on the same class.
	PrimitiveComponentImplementer = IPrimitiveComponent::AddImplementer({MeshComponentClass, [](UObject* Obj) -> TArray<IPrimitiveComponent*>
	{
		verse::mesh_component* Component = Cast<verse::mesh_component>(Obj);
		if (FMeshEntityComponentImpl* MeshImpl = Component ? Component->GetImplementationAs<FMeshEntityComponentImpl>() : nullptr)
		{
			return { MeshImpl };
		}
		return {};
	}});
	StaticMeshComponentImplementer = IStaticMeshComponent::AddImplementer({MeshComponentClass, [](UObject* Obj) -> TArray<IStaticMeshComponent*>
	{
		verse::mesh_component* Component = Cast<verse::mesh_component>(Obj);
		if (FMeshEntityComponentImpl_Static* StaticImpl = Component ? Component->GetImplementationAs<FMeshEntityComponentImpl_Static>() : nullptr)
		{
			return { StaticImpl };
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
	IPrimitiveComponent::RemoveImplementer(PrimitiveComponentImplementer);
	IStaticMeshComponent::RemoveImplementer(StaticMeshComponentImplementer);
	verse::mesh_component::UnregisterDefaultImplementation("StaticMesh");

	FOriginConnectorRegistry::Unregister(PresentationOriginClass);
}

IMPLEMENT_MODULE(FComponentModule, Component)

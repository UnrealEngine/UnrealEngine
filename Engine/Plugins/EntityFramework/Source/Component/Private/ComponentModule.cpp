// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h" 

#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl_Static.h"
#include "MeshEntityComponentImpl_Mass.h"
#include "Engine/StaticMesh.h"
#include "Origin.h"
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
			verse::mesh_component::RegisterDefaultImplementation("StaticMesh", UMeshEntityComponentImpl_Mass::StaticClass());

			if (CreateMassEntityOverrideCVar)
			{
				CreateMassEntityOverrideCVar->Set(true);
			}
		}
		else
		{
			verse::mesh_component::RegisterDefaultImplementation("StaticMesh", UMeshEntityComponentImpl_Static::StaticClass());

			if (CreateMassEntityOverrideCVar)
			{
				CreateMassEntityOverrideCVar->Set(false);
			}
		}
	}

	static FAutoConsoleVariableRef CVarMassRenderingEnabled(
		TEXT("SceneGraph.MassRenderingEnabled"), bMassRenderingEnabled,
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
	IPrimitiveComponent::AddImplementer(TComponentInterfaceImplementation<IPrimitiveComponent>{UMeshEntityComponentImpl_Static::StaticClass(),  [](UObject* Obj){return Cast<UMeshEntityComponentImpl_Static>(Obj);}});
	IStaticMeshComponent::AddImplementer(TComponentInterfaceImplementation<IStaticMeshComponent>{UMeshEntityComponentImpl_Static::StaticClass(), [](UObject* Obj){return Cast<UMeshEntityComponentImpl_Static>(Obj);}});
	MeshComponentClass = verse::mesh_component::StaticClass();
	IPrimitiveComponent::AddProvider({MeshComponentClass,  [](UObject* Obj)
	{
		verse::mesh_component* component = Cast<verse::mesh_component>(Obj);
		return component->GetPrimitiveComponentInterface();
	}});

	UE::SceneGraphConfig::RegisterMeshComponentDefaultImplementation();

	// Register presentation_origin to handle transform's graph dependency
	PresentationOriginClass = verse::presentation_origin::StaticClass();
	FOriginConnectorRegistry::Register(
		verse::presentation_origin::StaticClass(),
		[](UObject* Obj) -> const FUpdateConnector*
		{
			verse::presentation_origin* Origin = Cast<verse::presentation_origin>(Obj);
			return Origin ? &Origin->GetOriginChangedConnector() : nullptr;
		},
		UE::HashStringFNV1a32("verse::presentation_origin"));
}

void FComponentModule::ShutdownModule()
{
	IPrimitiveComponent::RemoveImplementer(UMeshEntityComponentImpl_Static::StaticClass());
	IStaticMeshComponent::RemoveImplementer(UMeshEntityComponentImpl_Static::StaticClass());
	IPrimitiveComponent::RemoveProvider(MeshComponentClass);
	verse::mesh_component::UnregisterDefaultImplementation("StaticMesh");

	FOriginConnectorRegistry::Unregister(PresentationOriginClass);
}

IMPLEMENT_MODULE(FComponentModule, Component)

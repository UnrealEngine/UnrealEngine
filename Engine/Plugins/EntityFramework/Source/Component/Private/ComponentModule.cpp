// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "PlaybackPresentation.h"
#include "Style/StyleCore.h"

#if WITH_EDITORONLY_DATA
#include "MetaData/MeshMaterialSlots.h"
#endif // WITH_EDITORONLY_DATA

#include "Component.gen.ipp"

namespace UE::SceneGraphConfig
{
	static bool bMassRenderingEnabled = true;

	/**
	 * The key the static mesh implementation factory and slot reader are registered and unregistered under: the asset class's name.
	 * Taken from the class on first use, which is module startup, and kept, so that module shutdown never needs StaticClass().
	 */
	static FName GetStaticMeshAssetClassName()
	{
		static const FName Name = UStaticMesh::StaticClass()->GetFName();
		return Name;
	}

#if WITH_EDITORONLY_DATA
	/** The slot reader for UStaticMesh, answering as this module's static mesh implementations (Static and Mass) do. */
	static UE::SceneGraph::MeshMaterialSlots::FSlotReader MakeStaticMeshSlotReader()
	{
		UE::SceneGraph::MeshMaterialSlots::FSlotReader SlotReader;
		SlotReader.GetNumSlots = [](const UObject& Asset) -> int32
		{
			const UStaticMesh* Mesh = Cast<UStaticMesh>(&Asset);
			return Mesh != nullptr ? Mesh->GetStaticMaterials().Num() : 0;
		};
		SlotReader.GetSlotIndex = [](const UObject& Asset, FName SlotName) -> int32
		{
			const UStaticMesh* Mesh = Cast<UStaticMesh>(&Asset);
			return Mesh != nullptr ? Mesh->GetMaterialIndex(SlotName) : int32(INDEX_NONE);
		};
		SlotReader.GetSlotMaterial = [](const UObject& Asset, int32 SlotIndex) -> UMaterialInterface*
		{
			const UStaticMesh* Mesh = Cast<UStaticMesh>(&Asset);
			return Mesh != nullptr ? Mesh->GetMaterial(SlotIndex) : nullptr;
		};
		return SlotReader;
	}
#endif // WITH_EDITORONLY_DATA

	static void RegisterMeshComponentDefaultImplementation()
	{
		verse::mesh_component::UnregisterDefaultImplementation(GetStaticMeshAssetClassName());

		IConsoleVariable* CreateMassEntityOverrideCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.CreateMassEntityOverride"));

		if (bMassRenderingEnabled || FParse::Param(FCommandLine::Get(), TEXT("UseSceneGraphMassRendering")))
		{
			verse::mesh_component::RegisterDefaultImplementation(GetStaticMeshAssetClassName(),
				[](verse::mesh_component& Owner) -> TUniquePtr<FMeshEntityComponentBaseImpl>
				{
					// The Mass implementation needs the world's Mass entity manager.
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
			verse::mesh_component::RegisterDefaultImplementation(GetStaticMeshAssetClassName(),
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
	UE::SceneGraph::Style::StartupStyles();
	UE::SceneGraphPlayback::RegisterPlaybackFields();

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
#if WITH_EDITORONLY_DATA
	UE::SceneGraph::MeshMaterialSlots::RegisterSlotReader(UE::SceneGraphConfig::GetStaticMeshAssetClassName(), UE::SceneGraphConfig::MakeStaticMeshSlotReader());
#endif // WITH_EDITORONLY_DATA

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
	verse::mesh_component::UnregisterDefaultImplementation(UE::SceneGraphConfig::GetStaticMeshAssetClassName());
#if WITH_EDITORONLY_DATA
	UE::SceneGraph::MeshMaterialSlots::UnregisterSlotReader(UE::SceneGraphConfig::GetStaticMeshAssetClassName());
#endif // WITH_EDITORONLY_DATA

	FOriginConnectorRegistry::Unregister(PresentationOriginClass);
	UE::SceneGraph::Style::ShutdownStyles();
}

IMPLEMENT_MODULE(FComponentModule, Component)

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/MeshDeformerHost.h"
#include "Components/ComponentInterfaces.h"
#include "Components/SkeletalMeshComponent.h"
#include "ComputeFramework/ComputeDataProvider.h"
#include "ComputeFramework/ComputeGraph.h"
#include "ComputeWorkerInterface.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/TextBuffer.h"
#include "RenderGraphBuilder.h"
#include "OptimusDeformer.h"
#include "OptimusDeformerDynamicInstanceManager.h"
#include "OptimusDeformerInstance.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "ShaderCompiler.h"
#include "StateStream/StateStreamGameInterface.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"

namespace UE::OptimusCore::Private::Tests
{
	/** Offers the host itself as the only binding candidate, as a host with a single skinned mesh would. */
	class FObjectHostMeshDeformerHost : public IMeshDeformerHost
	{
	public:
		void ForEachBindingCandidate(UObject* InHost, TFunctionRef<EIteration(UObject*)> InFunction) const override
		{
			InFunction(InHost);
		}
	};

	/**
	 * Enqueues the instance's work and submits it as a commandlet frame does, since the test world is not rendered. The
	 * compute worker validates every provider's render proxy against the compiled kernels at submit and calls the
	 * fallback if one is not valid. Kernel permutations compile on demand, so retry after waiting for the compilation.
	 * Returns true once the work ran without falling back.
	 */
	bool RunDeformerWork(UMeshDeformerInstance* InInstance, FSceneInterface* InScene, FName InOwnerName)
	{
		InInstance->AllocateResources();
		ON_SCOPE_EXIT
		{
			InInstance->ReleaseResources();
			FlushRenderingCommands();
		};

		const ERHIFeatureLevel::Type FeatureLevel = InScene->GetFeatureLevel();
		for (int32 Attempt = 0; Attempt < 10; ++Attempt)
		{
			if (GShaderCompilingManager != nullptr)
			{
				GShaderCompilingManager->FinishAllCompilation();
			}

			TSharedRef<bool> bFallback = MakeShared<bool>(false);
			UMeshDeformerInstance::FEnqueueWorkDesc Desc;
			Desc.Scene = InScene;
			Desc.OwnerName = InOwnerName;
			Desc.FallbackDelegate.BindLambda([bFallback]()
			{
				*bFallback = true;
			});
			InInstance->EnqueueWork(Desc);

			TArray<IComputeTaskWorker*> ComputeWorkers;
			InScene->GetComputeTaskWorkers(ComputeWorkers);
			// The registered primitive only reaches the scene once the game tick that created it is sealed.
			ENQUEUE_SCENE_UPDATE(OptimusObjectHostSubmitWork, InScene)([FeatureLevel, ComputeWorkers, InScene](FRHICommandListImmediate& RHICmdList)
			{
				// Adds the registered primitive to the scene, so the providers find its mesh object by primitive id.
				InScene->UpdateAllPrimitiveSceneInfos(RHICmdList);
				FRDGBuilder GraphBuilder(RHICmdList, FRDGEventName(TEXT("OptimusObjectHostSubmitWork")));
				for (IComputeTaskWorker* ComputeTaskWorker : ComputeWorkers)
				{
					if (ComputeTaskWorker->HasWork(ComputeTaskExecutionGroup::EndOfFrameUpdate))
					{
						FComputeContext Context
						{
							.GraphBuilder = GraphBuilder,
							.ExecutionGroupName = ComputeTaskExecutionGroup::EndOfFrameUpdate,
							.FeatureLevel = FeatureLevel,
							.Scene = InScene,
						};
						ComputeTaskWorker->SubmitWork(Context);
					}
				}
				GraphBuilder.Execute();
			});
			FlushRenderingCommands();

			if (!*bFallback)
			{
				return true;
			}
		}
		return false;
	}
}

/**
 * Runs a Deformer Graph on a host that is not a component (success criterion 1). A UTextBuffer stands for the host: it
 * reaches a registered skeletal mesh component's scene and mesh object only through the component interfaces registered
 * for it here, the way a Scene Graph entity reaches its own. The instance is created through CreateInstanceOnObject and
 * its work must be enqueued and run on the GPU without falling back.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusObjectHostRunsGraphTest, "System.Plugins.DeformerGraph.ObjectHost.RunsLinearBlendSkinGraph",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOptimusObjectHostRunsGraphTest::RunTest(const FString& Parameters)
{
	using namespace UE::OptimusCore::Private::Tests;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this process doesn't render."));
		return true;
	}

	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	UOptimusDeformer* Deformer = LoadObject<UOptimusDeformer>(nullptr, TEXT("/DeformerGraph/Deformers/DG_LinearBlendSkin.DG_LinearBlendSkin"));
	if (!TestNotNull(TEXT("The engine skeletal cube loads"), SkeletalMesh) || !TestNotNull(TEXT("The linear blend skin graph loads"), Deformer))
	{
		return false;
	}

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}
	UWorld* World = WorldWrapper.GetTestWorld();

	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(World, NAME_None, RF_Transient);
	Component->SetSkeletalMeshAsset(SkeletalMesh);
	// A mesh object only gets the vertex factories that read deformer output when its owner runs a deformer, as a Scene
	// Graph mesh with a deformer does. The component's own instance is not used by the test.
	Component->SetMeshDeformer(Deformer);
	Component->RegisterComponentWithWorld(World);
	ON_SCOPE_EXIT
	{
		Component->UnregisterComponent();
	};
	if (!TestNotNull(TEXT("The registered component has a mesh object"), Component->MeshObject))
	{
		return false;
	}
	World->SendAllEndOfFrameUpdates();
	FlushRenderingCommands();

	UTextBuffer* Host = NewObject<UTextBuffer>(GetTransientPackage(), NAME_None, RF_Transient);
	FObjectHostMeshDeformerHost MeshDeformerHost;
	const FComponentInterfaceImplementerHandle PrimitiveHandle = IPrimitiveComponent::AddImplementer({UTextBuffer::StaticClass(), [Component](UObject*) -> IPrimitiveComponent*
	{
		return Component->GetPrimitiveComponentInterface();
	}});
	const FComponentInterfaceImplementerHandle SkinnedMeshHandle = ISkinnedMeshComponent::AddImplementer({UTextBuffer::StaticClass(), [Component](UObject*) -> ISkinnedMeshComponent*
	{
		return Component->GetSkinnedMeshComponentInterface();
	}});
	const FComponentInterfaceImplementerHandle HostHandle = IMeshDeformerHost::AddImplementer({UTextBuffer::StaticClass(), [&MeshDeformerHost](UObject*) -> IMeshDeformerHost*
	{
		return &MeshDeformerHost;
	}});
	ON_SCOPE_EXIT
	{
		IPrimitiveComponent::RemoveImplementer(PrimitiveHandle);
		ISkinnedMeshComponent::RemoveImplementer(SkinnedMeshHandle);
		IMeshDeformerHost::RemoveImplementer(HostHandle);
	};

	UMeshDeformerInstanceSettings* Settings = Deformer->CreateSettingsInstanceOnObject(Host);
	UOptimusDeformerDynamicInstanceManager* Manager = Cast<UOptimusDeformerDynamicInstanceManager>(Deformer->CreateInstanceOnObject(Host, Settings));
	if (!TestNotNull(TEXT("CreateInstanceOnObject gives an instance manager for the host"), Manager))
	{
		return false;
	}
	UOptimusDeformerInstance* Instance = Manager->DefaultInstance;
	if (!TestNotNull(TEXT("The manager has a default instance"), Instance))
	{
		return false;
	}
	TestTrue(TEXT("The host owns the manager"), Manager->GetOuter() == Host);
	TestTrue(TEXT("The host owns the instance"), Instance->GetOuter() == Host);
	TestTrue(TEXT("The instance is hosted by the host"), Instance->GetHost() == Host);

	// Every data interface of every graph gets a provider bound to the host. The exec infos are private, so read them
	// through reflection like the binding resolution tests read the settings.
	const FArrayProperty* ExecInfosProperty = FindFProperty<FArrayProperty>(UOptimusDeformerInstance::StaticClass(), TEXT("ComputeGraphExecInfos"));
	if (!TestNotNull(TEXT("The instance has a ComputeGraphExecInfos property"), ExecInfosProperty))
	{
		return false;
	}
	TArray<FOptimusDeformerInstanceExecInfo>& ExecInfos = *ExecInfosProperty->ContainerPtrToValuePtr<TArray<FOptimusDeformerInstanceExecInfo>>(Instance);
	if (!TestTrue(TEXT("The instance has at least one graph"), ExecInfos.Num() > 0))
	{
		return false;
	}
	for (FOptimusDeformerInstanceExecInfo& ExecInfo : ExecInfos)
	{
		const TArray<TObjectPtr<UComputeDataProvider>>& Providers = ExecInfo.ComputeGraphInstance.GetDataProviders();
		TestTrue(FString::Printf(TEXT("Graph %s has a provider for every data interface"), *ExecInfo.GraphName.ToString()),
			ExecInfo.ComputeGraph != nullptr && ExecInfo.ComputeGraph->ValidateProviders(Providers));
		for (int32 Index = 0; Index < Providers.Num(); ++Index)
		{
			TestNotNull(FString::Printf(TEXT("Graph %s provider %d exists"), *ExecInfo.GraphName.ToString(), Index), Providers[Index].Get());
		}
	}

	// Same graph on the component itself: the control that tells a test setup problem from an object host problem.
	UOptimusDeformerDynamicInstanceManager* ComponentManager = Cast<UOptimusDeformerDynamicInstanceManager>(Deformer->CreateInstanceOnObject(Component, Deformer->CreateSettingsInstanceOnObject(Component)));
	if (!TestNotNull(TEXT("CreateInstanceOnObject gives an instance manager for the component"), ComponentManager))
	{
		return false;
	}
	TestTrue(TEXT("The component's work runs on the GPU without falling back"), RunDeformerWork(ComponentManager, World->Scene, Component->GetFName()));
	TestTrue(TEXT("The host's work runs on the GPU without falling back, so every provider bound to the host is valid"), RunDeformerWork(Manager, World->Scene, Host->GetFName()));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

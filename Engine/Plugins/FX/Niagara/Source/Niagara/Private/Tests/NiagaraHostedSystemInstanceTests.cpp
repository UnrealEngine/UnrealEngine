// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/World.h"
#include "NiagaraCommon.h"
#include "NiagaraRuntimeTestWorld.h"
#include "NiagaraSceneComponentUtils.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace NiagaraHostedSystemInstanceTestsLocal
{
	using namespace UE::Niagara::RuntimeTest;

	const TCHAR* const TemplateSystemPath = TEXT("/Niagara/DefaultAssets/Templates/Systems/DirectionalBurst.DirectionalBurst");

	constexpr float TickStep = 1.0f / 30.0f;
	constexpr int32 MaxTicksToComplete = 300;

	/** Scene utils for an owner with no scene components: it names its owner (here the world) and resolves nothing else. */
	class FTestSceneComponentUtils final : public INiagaraSceneComponentUtils
	{
	public:
		explicit FTestSceneComponentUtils(UObject* InOwner) : WeakOwner(InOwner) {}

		virtual UObject* GetOwner() const override { return WeakOwner.Get(); }
		virtual UClass* FindPropertyInterface(UObject* SourceObject, FName InterfaceFullPath) const override { return nullptr; }
		virtual void ResolveStaticMesh(bool bRecurseParents, UObject*& OutComponent, UStaticMesh*& OutStaticMesh) const override {}
		virtual void ResolveStaticMesh(UObject* ObjectFrom, bool bRecurseParents, UObject*& OutComponent, UStaticMesh*& OutStaticMesh) const override {}
		virtual bool GetStaticMeshTransforms(UObject* Component, FTransform& OutComponentTransform, TArray<FTransform>& OutInstanceTransforms) const override { return false; }
		virtual FColorVertexBuffer* GetStaticMeshOverrideColors(UObject* Component, int32 LODIndex) const override { return nullptr; }
		virtual FPrimitiveComponentId GetPrimitiveSceneId(UObject* Component) const override { return FPrimitiveComponentId(); }
		virtual FVector GetPhysicsLinearVelocity(UObject* Component) const override { return FVector::ZeroVector; }
		virtual FNiagaraSceneComponentSocketUtils* CreateSocketUtils() const override { return nullptr; }

	private:
		TWeakObjectPtr<UObject> WeakOwner;
	};

	/**
	 * A minimal owner that is not a UNiagaraComponent, following the contract FNiagaraSystemInstance documents for one:
	 * it allocates through AllocateSystemInstanceWithoutComponent, binds the update context reset and destroy request
	 * delegates weakly, drops its instance when asked, restarts it on reset if it was playing, and checks
	 * IsBuiltAgainstStaleSystem before it reuses an instance it kept while stopped.
	 */
	class FTestHost : public TSharedFromThis<FTestHost>
	{
	public:
		FTestHost(UWorld& InWorld, UNiagaraSystem& InSystem, UObject* InOwner)
			: World(&InWorld)
			, System(&InSystem)
			, Owner(InOwner)
		{
		}

		~FTestHost()
		{
			Release();
		}

		/** Allocates and initialises a new instance; the host keeps no other. */
		bool Build()
		{
			check(!Instance.IsValid());
			UObject* OwnerObject = Owner.Get();
			FNiagaraSystemInstance::AllocateSystemInstanceWithoutComponent(Instance, *World, *System, OverrideParameters,
				MakeUnique<FTestSceneComponentUtils>(OwnerObject), ENiagaraTickBehavior::UsePrereqs);
			if (!Instance.IsValid())
			{
				return false;
			}
			Instance->Init(/*bInForceSolo*/ false);
			Instance->SetOnComplete(FNiagaraSystemInstance::FOnComplete::CreateSP(this, &FTestHost::HandleComplete));
			Instance->SetOnUpdateContextReset(FNiagaraOnUpdateContextReset::CreateSP(this, &FTestHost::HandleUpdateContextReset));
			Instance->SetOnDestroyInstanceRequest(FNiagaraOnDestroyInstanceRequest::CreateSP(this, &FTestHost::HandleDestroyRequest));
			++NumBuilds;
			return true;
		}

		/** Plays the effect, rebuilding first if there is no instance or the kept one is stale. */
		void Activate()
		{
			if (Instance.IsValid() && Instance->IsBuiltAgainstStaleSystem())
			{
				Release();
			}
			if (!Instance.IsValid() && !Build())
			{
				return;
			}
			bPlaying = true;
			Instance->Activate(FNiagaraSystemInstance::EResetMode::ResetAll);
		}

		void Deactivate()
		{
			bPlaying = false;
			if (Instance.IsValid())
			{
				Instance->Deactivate(/*bImmediate*/ false);
			}
		}

		void Release()
		{
			if (Instance.IsValid())
			{
				FNiagaraSystemInstance::DeallocateSystemInstance(Instance);
			}
			Instance = nullptr;
		}

		FNiagaraSystemInstance* Get() const { return Instance.Get(); }
		TWeakPtr<FNiagaraSystemInstance, ESPMode::ThreadSafe> GetWeak() const { return Instance; }

		int32 NumBuilds = 0;
		int32 NumCompletes = 0;
		int32 NumResets = 0;
		int32 NumDestroyRequests = 0;

	private:
		void HandleComplete(bool bExternalCompletion)
		{
			++NumCompletes;
		}

		void HandleDestroyRequest()
		{
			++NumDestroyRequests;
			Release();
		}

		void HandleUpdateContextReset()
		{
			++NumResets;
			if (bPlaying)
			{
				Activate();
			}
		}

		UWorld* World = nullptr;
		UNiagaraSystem* System = nullptr;
		TWeakObjectPtr<UObject> Owner;
		FNiagaraUserRedirectionParameterStore OverrideParameters;
		FNiagaraSystemInstancePtr Instance;
		bool bPlaying = false;
	};

	/** Ticks one step at a time until the host's instance completes; returns false if it did not within the bound. */
	bool TickUntilComplete(FNiagaraRuntimeTestWorld& TestWorld, const FTestHost& Host)
	{
		for (int32 Tick = 0; Tick < MaxTicksToComplete; ++Tick)
		{
			if (Host.Get() == nullptr || Host.Get()->IsComplete())
			{
				return Host.Get() != nullptr;
			}
			TestWorld.Tick(TickStep, TickStep);
		}
		return Host.Get() != nullptr && Host.Get()->IsComplete();
	}
}

/**
 * Componentless (hosted) system instances: an owner that is not a UNiagaraComponent allocates an instance with
 * AllocateSystemInstanceWithoutComponent, an override store and its own INiagaraSceneComponentUtils.
 *
 * Lifecycle: the instance activates, is ticked by the world (its age advances), completes after a deactivate and
 * notifies its owner, and once deallocated is deleted by the world manager and stops counting as a componentless
 * instance. Catches an instance that never ticks, never completes, or is never freed (the count gates every update
 * context's walk over all simulations).
 *
 * Revision: a host that kept a stopped instance must rebuild it after a reinit of its system. The kept instance sits in
 * no simulation, so only the system's instance revision can tell the host it is stale. Catches a kept instance that
 * still reads as current after a reinit, which would replay data the edit or compile replaced.
 *
 * Live reinit: an update context that reinitialises the system drops a playing hosted instance through its destroy
 * request and restarts it through its reset after the commit. Catches a hosted instance left running on recached data.
 *
 * Simulation needs a renderer, hence NonNullRHI.
 */
BEGIN_DEFINE_SPEC(FNiagaraHostedSystemInstanceSpec, "Niagara.Runtime.HostedInstance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	// Held strongly because BeforeEach, It and AfterEach can run in different frames, with garbage collection in between.
	TStrongObjectPtr<UNiagaraSystem> System;
	bool bOtherHostedInstances = false;
END_DEFINE_SPEC(FNiagaraHostedSystemInstanceSpec)

void FNiagaraHostedSystemInstanceSpec::Define()
{
	using namespace NiagaraHostedSystemInstanceTestsLocal;

	BeforeEach([this]()
	{
		UNiagaraSystem* Template = LoadCompiledTemplateSystem(TemplateSystemPath);
		if (!TestNotNull(TEXT("Fixture: the DirectionalBurst template loads, compiles and is ready to run"), Template))
		{
			return;
		}
		System.Reset(DuplicateObject<UNiagaraSystem>(Template, GetTransientPackage()));
		System->SetFlags(RF_Transient);
		System->RequestCompile(false);
		System->WaitForCompilationComplete(true, false);
		TestTrue(TEXT("Fixture: the private system is ready to run"), System->IsReadyToRun());
		bOtherHostedInstances = FNiagaraSystemInstance::HasAnyNotHostedByNiagaraComponent();
	});

	AfterEach([this]()
	{
		if (System.IsValid())
		{
			System->MarkAsGarbage();
		}
		System.Reset();
	});

	It(TEXT("allocates without a component, activates, ages with the world, completes on deactivate and is freed on release"), [this]()
	{
		if (!System.IsValid())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		TSharedRef<FTestHost> Host = MakeShared<FTestHost>(*TestWorld.GetWorld(), *System.Get(), TestWorld.GetWorld());

		Host->Activate();
		FNiagaraSystemInstance* Instance = Host->Get();
		if (!TestNotNull(TEXT("AllocateSystemInstanceWithoutComponent gives an instance"), Instance))
		{
			return;
		}
		TestFalse(TEXT("The instance knows it is not hosted by a UNiagaraComponent"), Instance->IsHostedByNiagaraComponent());
		TestTrue(TEXT("A live componentless instance is counted, so update contexts walk for it"), FNiagaraSystemInstance::HasAnyNotHostedByNiagaraComponent());
		TestTrue(TEXT("Activation requests the active state"), Instance->GetRequestedExecutionState() == ENiagaraExecutionState::Active);

		TestWorld.Tick(6.0f * TickStep, TickStep);
		TestTrue(TEXT("The world ticks the instance: its age advances"), Instance->GetAge() > 0.0f);
		TestFalse(TEXT("A playing instance is not complete"), Instance->IsComplete());

		Host->Deactivate();
		TestTrue(TEXT("After deactivate the instance completes within the tick bound"), TickUntilComplete(TestWorld, *Host));
		TestEqual(TEXT("Completion notifies the owner once"), Host->NumCompletes, 1);

		TWeakPtr<FNiagaraSystemInstance, ESPMode::ThreadSafe> WeakInstance = Host->GetWeak();
		Host->Release();
		TestWorld.Tick(TickStep, TickStep);
		TestFalse(TEXT("A released instance is deleted by the world manager's deferred queue"), WeakInstance.IsValid());
		if (!bOtherHostedInstances)
		{
			TestFalse(TEXT("A freed componentless instance is no longer counted"), FNiagaraSystemInstance::HasAnyNotHostedByNiagaraComponent());
		}

		TestWorld.Destroy(false);
	});

	It(TEXT("a kept stopped instance reads stale after its system is reinitialised, and the host rebuilds it on activation"), [this]()
	{
		if (!System.IsValid())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		TSharedRef<FTestHost> Host = MakeShared<FTestHost>(*TestWorld.GetWorld(), *System.Get(), TestWorld.GetWorld());

		Host->Activate();
		if (!TestNotNull(TEXT("Fixture: the host built an instance"), Host->Get()))
		{
			return;
		}
		TestWorld.Tick(3.0f * TickStep, TickStep);
		Host->Deactivate();
		if (!TestTrue(TEXT("Fixture: the instance completes and the host keeps it"), TickUntilComplete(TestWorld, *Host)))
		{
			return;
		}
		const FNiagaraSystemInstanceID KeptId = Host->Get()->GetId();
		TestFalse(TEXT("Before any change the kept instance reads as current"), Host->Get()->IsBuiltAgainstStaleSystem());

		{
			FNiagaraSystemUpdateContext UpdateContext;
			UpdateContext.Add(System.Get(), /*bReInit*/ true);
			UpdateContext.CommitUpdate();
		}

		if (!TestNotNull(TEXT("Fixture: a stopped host keeps its instance through the commit"), Host->Get()))
		{
			return;
		}
		TestTrue(TEXT("After a reinit of its system the kept instance reads as stale"), Host->Get()->IsBuiltAgainstStaleSystem());

		Host->Activate();
		FNiagaraSystemInstance* Rebuilt = Host->Get();
		if (!TestNotNull(TEXT("Activation after the reinit leaves the host with an instance"), Rebuilt))
		{
			return;
		}
		TestNotEqual(TEXT("The host rebuilt the stale instance instead of reusing it"), Rebuilt->GetId(), KeptId);
		TestFalse(TEXT("The rebuilt instance reads as current"), Rebuilt->IsBuiltAgainstStaleSystem());
		TestWorld.Tick(3.0f * TickStep, TickStep);
		TestTrue(TEXT("The rebuilt instance plays: its age advances"), Rebuilt->GetAge() > 0.0f);

		Host->Deactivate();
		TickUntilComplete(TestWorld, *Host);
		Host->Release();
		TestWorld.Destroy(false);
	});

	It(TEXT("a reinit of its system drops a playing instance through the destroy request and restarts it through the reset after the commit"), [this]()
	{
		if (!System.IsValid())
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		TSharedRef<FTestHost> Host = MakeShared<FTestHost>(*TestWorld.GetWorld(), *System.Get(), TestWorld.GetWorld());

		Host->Activate();
		if (!TestNotNull(TEXT("Fixture: the host built an instance"), Host->Get()))
		{
			return;
		}
		TestWorld.Tick(3.0f * TickStep, TickStep);
		const FNiagaraSystemInstanceID PlayingId = Host->Get()->GetId();

		{
			FNiagaraSystemUpdateContext UpdateContext;
			UpdateContext.Add(System.Get(), /*bReInit*/ true);
			TestEqual(TEXT("Adding the system asks the host to drop its playing instance"), Host->NumDestroyRequests, 1);
			TestEqual(TEXT("The reset waits for the commit"), Host->NumResets, 0);
			UpdateContext.CommitUpdate();
		}

		TestEqual(TEXT("The commit resets the host once"), Host->NumResets, 1);
		FNiagaraSystemInstance* Restarted = Host->Get();
		if (!TestNotNull(TEXT("After the commit the playing host has an instance again"), Restarted))
		{
			return;
		}
		TestNotEqual(TEXT("The restarted instance is a new one"), Restarted->GetId(), PlayingId);
		TestFalse(TEXT("The restarted instance was built after the revision moved"), Restarted->IsBuiltAgainstStaleSystem());
		TestWorld.Tick(3.0f * TickStep, TickStep);
		TestTrue(TEXT("The restarted instance plays: its age advances"), Restarted->GetAge() > 0.0f);

		Host->Deactivate();
		TickUntilComplete(TestWorld, *Host);
		Host->Release();
		TestWorld.Destroy(false);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

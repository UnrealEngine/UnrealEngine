// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DeformableEngineTestUtils.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "ChaosDeformable/DeformableComponentAdapter.h"
#include "ChaosDeformable/DeformableSimulationProxy.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableInputBuffer.h"
#include "ClothingSystemRuntimeTypes.h"
#include "HAL/IConsoleManager.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Chaos::Deformable::Private::ProxyTests
{
	/** Host adapter over an unregistered deformable component, with a scriptable teleport mode and sim mesh data gate. */
	class FDeformableProxyTestAdapter final : public IDeformableComponentAdapter
	{
	public:
		explicit FDeformableProxyTestAdapter(UDeformableComponent& InComponent)
			: Component(InComponent)
		{
		}

		virtual const USkinnedMeshComponent& GetOwnerComponent() const override { return Component; }
		virtual FCollisionSources& GetCollisionSources() const override { return Component.GetCollisionSources(); }
		virtual int32 GetSimulationGroupId(const UChaosDeformableAssetBase* /*Asset*/, int32 ModelIndex) const override { return ModelIndex; }
		virtual const FReferenceSkeleton* GetReferenceSkeleton() const override { return Component.GetAsset() ? &Component.GetAsset()->GetRefSkeleton() : nullptr; }
		virtual EClothingTeleportMode GetTeleportMode() const override { return TeleportMode; }
		virtual bool IsSimulationEnabled() const override { return true; }
		virtual bool IsSimulationSuspended() const override { return false; }
		virtual bool NeedsResetRestLengths() const override { return false; }
		virtual const FString& GetRestLengthsMorphTargetName() const override { return RestLengthsMorphTargetName; }
		virtual float GetGeometryScale() const override { return 1.f; }
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetPropertyCollections(const UChaosDeformableAssetBase* /*Asset*/, int32 /*ModelIndex*/) const override { return EmptyCollections; }
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetSolverPropertyCollections() const override { return EmptyCollections; }
		virtual bool HasAnySimulationMeshData(int32 /*LodIndex*/) const override { return bHasSimulationMeshData; }
		virtual TArray<const UDeformableAsset*> GetAssets() const override { return { Component.GetAsset() }; }

		EClothingTeleportMode TeleportMode = EClothingTeleportMode::None;
		bool bHasSimulationMeshData = true;

	private:
		UDeformableComponent& Component;
		FString RestLengthsMorphTargetName;
		TArray<TSharedPtr<const FManagedArrayCollection>> EmptyCollections;
	};

	/** Exposes the synchronous initialization that the owning component normally runs after construction. */
	class FDeformableProxyTestProxy final : public FDeformableSimulationProxy
	{
	public:
		using FDeformableSimulationProxy::FDeformableSimulationProxy;

		void InitializeSynchronously()
		{
			PostConstructorInternal(/*bAsyncInitialization = */ false);
		}
	};

	float GetProxyTestTeleportMultiplier()
	{
		const IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Cloth.MaxDeltaTimeTeleportMultiplier"));
		return CVar ? CVar->GetFloat() : 1.5f;
	}

	UDeformableComponent* MakeProxyTestComponent(UDeformableAsset* Asset)
	{
		UDeformableComponent* const Component = NewObject<UDeformableComponent>(GetTransientPackage());
		Component->SetAsset(Asset);
		return Component;
	}

	/** Uninitialized proxy over a scripted adapter wrapping an unregistered component with an empty built asset (no world). */
	struct FProxyTestSetup
	{
		FProxyTestSetup()
			: Asset(EngineTestUtils::MakeDeformableAsset({}))
			, Component(MakeProxyTestComponent(Asset.Get()))
			, Adapter(*Component)
			, Proxy(Adapter)
			, MaxDeltaTime(Proxy.GetMaxDeltaTime())
			, SmallDeltaTime(MaxDeltaTime * 0.5f)
			, ClampedDeltaTime(MaxDeltaTime * FMath::Min(1.2f, 0.5f * (1.f + GetProxyTestTeleportMultiplier())))
			, TeleportDeltaTime(MaxDeltaTime * (GetProxyTestTeleportMultiplier() + 1.f))
		{
		}

		bool Initialize(FAutomationTestBase& Test) const
		{
			return Test.TestTrue(TEXT("Max delta time is positive"), MaxDeltaTime > 0.f);
		}

		/** Run the teleport/reset decision of FillInputBuffer through the game thread refresh. */
		const ::Chaos::Softs::FUnifiedDeformableInputBuffer* FillBuffer(float DeltaTime)
		{
			Proxy.RefreshLatestInputBuffer_GameThread(DeltaTime);
			return Proxy.GetInputBuffer().Get();
		}

		TStrongObjectPtr<UDeformableAsset> Asset;
		TStrongObjectPtr<UDeformableComponent> Component;
		FDeformableProxyTestAdapter Adapter;
		FDeformableProxyTestProxy Proxy;
		const float MaxDeltaTime;
		const float SmallDeltaTime;
		const float ClampedDeltaTime;
		const float TeleportDeltaTime;
	};
}

// FDeformableSimulationProxy::FillInputBuffer teleport/reset decision table (through RefreshLatestInputBuffer_GameThread):
// teleport/reset flags, velocity scale and delta time clamping per teleport mode and delta time; pending reset is one-shot and survives gated frames

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableProxyContinuousSmallStepTest, "ChaosDeformable.Proxy.InputBuffer.ContinuousSmallStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableProxyContinuousSmallStepTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::ProxyTests;

	FProxyTestSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}

	const ::Chaos::Softs::FUnifiedDeformableInputBuffer* const Buffer = Setup.FillBuffer(Setup.SmallDeltaTime);
	UTEST_NOT_NULL(TEXT("Input buffer"), Buffer);
	TestFalse(TEXT("Not teleported"), Buffer->bIsTeleported);
	TestFalse(TEXT("Not reset"), Buffer->bReset);
	TestEqual(TEXT("Velocity scale"), Buffer->VelocityScale, 1.f);
	TestEqual(TEXT("Delta time"), Buffer->DeltaTime, Setup.SmallDeltaTime);
	TestEqual(TEXT("LOD index"), Buffer->LodIndex, 0);
	// No world, falls back to earth gravity
	TestEqual(TEXT("Earth gravity"), (float)Buffer->WorldGravity.Z, -981.f, 1.e-3f);
	TestTrue(TEXT("Component transform"), Buffer->ComponentTransform.Equals(Setup.Component->GetComponentTransform()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableProxyTeleportModeTest, "ChaosDeformable.Proxy.InputBuffer.TeleportMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableProxyTeleportModeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::ProxyTests;

	FProxyTestSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}

	Setup.Adapter.TeleportMode = EClothingTeleportMode::Teleport;
	const ::Chaos::Softs::FUnifiedDeformableInputBuffer* const Buffer = Setup.FillBuffer(Setup.SmallDeltaTime);
	UTEST_NOT_NULL(TEXT("Input buffer"), Buffer);
	TestTrue(TEXT("Teleported"), Buffer->bIsTeleported);
	TestFalse(TEXT("Not reset"), Buffer->bReset);
	TestEqual(TEXT("Velocity scale"), Buffer->VelocityScale, 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableProxyTeleportAndResetModeTest, "ChaosDeformable.Proxy.InputBuffer.TeleportAndResetMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableProxyTeleportAndResetModeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::ProxyTests;

	FProxyTestSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}

	Setup.Adapter.TeleportMode = EClothingTeleportMode::TeleportAndReset;
	const ::Chaos::Softs::FUnifiedDeformableInputBuffer* const Buffer = Setup.FillBuffer(Setup.SmallDeltaTime);
	UTEST_NOT_NULL(TEXT("Input buffer"), Buffer);
	TestTrue(TEXT("Teleported"), Buffer->bIsTeleported);
	TestTrue(TEXT("Reset"), Buffer->bReset);
	TestEqual(TEXT("Velocity scale"), Buffer->VelocityScale, 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableProxyLongStepClampedTest, "ChaosDeformable.Proxy.InputBuffer.LongStepClampedWithoutTeleport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableProxyLongStepClampedTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::ProxyTests;

	FProxyTestSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}

	const ::Chaos::Softs::FUnifiedDeformableInputBuffer* const Buffer = Setup.FillBuffer(Setup.ClampedDeltaTime);
	UTEST_NOT_NULL(TEXT("Input buffer"), Buffer);
	TestFalse(TEXT("Not teleported"), Buffer->bIsTeleported);
	TestEqual(TEXT("Delta time clamped"), Buffer->DeltaTime, Setup.MaxDeltaTime);
	TestEqual(TEXT("Velocity scale"), Buffer->VelocityScale, Setup.MaxDeltaTime / Setup.ClampedDeltaTime, 1.e-5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableProxyVeryLongStepTest, "ChaosDeformable.Proxy.InputBuffer.VeryLongStepTeleports",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableProxyVeryLongStepTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::ProxyTests;

	FProxyTestSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}

	const ::Chaos::Softs::FUnifiedDeformableInputBuffer* const Buffer = Setup.FillBuffer(Setup.TeleportDeltaTime);
	UTEST_NOT_NULL(TEXT("Input buffer"), Buffer);
	TestTrue(TEXT("Teleported"), Buffer->bIsTeleported);
	TestFalse(TEXT("Not reset"), Buffer->bReset);
	TestEqual(TEXT("Delta time clamped"), Buffer->DeltaTime, Setup.MaxDeltaTime);
	TestEqual(TEXT("Velocity scale"), Buffer->VelocityScale, 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableProxyZeroStepTest, "ChaosDeformable.Proxy.InputBuffer.ZeroStepHasNoVelocityScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableProxyZeroStepTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::ProxyTests;

	FProxyTestSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}

	const ::Chaos::Softs::FUnifiedDeformableInputBuffer* const Buffer = Setup.FillBuffer(0.f);
	UTEST_NOT_NULL(TEXT("Input buffer"), Buffer);
	TestFalse(TEXT("Not teleported"), Buffer->bIsTeleported);
	TestEqual(TEXT("Velocity scale"), Buffer->VelocityScale, 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableProxyPendingResetTest, "ChaosDeformable.Proxy.InputBuffer.PendingResetIsOneShot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableProxyPendingResetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::ProxyTests;

	FProxyTestSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}

	Setup.Proxy.InitializeSynchronously();
	Setup.Proxy.ForcePendingReset_GameThread();
	{
		const ::Chaos::Softs::FUnifiedDeformableInputBuffer* const Buffer = Setup.FillBuffer(Setup.SmallDeltaTime);
		UTEST_NOT_NULL(TEXT("First input buffer"), Buffer);
		TestTrue(TEXT("First frame teleported"), Buffer->bIsTeleported);
		TestTrue(TEXT("First frame reset"), Buffer->bReset);
		TestEqual(TEXT("First frame velocity scale"), Buffer->VelocityScale, 1.f);
	}
	{
		const ::Chaos::Softs::FUnifiedDeformableInputBuffer* const Buffer = Setup.FillBuffer(Setup.SmallDeltaTime);
		UTEST_NOT_NULL(TEXT("Second input buffer"), Buffer);
		TestFalse(TEXT("Second frame not teleported"), Buffer->bIsTeleported);
		TestFalse(TEXT("Second frame not reset"), Buffer->bReset);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableProxyGatedFrameTest, "ChaosDeformable.Proxy.InputBuffer.GatedFrameSkipsDecisionAndKeepsPendingReset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableProxyGatedFrameTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::ProxyTests;

	FProxyTestSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}

	Setup.Adapter.bHasSimulationMeshData = false;
	Setup.Adapter.TeleportMode = EClothingTeleportMode::TeleportAndReset;
	Setup.Proxy.InitializeSynchronously();
	Setup.Proxy.ForcePendingReset_GameThread();
	{
		const ::Chaos::Softs::FUnifiedDeformableInputBuffer* const Buffer = Setup.FillBuffer(Setup.SmallDeltaTime);
		UTEST_NOT_NULL(TEXT("Gated input buffer"), Buffer);
		TestFalse(TEXT("Gated frame not teleported"), Buffer->bIsTeleported);
		TestFalse(TEXT("Gated frame not reset"), Buffer->bReset);
		TestEqual(TEXT("Gated frame velocity scale"), Buffer->VelocityScale, 0.f);
		TestTrue(TEXT("Gated frame has no gravity"), Buffer->WorldGravity.IsZero());
		// Delta time, LOD and transform are always carried
		TestEqual(TEXT("Gated frame delta time"), Buffer->DeltaTime, Setup.SmallDeltaTime);
		TestEqual(TEXT("Gated frame LOD index"), Buffer->LodIndex, 0);
	}

	Setup.Adapter.bHasSimulationMeshData = true;
	Setup.Adapter.TeleportMode = EClothingTeleportMode::None;
	{
		const ::Chaos::Softs::FUnifiedDeformableInputBuffer* const Buffer = Setup.FillBuffer(Setup.SmallDeltaTime);
		UTEST_NOT_NULL(TEXT("Ungated input buffer"), Buffer);
		TestTrue(TEXT("Pending reset teleports"), Buffer->bIsTeleported);
		TestTrue(TEXT("Pending reset resets"), Buffer->bReset);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableProxyComponentTransformTest, "ChaosDeformable.Proxy.InputBuffer.ComponentTransformIsCarried",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableProxyComponentTransformTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::ProxyTests;

	FProxyTestSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}

	const FTransform Transform(FQuat(FVector::UpVector, 0.5), FVector(100., 200., 300.));
	Setup.Component->SetWorldTransform(Transform);
	const ::Chaos::Softs::FUnifiedDeformableInputBuffer* const Buffer = Setup.FillBuffer(Setup.SmallDeltaTime);
	UTEST_NOT_NULL(TEXT("Input buffer"), Buffer);
	TestTrue(TEXT("Component transform"), Buffer->ComponentTransform.Equals(Transform, 1.e-4));
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS

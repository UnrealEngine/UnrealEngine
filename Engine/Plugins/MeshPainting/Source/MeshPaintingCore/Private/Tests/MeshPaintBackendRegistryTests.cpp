// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "MeshPaintSession.h"
#include "MeshPaintTargetBackend.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingCore::Tests
{
	/** A backend that does nothing, to tell a registered backend from the CPU one. */
	class FFakeBackend final : public IMeshPaintTargetBackend
	{
	public:
		virtual bool BeginTarget(FMeshPaintTargetKey const& InKey) override
		{
			return false;
		}

		virtual void ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush) override
		{
		}

		virtual void UpdatePreview() override
		{
		}

		virtual void Commit(FMeshPaintCommitCompletion InOnComplete) override
		{
			if (InOnComplete)
			{
				InOnComplete();
			}
		}

		virtual void Cancel() override
		{
		}

		virtual void GetPaintedTargets(TArray<FMeshPaintTargetKey>& OutKeys) const override
		{
		}

		virtual TArray<FMeshPaintSample> Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance) const override
		{
			return TArray<FMeshPaintSample>();
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintBackendRegistryTest, "Editor.MeshPainting.Core.BackendRegistry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintBackendRegistryTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;

	IConsoleVariable* UseRegisteredBackends = IConsoleManager::Get().FindConsoleVariable(TEXT("MeshPaint.Core.UseRegisteredBackends"));
	if (!TestNotNull(TEXT("The console variable exists"), UseRegisteredBackends))
	{
		return false;
	}
	const int32 PreviousValue = UseRegisteredBackends->GetInt();

	// The fake is registered for vertex colors, which no module has a backend for. Registering it for mesh paint textures
	// would replace the GPU backend for the rest of the session.
	int32 FactoryCalls = 0;
	bool bFactoryAccepts = true;
	IMeshPaintTargetBackend const* LastFakeBackend = nullptr;
	EMeshPaintStrokeTarget LastTarget = EMeshPaintStrokeTarget::MeshPaintTexture;
	FMeshPaintBackendParams LastParams;
	RegisterBackendFactory(EMeshPaintStrokeTarget::VertexColor, [&FactoryCalls, &bFactoryAccepts, &LastFakeBackend, &LastTarget, &LastParams](const EMeshPaintStrokeTarget InTarget, FMeshPaintBackendParams const& InParams) -> TUniquePtr<IMeshPaintTargetBackend>
	{
		++FactoryCalls;
		LastTarget = InTarget;
		LastParams = InParams;
		if (!bFactoryAccepts)
		{
			return nullptr;
		}
		TUniquePtr<IMeshPaintTargetBackend> Backend = MakeUnique<Tests::FFakeBackend>();
		LastFakeBackend = Backend.Get();
		return Backend;
	},
	[&bFactoryAccepts]() -> bool
	{
		return bFactoryAccepts;
	});
	TestTrue(TEXT("A registered backend that accepts is available"), IsRegisteredBackendAvailable(EMeshPaintStrokeTarget::VertexColor));

	UseRegisteredBackends->SetWithCurrentPriority(0);
	TestTrue(TEXT("CPU by default"), CreateBackend(EMeshPaintStrokeTarget::VertexColor, FMeshPaintBackendParams()).IsValid());
	TestEqual(TEXT("Factory not called when disabled"), FactoryCalls, 0);

	// A caller with a session gets the registered backend whatever the console variable says.
	{
		FMeshPaintSession Session;
		FMeshPaintBackendParams Params;
		Params.LODIndex = 3;
		Params.UVChannel = 2;
		Params.Session = &Session;
		const TUniquePtr<IMeshPaintTargetBackend> Backend = CreateBackend(EMeshPaintStrokeTarget::VertexColor, Params);
		TestTrue(TEXT("A session selects the registered backend"), Backend.IsValid() && Backend.Get() == LastFakeBackend);
		TestEqual(TEXT("The factory was called for the session"), FactoryCalls, 1);
		TestTrue(TEXT("The factory is told the target"), LastTarget == EMeshPaintStrokeTarget::VertexColor);
		TestEqual(TEXT("The factory is given the LOD index"), LastParams.LODIndex, 3);
		TestEqual(TEXT("The factory is given the UV channel"), LastParams.UVChannel, 2);
		TestTrue(TEXT("The factory is given the session"), LastParams.Session == &Session);
		FactoryCalls = 0;
	}

	UseRegisteredBackends->SetWithCurrentPriority(1);
	{
		const TUniquePtr<IMeshPaintTargetBackend> Backend = CreateBackend(EMeshPaintStrokeTarget::VertexColor, FMeshPaintBackendParams());
		TestTrue(TEXT("Registered backend used"), Backend.IsValid() && Backend.Get() == LastFakeBackend);
	}
	{
		// The fake of the block above is gone, so its address says nothing here. That the factory is not called does.
		const int32 FactoryCallsBefore = FactoryCalls;
		const TUniquePtr<IMeshPaintTargetBackend> Backend = CreateBackend(EMeshPaintStrokeTarget::MeshPaintTexture, FMeshPaintBackendParams());
		TestTrue(TEXT("Other targets unaffected"), Backend.IsValid() && FactoryCalls == FactoryCallsBefore);
	}

	bFactoryAccepts = false;
	TestFalse(TEXT("A registered backend that declines is not available"), IsRegisteredBackendAvailable(EMeshPaintStrokeTarget::VertexColor));
	LastFakeBackend = nullptr;
	const int32 CallsBeforeDecline = FactoryCalls;
	TestTrue(TEXT("Falls back to CPU when the factory declines"), CreateBackend(EMeshPaintStrokeTarget::VertexColor, FMeshPaintBackendParams()).IsValid());
	TestEqual(TEXT("The declining factory was asked"), FactoryCalls, CallsBeforeDecline + 1);

	UnregisterBackendFactory(EMeshPaintStrokeTarget::VertexColor);
	TestTrue(TEXT("Falls back to CPU when unregistered"), CreateBackend(EMeshPaintStrokeTarget::VertexColor, FMeshPaintBackendParams()).IsValid());
	TestEqual(TEXT("An unregistered factory is not called"), FactoryCalls, CallsBeforeDecline + 1);
	TestFalse(TEXT("Nothing is available once unregistered"), IsRegisteredBackendAvailable(EMeshPaintStrokeTarget::VertexColor));

	UseRegisteredBackends->SetWithCurrentPriority(PreviousValue);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

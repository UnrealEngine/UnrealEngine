// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/RuntimeVirtualTextureComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshPaintCore.h"
#include "MeshPaintGpuSubsystem.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintPreview.h"
#include "MeshPaintSession.h"
#include "MeshPaintTextureAssets.h"
#include "MeshPaintStrokeUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"
#include "Tests/MeshPaintGpuTestUtils.h"
#include "UObject/Package.h"
#include "VT/VirtualTextureAdapter.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview
{
	constexpr int32 TextureSize = 64;
	const FColor StartColor(64, 64, 64, 255);
	/** Section 0 of the two section mesh, texel (25, 19) through UV 1. */
	const FVector DabLocation(-10.0, 20.0, 0.0);
	/** Far from the scene of the session, so no dab reaches it. */
	const FTransform FarTransform(FVector(5000.0, 0.0, 0.0));
	const FName ParameterName(TEXT("PaintTexture"));

	static UTexture2D* MakeFilledTexture()
	{
		return MakeTestTexture(FIntPoint(TextureSize, TextureSize), [](const int32 InX, const int32 InY)
		{
			return StartColor;
		});
	}

	/** A material that samples the texture. UV 1 of the two section mesh has no overlap, so its atlas bakes without a warning. */
	static UMaterial* MakeSamplingMaterial(UTexture* InTexture, const int32 InUVChannel = 0)
	{
		FTestTextureSample Sample;
		Sample.Texture = InTexture;
		Sample.UVChannel = InUVChannel;
		return MakeTestMaterial({ Sample });
	}

	/** Radius 5, strength 1, no falloff, red, alpha not written. */
	static FMeshPaintBrush MakeSmallDab()
	{
		FMeshPaintBrush Brush;
		Brush.Radius = 5.0f;
		Brush.Strength = 1.0f;
		Brush.Falloff = 0.0f;
		Brush.PaintColor = FLinearColor(1.0f, 0.0f, 0.0f, 1.0f);
		Brush.bWriteAlpha = false;
		return Brush;
	}

	/** The texture a material shows for a texture parameter on the game thread, its transient override included. */
	static UTexture* GetShownParameterTexture(UMaterialInterface* InMaterial, const FName InParameterName)
	{
		FMaterialResource const* Resource = InMaterial->GetMaterialResource(GMaxRHIShaderPlatform);
		if (Resource == nullptr)
		{
			return nullptr;
		}
		const FMaterialUniformView UniformExpressions = Resource->GetUniforms();
		for (int32 TypeIndex = 0; TypeIndex < NumMaterialTextureParameterTypes; ++TypeIndex)
		{
			const EMaterialTextureParameterType Type = (EMaterialTextureParameterType)TypeIndex;
			const TArrayView<const FMaterialTextureParameterInfo> Parameters = Resource->GetUniformTextureExpressions(Type);
			for (int32 ParameterIndex = 0; ParameterIndex < Parameters.Num(); ++ParameterIndex)
			{
				if (Parameters[ParameterIndex].GetParameterName() == InParameterName)
				{
					UTexture* Value = nullptr;
					UniformExpressions.GetGameThreadTextureValue(Type, ParameterIndex, InMaterial, *Resource, Value, true);
					return Value;
				}
			}
		}
		return nullptr;
	}

	/** Paints the small dab on a texture asset, previews it and ends the stroke. */
	static void RunPreviewedDab(TConstArrayView<UMeshComponent*> InComponents, UTexture2D* InTexture, const int32 InUVChannel, FVector const& InLocation,
		UE::MeshPaintingCore::FMeshPaintSession& InOutSession)
	{
		FMeshPaintTextureTarget Target;
		Target.Texture = InTexture;
		Target.UVChannel = InUVChannel;
		FMeshPaintStroke Stroke(InComponents, Target, MakeSmallDab(), INVTEXT("Texture asset preview test stroke"), &InOutSession);
		FMeshPaintDab Dab;
		Dab.Location = InLocation;
		Dab.Normal = FVector::UpVector;
		Stroke.ApplyDabs(MakeArrayView(&Dab, 1));
		Stroke.UpdatePreview();
		Stroke.End();
	}

	static UTextureRenderTarget2D* GetWorkingRenderTarget(UTexture const* InTexture)
	{
		FGpuWorkingTexture const* WorkingTexture = UMeshPaintGpuSubsystem::GetChecked().FindWorkingTexture(InTexture);
		return (WorkingTexture != nullptr) ? WorkingTexture->RenderTarget.Get() : nullptr;
	}

	/** True when the test can't run here, with the reason added as an info. */
	static bool ShouldSkip(FAutomationTestBase& InOutTest)
	{
		if (!CanRunGpuBackend())
		{
			InOutTest.AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
			return true;
		}
		if (MakeSamplingMaterial(MakeFilledTexture()) == nullptr)
		{
			InOutTest.AddInfo(TEXT("Skipped, materials can't be compiled here."));
			return true;
		}
		return false;
	}

	/**
	 * The two section mesh with slots { MA, MA } in the session, and a second scene, far away and not in the session, that uses
	 * M2. Both materials sample TA on UV 1. TA clamps on X and mirrors on Y.
	 */
	struct FBindingFixture
	{
		explicit FBindingFixture(FAutomationTestBase& InOutTest, const bool bInVirtualTexture = false)
		{
			Texture = MakeFilledTexture();
			// Waits for the build that making the texture started, before its properties change.
			Texture->PreEditChange(nullptr);
			Texture->AddressX = TA_Clamp;
			Texture->AddressY = TA_Mirror;
			if (bInVirtualTexture)
			{
				Texture->VirtualTextureStreaming = true;
			}
			Texture->PostEditChange();
			Texture->BlockOnAnyAsyncBuild();

			MaterialA = MakeSamplingMaterial(Texture, 1);
			Material2 = MakeSamplingMaterial(Texture, 1);
			Mesh = MakeTwoSectionTestMesh();
			if (!InOutTest.TestNotNull(TEXT("Material A"), MaterialA) || !InOutTest.TestNotNull(TEXT("Material 2"), Material2) || !InOutTest.TestNotNull(TEXT("The two section mesh"), Mesh))
			{
				return;
			}
			Scene = MakeUnique<FTestPaintScene>(Mesh, TArray<UMaterialInterface*>{ MaterialA, MaterialA });
			Scene2 = MakeUnique<FTestPaintScene>(Mesh, TArray<UMaterialInterface*>{ Material2, Material2 }, FarTransform);
			if (!InOutTest.TestNotNull(TEXT("The scene"), Scene->Component) || !InOutTest.TestNotNull(TEXT("Scene 2"), Scene2->Component))
			{
				return;
			}
			Scene->Texture = Texture;
			bValid = true;
		}

		UTexture2D* Texture = nullptr;
		UMaterial* MaterialA = nullptr;
		UMaterial* Material2 = nullptr;
		UStaticMesh* Mesh = nullptr;
		TUniquePtr<FTestPaintScene> Scene;
		TUniquePtr<FTestPaintScene> Scene2;
		bool bValid = false;
	};

	/** The checks of the binding tests, for a stroke ended or cancelled. The override is the render target, or an adapter over it with bInVirtualTexture. */
	static void TestBindingLifetime(FAutomationTestBase& InOutTest, FBindingFixture& InOutFixture, const bool bInCancel, const bool bInVirtualTexture)
	{
		const FString What = bInCancel ? TEXT("Cancel") : TEXT("End");
		UTexture2D* Texture = InOutFixture.Texture;
		UMeshComponent* Components[] = { InOutFixture.Scene->Component };
		{
			UE::MeshPaintingCore::FMeshPaintSession Session;
			Session.SetComponents(Components);
			FMeshPaintPreviewState& PreviewState = FMeshPaintPreviewState::FindOrAdd(Session);

			UTexture* Override = nullptr;
			{
				FMeshPaintTextureTarget Target;
				Target.Texture = Texture;
				Target.UVChannel = 1;
				FMeshPaintStroke Stroke(Components, Target, MakeSmallDab(), INVTEXT("Texture asset preview test stroke"), &Session);
				FMeshPaintDab Dab;
				Dab.Location = DabLocation;
				Dab.Normal = FVector::UpVector;
				Stroke.ApplyDabs(MakeArrayView(&Dab, 1));
				Stroke.UpdatePreview();

				UTextureRenderTarget2D* RenderTarget = GetWorkingRenderTarget(Texture);
				if (!InOutTest.TestNotNull(*FString::Printf(TEXT("%s: the texture has a working render target"), *What), RenderTarget))
				{
					Stroke.Cancel();
					return;
				}
				InOutTest.TestEqual(*FString::Printf(TEXT("%s: one preview"), *What), PreviewState.GetNumPreviews(), 1);
				Override = GetMaterialTextureOverride(InOutFixture.MaterialA, Texture);
				if (bInVirtualTexture)
				{
					UVirtualTextureAdapter* Adapter = Cast<UVirtualTextureAdapter>(Override);
					InOutTest.TestTrue(*FString::Printf(TEXT("%s: MA shows a virtual texture adapter over the render target"), *What), Adapter != nullptr && Adapter->Texture == RenderTarget);
				}
				else
				{
					InOutTest.TestTrue(*FString::Printf(TEXT("%s: MA shows the render target"), *What), Override == RenderTarget);
				}
				InOutTest.TestTrue(*FString::Printf(TEXT("%s: M2, outside the session, shows the same override"), *What), Override != nullptr && GetMaterialTextureOverride(InOutFixture.Material2, Texture) == Override);
				InOutTest.TestNull(*FString::Printf(TEXT("%s: the mesh paint override of the component is not set"), *What), InOutFixture.Scene->Component->MeshPaintTextureOverride.Get());
				InOutTest.TestNull(*FString::Printf(TEXT("%s: a texture asset preview holds no placeholder"), *What), PreviewState.GetPlaceholderTexture());
				InOutTest.TestEqual(*FString::Printf(TEXT("%s: the render target clamps on X"), *What), (int32)RenderTarget->AddressX, (int32)TA_Clamp);
				InOutTest.TestEqual(*FString::Printf(TEXT("%s: the render target mirrors on Y"), *What), (int32)RenderTarget->AddressY, (int32)TA_Mirror);

				if (bInCancel)
				{
					Stroke.Cancel();
				}
				else
				{
					Stroke.End();
				}
			}
			InOutTest.TestTrue(*FString::Printf(TEXT("%s: the override on MA stays after the stroke"), *What), Override != nullptr && GetMaterialTextureOverride(InOutFixture.MaterialA, Texture) == Override);
			InOutTest.TestTrue(*FString::Printf(TEXT("%s: the override on M2 stays after the stroke"), *What), Override != nullptr && GetMaterialTextureOverride(InOutFixture.Material2, Texture) == Override);
			Session.Tick();
			InOutTest.TestTrue(*FString::Printf(TEXT("%s: the override on MA stays through a tick"), *What), Override != nullptr && GetMaterialTextureOverride(InOutFixture.MaterialA, Texture) == Override);
		}
		InOutTest.TestNull(*FString::Printf(TEXT("%s: no override on MA once the session ends"), *What), GetMaterialTextureOverride(InOutFixture.MaterialA, Texture));
		InOutTest.TestNull(*FString::Printf(TEXT("%s: no override on M2 once the session ends"), *What), GetMaterialTextureOverride(InOutFixture.Material2, Texture));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewOverrideHelperTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.OverrideHelper", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewOverrideHelperTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	UTexture2D* Texture = MakeFilledTexture();
	UTexture2D* Other = MakeFilledTexture();
	UTexture2D* Unrelated = MakeFilledTexture();
	UMaterial* Material = MakeSamplingMaterial(Texture);
	if (Material == nullptr)
	{
		AddInfo(TEXT("Skipped, materials can't be compiled here."));
		return true;
	}
	UMaterialInstanceConstant* Instance = NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient);
	Instance->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(Material);
	Instance->PostEditChange();
	const ERHIFeatureLevel::Type FeatureLevel = GMaxRHIFeatureLevel;

	TestNull(TEXT("Material: no override before any override"), Tests::GetMaterialTextureOverride(Material, Texture));
	TestNull(TEXT("Instance: no override before any override"), Tests::GetMaterialTextureOverride(Instance, Texture));
	TestNull(TEXT("Material: no override for a texture it does not sample"), Tests::GetMaterialTextureOverride(Material, Unrelated));

	Material->OverrideTexture(Texture, Other, FeatureLevel);
	TestTrue(TEXT("Material: the override is seen"), Tests::GetMaterialTextureOverride(Material, Texture) == Other);
	TestTrue(TEXT("Instance: the override of its parent is seen"), Tests::GetMaterialTextureOverride(Instance, Texture) == Other);
	TestNull(TEXT("Material: still no override for a texture it does not sample"), Tests::GetMaterialTextureOverride(Material, Unrelated));

	Material->OverrideTexture(Texture, nullptr, FeatureLevel);
	TestNull(TEXT("Material: no override once it is removed"), Tests::GetMaterialTextureOverride(Material, Texture));
	TestNull(TEXT("Instance: no override once it is removed from its parent"), Tests::GetMaterialTextureOverride(Instance, Texture));

	Instance->OverrideTexture(Texture, Other, FeatureLevel);
	TestTrue(TEXT("Instance: an override made through the instance is seen"), Tests::GetMaterialTextureOverride(Instance, Texture) == Other);
	Instance->OverrideTexture(Texture, nullptr, FeatureLevel);
	TestNull(TEXT("Instance: no override once the instance removes it"), Tests::GetMaterialTextureOverride(Instance, Texture));
	TestNull(TEXT("Material: no override left behind by the instance"), Tests::GetMaterialTextureOverride(Material, Texture));

	// An instance with its own static permutation resource keeps its overrides on that resource.
	UMaterial* SwitchMaterial = Tests::MakeTestMaterial({ Tests::FTestTextureSample{ Texture } }, /*bInStaticSwitch*/ true);
	if (!TestNotNull(TEXT("The static switch material"), SwitchMaterial))
	{
		return false;
	}
	UMaterialInstanceConstant* StaticInstance = Tests::MakeTestMaterialInstance(SwitchMaterial, NAME_None, nullptr, /*bInOwnStaticPermutation*/ true);
	if (!TestTrue(TEXT("The static permutation instance has its own resource"), StaticInstance->bHasStaticPermutationResource))
	{
		return false;
	}
	TestNull(TEXT("Static instance: no override before any override"), Tests::GetMaterialTextureOverride(StaticInstance, Texture));
	StaticInstance->OverrideTexture(Texture, Other, FeatureLevel);
	TestTrue(TEXT("Static instance: an override made through the instance is seen"), Tests::GetMaterialTextureOverride(StaticInstance, Texture) == Other);
	TestNull(TEXT("Static instance: its override does not reach the parent"), Tests::GetMaterialTextureOverride(SwitchMaterial, Texture));
	StaticInstance->OverrideTexture(Texture, nullptr, FeatureLevel);
	TestNull(TEXT("Static instance: no override once the instance removes it"), Tests::GetMaterialTextureOverride(StaticInstance, Texture));
	SwitchMaterial->OverrideTexture(Texture, Other, FeatureLevel);
	TestNull(TEXT("Static instance: an override on the parent does not reach it"), Tests::GetMaterialTextureOverride(StaticInstance, Texture));
	SwitchMaterial->OverrideTexture(Texture, nullptr, FeatureLevel);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewBindingTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.Binding", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewBindingTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	FBindingFixture Fixture(*this);
	if (!Fixture.bValid)
	{
		return false;
	}
	TestBindingLifetime(*this, Fixture, /*bInCancel*/ false, /*bInVirtualTexture*/ false);
	TestBindingLifetime(*this, Fixture, /*bInCancel*/ true, /*bInVirtualTexture*/ false);
	return true;
}

// Named apart from Binding: a test whose full path is a prefix of another's does not run.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewVirtualTextureTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.VirtualTexture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewVirtualTextureTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	FBindingFixture Fixture(*this, /*bInVirtualTexture*/ true);
	if (!Fixture.bValid)
	{
		return false;
	}
	if (!Fixture.Texture->IsCurrentlyVirtualTextured())
	{
		AddInfo(TEXT("Skipped, the test texture is not virtual textured here."));
		return true;
	}
	TestBindingLifetime(*this, Fixture, /*bInCancel*/ false, /*bInVirtualTexture*/ true);
	TestBindingLifetime(*this, Fixture, /*bInCancel*/ true, /*bInVirtualTexture*/ true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewSourceRewrittenTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.SourceRewritten", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewSourceRewrittenTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	FBindingFixture Fixture(*this);
	if (!Fixture.bValid)
	{
		return false;
	}
	UTexture2D* Texture = Fixture.Texture;
	UMeshComponent* Components[] = { Fixture.Scene->Component };
	{
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		const FImage StartImage = Tests::GetSourceImage(Texture);
		RunPreviewedDab(Components, Texture, 1, DabLocation, Session);
		UTexture* Override = Tests::GetMaterialTextureOverride(Fixture.MaterialA, Texture);
		TestNotNull(TEXT("MA shows an override after the stroke"), Override);

		// The texture goes back to its old content behind the session's back, as the undo of a stroke does.
		Texture->PreEditChange(nullptr);
		Texture->GetPartial<FTextureBuildData>().Source.Init(FImageView(StartImage));
		Texture->PostEditChange();
		TestTrue(TEXT("The GPU copy is out of date right after the texture changed"), Fixture.Scene->CountWorkingTexelsDifferentFromSource() > 0);
		Session.Tick();
		TestEqual(TEXT("A tick brings the GPU copy back in line with the texture"), Fixture.Scene->CountWorkingTexelsDifferentFromSource(), 0);
		TestTrue(TEXT("The override on MA is unchanged through the refresh"), Override != nullptr && Tests::GetMaterialTextureOverride(Fixture.MaterialA, Texture) == Override);
	}
	TestNull(TEXT("No override on MA once the session ends"), Tests::GetMaterialTextureOverride(Fixture.MaterialA, Texture));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewSourceComponentDestroyedTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.SourceComponentDestroyed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewSourceComponentDestroyedTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	FBindingFixture Fixture(*this);
	if (!Fixture.bValid)
	{
		return false;
	}
	UTexture2D* Texture = Fixture.Texture;
	// The binding is made while the first component lives, and scene 2 stays in the session after it is destroyed.
	UMeshComponent* Components[] = { Fixture.Scene->Component, Fixture.Scene2->Component };
	{
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		UMeshComponent* PaintedComponents[] = { Fixture.Scene->Component };
		RunPreviewedDab(PaintedComponents, Texture, 1, DabLocation, Session);
		UTextureRenderTarget2D* OldRenderTarget = GetWorkingRenderTarget(Texture);
		TestTrue(TEXT("MA shows the render target"), OldRenderTarget != nullptr && Tests::GetMaterialTextureOverride(Fixture.MaterialA, Texture) == OldRenderTarget);

		Fixture.Scene->DestroyActor();

		// A source of another size makes the working render target again at the next refresh.
		constexpr int32 NewSize = TextureSize / 2;
		TArray<FColor> Texels;
		Texels.Init(StartColor, NewSize * NewSize);
		Texture->PreEditChange(nullptr);
		Texture->GetPartial<FTextureBuildData>().Source.Init(NewSize, NewSize, 1, 1, TSF_BGRA8, (uint8 const*)Texels.GetData());
		Texture->PostEditChange();
		Session.Tick();

		UTextureRenderTarget2D* NewRenderTarget = GetWorkingRenderTarget(Texture);
		if (!TestTrue(TEXT("The working render target was made again"), NewRenderTarget != nullptr && NewRenderTarget != OldRenderTarget))
		{
			return false;
		}
		TestTrue(TEXT("After a tick, MA shows the new render target"), Tests::GetMaterialTextureOverride(Fixture.MaterialA, Texture) == NewRenderTarget);
		TestTrue(TEXT("After a tick, M2 shows the new render target"), Tests::GetMaterialTextureOverride(Fixture.Material2, Texture) == NewRenderTarget);
	}
	TestNull(TEXT("No override on MA once the session ends"), Tests::GetMaterialTextureOverride(Fixture.MaterialA, Texture));
	TestNull(TEXT("No override on M2 once the session ends"), Tests::GetMaterialTextureOverride(Fixture.Material2, Texture));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewAllComponentsDestroyedTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.AllComponentsDestroyed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewAllComponentsDestroyedTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	FBindingFixture Fixture(*this);
	if (!Fixture.bValid)
	{
		return false;
	}
	UTexture2D* Texture = Fixture.Texture;
	UMeshComponent* Components[] = { Fixture.Scene->Component };
	{
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		RunPreviewedDab(Components, Texture, 1, DabLocation, Session);
		UTextureRenderTarget2D* OldRenderTarget = GetWorkingRenderTarget(Texture);
		TestTrue(TEXT("MA shows the render target"), OldRenderTarget != nullptr && Tests::GetMaterialTextureOverride(Fixture.MaterialA, Texture) == OldRenderTarget);

		// The session is left without a live component, and the working render target is made again.
		Fixture.Scene->DestroyActor();
		constexpr int32 NewSize = TextureSize / 2;
		TArray<FColor> Texels;
		Texels.Init(StartColor, NewSize * NewSize);
		Texture->PreEditChange(nullptr);
		Texture->GetPartial<FTextureBuildData>().Source.Init(NewSize, NewSize, 1, 1, TSF_BGRA8, (uint8 const*)Texels.GetData());
		Texture->PostEditChange();
		Session.Tick();

		UTextureRenderTarget2D* NewRenderTarget = GetWorkingRenderTarget(Texture);
		TestTrue(TEXT("The working render target was made again"), NewRenderTarget != nullptr && NewRenderTarget != OldRenderTarget);
		// The old render target is about to be collected, and a material holds its override as a raw pointer.
		TestNull(TEXT("Without a live component, MA falls back to the paint texture"), Tests::GetMaterialTextureOverride(Fixture.MaterialA, Texture));
		TestNull(TEXT("Without a live component, M2 falls back to the paint texture"), Tests::GetMaterialTextureOverride(Fixture.Material2, Texture));
	}
	TestNull(TEXT("No override on MA once the session ends"), Tests::GetMaterialTextureOverride(Fixture.MaterialA, Texture));
	return true;
}

namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview
{
	/** The texture parameter value an instance holds itself, null when it holds none. */
	static UTexture* GetInstanceParameterValue(UMaterialInstance const* InInstance, const FName InParameterName)
	{
		for (FTextureParameterValue const& Value : InInstance->TextureParameterValues)
		{
			if (Value.ParameterInfo.Name == InParameterName)
			{
				return Value.ParameterValue;
			}
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewStaticInstanceHoldsTextureTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.StaticInstanceHoldsTexture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewStaticInstanceHoldsTextureTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	// An instance with its own static permutation that holds TA as its own parameter value. It owns its material resource, so a
	// transient override on that resource shows the preview, and the saved parameter value of the instance keeps TA.
	UTexture2D* Texture = MakeFilledTexture();
	UTexture2D* TextureB = MakeFilledTexture();
	Tests::FTestTextureSample ParameterSample;
	ParameterSample.Texture = TextureB;
	ParameterSample.UVChannel = 1;
	ParameterSample.ParameterName = ParameterName;
	UMaterial* ParameterMaterial = Tests::MakeTestMaterial({ ParameterSample }, /*bInStaticSwitch*/ true);
	UMaterial* MaterialB = MakeSamplingMaterial(TextureB, 1);
	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("The parameter material"), ParameterMaterial) || !TestNotNull(TEXT("Material B"), MaterialB) || !TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	UMaterialInstanceConstant* Instance = Tests::MakeTestMaterialInstance(ParameterMaterial, ParameterName, Texture, /*bInOwnStaticPermutation*/ true);
	if (!TestTrue(TEXT("The instance has its own static permutation resource"), Instance->bHasStaticPermutationResource))
	{
		return false;
	}
	Tests::FTestPaintScene Scene(Mesh, { Instance, MaterialB });
	if (!TestNotNull(TEXT("The instance scene"), Scene.Component))
	{
		return false;
	}

	UMeshComponent* Components[] = { Scene.Component };
	{
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		RunPreviewedDab(Components, Texture, 1, DabLocation, Session);
		const FImage Image = Tests::GetSourceImage(Texture);
		TestTrue(TEXT("The stroke is painted: texel (25, 19) changed"), Image.AsBGRA8()[19 * Image.SizeX + 25] != StartColor);
		TestTrue(TEXT("During the preview, the parameter value of the instance is still TA"), GetInstanceParameterValue(Instance, ParameterName) == Texture);
		UTexture* Shown = GetShownParameterTexture(Instance, ParameterName);
		TestTrue(TEXT("During the preview, the instance shows the preview texture"), Shown != nullptr && Shown != Texture);
	}
	TestTrue(TEXT("Once the session ends, the parameter value of the instance is TA"), GetInstanceParameterValue(Instance, ParameterName) == Texture);
	TestNull(TEXT("Once the session ends, no override on the instance"), Tests::GetMaterialTextureOverride(Instance, Texture));
	TestTrue(TEXT("Once the session ends, the instance shows TA"), GetShownParameterTexture(Instance, ParameterName) == Texture);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewStaticInstanceChildTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.StaticInstanceChildWithOtherTexture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewStaticInstanceChildTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	// An instance with its own static permutation holds TA, its child without one sets the parameter to TC. The child renders
	// through the instance's resource, so the preview's transient override shows on it too, but its meshes must not count as
	// sampling TA, or the next stroke paints them into TA.
	UTexture2D* Texture = MakeFilledTexture();
	UTexture2D* TextureB = MakeFilledTexture();
	UTexture2D* TextureC = MakeFilledTexture();
	Tests::FTestTextureSample ParameterSample;
	ParameterSample.Texture = TextureB;
	ParameterSample.UVChannel = 1;
	ParameterSample.ParameterName = ParameterName;
	UMaterial* ParameterMaterial = Tests::MakeTestMaterial({ ParameterSample }, /*bInStaticSwitch*/ true);
	UMaterial* MaterialB = MakeSamplingMaterial(TextureB, 1);
	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("The parameter material"), ParameterMaterial) || !TestNotNull(TEXT("Material B"), MaterialB) || !TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	UMaterialInstanceConstant* Instance = Tests::MakeTestMaterialInstance(ParameterMaterial, ParameterName, Texture, /*bInOwnStaticPermutation*/ true);
	UMaterialInstanceConstant* Child = Tests::MakeTestMaterialInstance(Instance, ParameterName, TextureC);
	if (!TestTrue(TEXT("The instance has its own static permutation, the child doesn't"), Instance->bHasStaticPermutationResource && !Child->bHasStaticPermutationResource))
	{
		return false;
	}
	Tests::FTestPaintScene Scene(Mesh, { Instance, MaterialB });
	Tests::FTestPaintScene ChildScene(Mesh, { Child, MaterialB }, FTransform(FVector(0.0, 3000.0, 0.0)));
	if (!TestTrue(TEXT("The scenes"), Scene.Component != nullptr && ChildScene.Component != nullptr))
	{
		return false;
	}

	UMeshComponent* Components[] = { Scene.Component };
	{
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		RunPreviewedDab(Components, Texture, 1, DabLocation, Session);
		TArray<int32> InstanceSlots;
		UE::MeshPaintingCore::FindMaterialIndicesSamplingTexture(Scene.Component, Texture, InstanceSlots);
		TestTrue(TEXT("During the preview, the instance's slot still samples TA"), InstanceSlots.Contains(0));
		TArray<int32> ChildSlots;
		UE::MeshPaintingCore::FindMaterialIndicesSamplingTexture(ChildScene.Component, Texture, ChildSlots);
		TestFalse(TEXT("During the preview, the child holding TC does not sample TA"), ChildSlots.Contains(0));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewStaticInstanceInheritsTextureTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.StaticInstanceInheritsTexture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewStaticInstanceInheritsTextureTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	// An instance with its own static permutation that takes TA from its parent's parameter default.
	UTexture2D* Texture = MakeFilledTexture();
	Tests::FTestTextureSample ParameterSample;
	ParameterSample.Texture = Texture;
	ParameterSample.UVChannel = 1;
	ParameterSample.ParameterName = ParameterName;
	UMaterial* ParameterMaterial = Tests::MakeTestMaterial({ ParameterSample }, /*bInStaticSwitch*/ true);
	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("The parameter material"), ParameterMaterial) || !TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	UMaterialInstanceConstant* Instance = Tests::MakeTestMaterialInstance(ParameterMaterial, NAME_None, nullptr, /*bInOwnStaticPermutation*/ true);
	if (!TestTrue(TEXT("The instance has its own static permutation resource"), Instance->bHasStaticPermutationResource))
	{
		return false;
	}
	const int32 NumParameterValues = Instance->TextureParameterValues.Num();
	TestNull(TEXT("The instance holds no texture parameter value"), GetInstanceParameterValue(Instance, ParameterName));
	Tests::FTestPaintScene Scene(Mesh, { Instance, Instance });
	if (!TestNotNull(TEXT("The instance scene"), Scene.Component))
	{
		return false;
	}

	UMeshComponent* Components[] = { Scene.Component };
	{
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		RunPreviewedDab(Components, Texture, 1, DabLocation, Session);
		UTextureRenderTarget2D* RenderTarget = GetWorkingRenderTarget(Texture);
		TestTrue(TEXT("The preview shows on the instance"), RenderTarget != nullptr && Tests::GetMaterialTextureOverride(Instance, Texture) == RenderTarget);
		TestTrue(TEXT("The instance shows the render target"), RenderTarget != nullptr && GetShownParameterTexture(Instance, ParameterName) == RenderTarget);
		TestTrue(TEXT("During the preview, the parameter values of the instance are untouched"), Instance->TextureParameterValues.Num() == NumParameterValues && GetInstanceParameterValue(Instance, ParameterName) == nullptr);
		// The instance now reports the render target as the texture it uses. The next stroke of the session must still find its sections.
		TestFalse(TEXT("During the preview, the sections of the instance still sample TA"), UE::MeshPaintingCore::FindSectionsSamplingTexture(Scene.Component, Texture).SectionIndices.IsEmpty());
	}
	TestNull(TEXT("Once the session ends, no override on the instance"), Tests::GetMaterialTextureOverride(Instance, Texture));
	TestTrue(TEXT("Once the session ends, the instance shows TA"), GetShownParameterTexture(Instance, ParameterName) == Texture);
	TestTrue(TEXT("Once the session ends, the parameter values of the instance are untouched"), Instance->TextureParameterValues.Num() == NumParameterValues && GetInstanceParameterValue(Instance, ParameterName) == nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewReplacedParentValueTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.ReplacedParentValue", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewReplacedParentValueTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}

	// A parent instance sets the parameter to TA, the instance on the component replaces it with TB. Nothing samples TA.
	UTexture2D* Texture = MakeFilledTexture();
	UTexture2D* TextureB = MakeFilledTexture();
	UTexture2D* DefaultTexture = MakeFilledTexture();
	Tests::FTestTextureSample ParameterSample;
	ParameterSample.Texture = DefaultTexture;
	ParameterSample.UVChannel = 1;
	ParameterSample.ParameterName = ParameterName;
	UMaterial* ParameterMaterial = Tests::MakeTestMaterial({ ParameterSample });
	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("The parameter material"), ParameterMaterial) || !TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	UMaterialInstanceConstant* ParentInstance = Tests::MakeTestMaterialInstance(ParameterMaterial, ParameterName, Texture);
	UMaterialInstanceConstant* Instance = Tests::MakeTestMaterialInstance(ParentInstance, ParameterName, TextureB);
	Tests::FTestPaintScene Scene(Mesh, { Instance, Instance });
	if (!TestNotNull(TEXT("The instance scene"), Scene.Component))
	{
		return false;
	}

	UE::MeshPaintingCore::Private::FAdapterCache AdapterCache;
	const auto FindAdapter = [&AdapterCache](UMeshComponent* InComponent) -> IMeshPaintComponentAdapter const*
	{
		return AdapterCache.FindOrCreate(InComponent, 0).Get();
	};
	UMeshComponent* Components[] = { Scene.Component };
	const UE::MeshPaintingCore::FTextureAssetChoices Choices = UE::MeshPaintingCore::FindPaintableTextureAssets(Components, FindAdapter, nullptr, 0);
	const bool bListsTexture = Choices.Textures.ContainsByPredicate([Texture](FPaintableTexture const& InEntry) { return InEntry.Texture == Texture; });
	const bool bListsTextureB = Choices.Textures.ContainsByPredicate([TextureB](FPaintableTexture const& InEntry) { return InEntry.Texture == TextureB; });
	TestTrue(TEXT("The value of the component's instance is listed"), bListsTextureB);
	TestFalse(TEXT("The replaced value of the parent instance is not listed"), bListsTexture);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewMaterialInstanceTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.MaterialInstance", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewMaterialInstanceTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	// Review Focus 1: the texture reaches slot 0 only through an instance parameter override, the parent's default is TB.
	UTexture2D* Texture = MakeFilledTexture();
	UTexture2D* TextureB = MakeFilledTexture();
	Tests::FTestTextureSample ParameterSample;
	ParameterSample.Texture = TextureB;
	ParameterSample.UVChannel = 1;
	ParameterSample.ParameterName = ParameterName;
	UMaterial* ParameterMaterial = Tests::MakeTestMaterial({ ParameterSample });
	UMaterial* MaterialB = MakeSamplingMaterial(TextureB, 1);
	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("The parameter material"), ParameterMaterial) || !TestNotNull(TEXT("Material B"), MaterialB) || !TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	UMaterialInstanceConstant* Instance = Tests::MakeTestMaterialInstance(ParameterMaterial, ParameterName, Texture);
	Tests::FTestPaintScene Scene(Mesh, { Instance, MaterialB });
	if (!TestNotNull(TEXT("The instance scene"), Scene.Component))
	{
		return false;
	}
	TestTrue(TEXT("Before the preview, the instance shows TA"), GetShownParameterTexture(Instance, ParameterName) == Texture);
	TestTrue(TEXT("Before the preview, the parent shows TB"), GetShownParameterTexture(ParameterMaterial, ParameterName) == TextureB);

	// This pins a known limit. A texture that reaches the material only through an instance parameter override is painted, but
	// shows the stroke only once it is committed, because the global override matches a material's texture slots by their
	// default texture. The owner decides how to lift it. When the preview shows on the instance, this test fails, update it.
	AddExpectedMessage(TEXT("shows when it is committed: its materials take the texture from a material instance parameter"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	UMeshComponent* Components[] = { Scene.Component };
	{
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		RunPreviewedDab(Components, Texture, 1, DabLocation, Session);
		const FImage Image = Tests::GetSourceImage(Texture);
		TestTrue(TEXT("The stroke is painted: texel (25, 19) changed"), Image.AsBGRA8()[19 * Image.SizeX + 25] != StartColor);
		TestEqual(TEXT("One preview"), FMeshPaintPreviewState::FindOrAdd(Session).GetNumPreviews(), 1);
		UTextureRenderTarget2D* RenderTarget = GetWorkingRenderTarget(Texture);
		TestNotNull(TEXT("The texture has a working render target"), RenderTarget);
		TestNull(TEXT("Known limit: no override on the instance"), Tests::GetMaterialTextureOverride(Instance, Texture));
		TestNull(TEXT("Known limit: no override on the parent"), Tests::GetMaterialTextureOverride(ParameterMaterial, Texture));
		TestTrue(TEXT("Known limit: the instance still shows TA during the preview"), GetShownParameterTexture(Instance, ParameterName) == Texture);
	}
	TestNull(TEXT("No override on the instance once the session ends"), Tests::GetMaterialTextureOverride(Instance, Texture));
	TestNull(TEXT("No override on the parent once the session ends"), Tests::GetMaterialTextureOverride(ParameterMaterial, Texture));
	TestTrue(TEXT("Once the session ends, the instance shows TA"), GetShownParameterTexture(Instance, ParameterName) == Texture);
	TestTrue(TEXT("Once the session ends, the parent shows TB"), GetShownParameterTexture(ParameterMaterial, ParameterName) == TextureB);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewBothKindsTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.BothKinds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewBothKindsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	// The engine plane with its own mesh paint texture, and MA, which samples TA on UV 0, in its slot.
	Tests::FTestPaintScene Scene;
	if (!Scene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}
	UTexture2D* Texture = MakeFilledTexture();
	UMaterial* MaterialA = MakeSamplingMaterial(Texture);
	if (!TestNotNull(TEXT("Material A"), MaterialA))
	{
		return false;
	}
	Scene.Component->SetMaterial(0, MaterialA);

	UMeshComponent* Components[] = { Scene.Component };
	{
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		FMeshPaintPreviewState& PreviewState = FMeshPaintPreviewState::FindOrAdd(Session);

		{
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, MakeSmallDab(), INVTEXT("Mesh paint test stroke"), &Session);
			FMeshPaintDab Dab;
			Dab.Normal = FVector::UpVector;
			Stroke.ApplyDabs(MakeArrayView(&Dab, 1));
			Stroke.UpdatePreview();
			Stroke.End();
		}
		UTexture* MeshPaintPreview = Scene.Component->MeshPaintTextureOverride;
		TestNotNull(TEXT("The mesh paint texture is previewed"), MeshPaintPreview);

		RunPreviewedDab(Components, Texture, 0, FVector::ZeroVector, Session);
		UTextureRenderTarget2D* RenderTarget = GetWorkingRenderTarget(Texture);
		TestNotNull(TEXT("TA has a working render target"), RenderTarget);
		TestEqual(TEXT("Two previews"), PreviewState.GetNumPreviews(), 2);
		TestNotNull(TEXT("The mesh paint texture preview holds the placeholder"), PreviewState.GetPlaceholderTexture());
		TestTrue(TEXT("The mesh paint override is still the mesh paint preview"), MeshPaintPreview != nullptr && Scene.Component->MeshPaintTextureOverride == MeshPaintPreview);
		TestTrue(TEXT("MA shows the render target of TA"), RenderTarget != nullptr && Tests::GetMaterialTextureOverride(MaterialA, Texture) == RenderTarget);
	}
	TestNull(TEXT("No mesh paint override once the session ends"), Scene.Component->MeshPaintTextureOverride.Get());
	TestNull(TEXT("No override on MA once the session ends"), Tests::GetMaterialTextureOverride(MaterialA, Texture));
	return true;
}

namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview
{
	/** The transient override a material holds on a texture parameter, whatever the default texture of its slot. Null when there is none. */
	static UTexture* GetParameterOverride(UMaterialInterface* InMaterial, const FName InParameterName)
	{
		FMaterialResource const* Resource = InMaterial->GetMaterialResource(GMaxRHIShaderPlatform);
		if (Resource == nullptr)
		{
			return nullptr;
		}
		const FMaterialUniformView UniformExpressions = Resource->GetUniforms();
		for (int32 TypeIndex = 0; TypeIndex < NumMaterialTextureParameterTypes; ++TypeIndex)
		{
			const EMaterialTextureParameterType Type = (EMaterialTextureParameterType)TypeIndex;
			const TArrayView<const FMaterialTextureParameterInfo> Parameters = Resource->GetUniformTextureExpressions(Type);
			for (int32 ParameterIndex = 0; ParameterIndex < Parameters.Num(); ++ParameterIndex)
			{
				if (Parameters[ParameterIndex].GetParameterName() != InParameterName)
				{
					continue;
				}
				UTexture* Value = nullptr;
				UTexture* ValueWithoutOverride = nullptr;
				UniformExpressions.GetGameThreadTextureValue(Type, ParameterIndex, InMaterial, *Resource, Value, true);
				UniformExpressions.GetGameThreadTextureValue(Type, ParameterIndex, InMaterial, *Resource, ValueWithoutOverride, false);
				if (Value != ValueWithoutOverride)
				{
					return Value;
				}
			}
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewStaticInstanceParentHoldsTextureTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.StaticInstanceParentHoldsTexture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewStaticInstanceParentHoldsTextureTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	// An instance with its own static permutation whose parent instance holds TA as its parameter value. The engine's override
	// through the child would put the preview texture in the parent's saved value while it is up, and its removal would never
	// clear the child's slot override, so the binding skips the child.
	UTexture2D* Texture = MakeFilledTexture();
	UTexture2D* TextureB = MakeFilledTexture();
	Tests::FTestTextureSample ParameterSample;
	ParameterSample.Texture = TextureB;
	ParameterSample.UVChannel = 1;
	ParameterSample.ParameterName = ParameterName;
	UMaterial* ParameterMaterial = Tests::MakeTestMaterial({ ParameterSample }, /*bInStaticSwitch*/ true);
	UMaterial* MaterialB = MakeSamplingMaterial(TextureB, 1);
	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("The parameter material"), ParameterMaterial) || !TestNotNull(TEXT("Material B"), MaterialB) || !TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	UMaterialInstanceConstant* ParentInstance = Tests::MakeTestMaterialInstance(ParameterMaterial, ParameterName, Texture);
	UMaterialInstanceConstant* Instance = Tests::MakeTestMaterialInstance(ParentInstance, NAME_None, nullptr, /*bInOwnStaticPermutation*/ true);
	if (!TestTrue(TEXT("The instance has its own static permutation resource"), Instance->bHasStaticPermutationResource))
	{
		return false;
	}
	TestNull(TEXT("The instance holds no texture parameter value itself"), GetInstanceParameterValue(Instance, ParameterName));
	TestTrue(TEXT("The parent instance holds TA"), GetInstanceParameterValue(ParentInstance, ParameterName) == Texture);
	TestTrue(TEXT("Before the preview, the instance shows TA"), GetShownParameterTexture(Instance, ParameterName) == Texture);
	Tests::FTestPaintScene Scene(Mesh, { Instance, MaterialB });
	if (!TestNotNull(TEXT("The instance scene"), Scene.Component))
	{
		return false;
	}

	UMeshComponent* Components[] = { Scene.Component };
	{
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		RunPreviewedDab(Components, Texture, 1, DabLocation, Session);
		const FImage Image = Tests::GetSourceImage(Texture);
		TestTrue(TEXT("The stroke is painted: texel (25, 19) changed"), Image.AsBGRA8()[19 * Image.SizeX + 25] != StartColor);
		TestTrue(TEXT("During the preview, the parameter value of the parent instance is still TA"), GetInstanceParameterValue(ParentInstance, ParameterName) == Texture);
		// Can't fail: GetMaterialTextureOverride matches a slot by its default texture, which is TB here. GetParameterOverride and
		// what the instance shows, below, carry the proof.
		TestNull(TEXT("During the preview, no override on the instance"), Tests::GetMaterialTextureOverride(Instance, Texture));
		TestNotNull(TEXT("During the preview, a transient override on the parameter slot of the instance"), GetParameterOverride(Instance, ParameterName));
		UTexture* Shown = GetShownParameterTexture(Instance, ParameterName);
		TestTrue(TEXT("During the preview, the instance shows the preview texture"), Shown != nullptr && Shown != Texture);
	}
	// Can't fail either, for the same reason as during the preview.
	TestNull(TEXT("Once the session ends, no override on the instance"), Tests::GetMaterialTextureOverride(Instance, Texture));
	TestNull(TEXT("Once the session ends, no override on the parameter slot of the instance"), GetParameterOverride(Instance, ParameterName));
	TestNull(TEXT("Once the session ends, no override on the parent instance"), Tests::GetMaterialTextureOverride(ParentInstance, Texture));
	TestNull(TEXT("Once the session ends, no override on the parameter slot of the parent instance"), GetParameterOverride(ParentInstance, ParameterName));
	TestTrue(TEXT("Once the session ends, the parameter value of the parent instance is TA"), GetInstanceParameterValue(ParentInstance, ParameterName) == Texture);
	TestNull(TEXT("Once the session ends, the instance still holds no texture parameter value"), GetInstanceParameterValue(Instance, ParameterName));
	TestTrue(TEXT("Once the session ends, the instance shows TA"), GetShownParameterTexture(Instance, ParameterName) == Texture);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewReleaseOnSwitchTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.ReleaseOnSwitch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewReleaseOnSwitchTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	IConsoleVariable* BudgetVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("MeshPaint.Gpu.SessionBudgetMB"));
	if (!TestNotNull(TEXT("MeshPaint.Gpu.SessionBudgetMB exists"), BudgetVariable))
	{
		return false;
	}
	const int32 PreviousBudget = BudgetVariable->GetInt();
	ON_SCOPE_EXIT
	{
		BudgetVariable->SetWithCurrentPriority(PreviousBudget);
	};
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);
	UMeshPaintGpuSubsystem& GpuSubsystem = UMeshPaintGpuSubsystem::GetChecked();

	// Both slots sample TA and TB on UV 1.
	UTexture2D* TextureA = MakeFilledTexture();
	UTexture2D* TextureB = MakeFilledTexture();
	Tests::FTestTextureSample SampleA;
	SampleA.Texture = TextureA;
	SampleA.UVChannel = 1;
	Tests::FTestTextureSample SampleB;
	SampleB.Texture = TextureB;
	SampleB.UVChannel = 1;
	UMaterial* MaterialA = Tests::MakeTestMaterial({ SampleA, SampleB });
	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("Material A"), MaterialA) || !TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	Tests::FTestPaintScene Scene(Mesh, { MaterialA, MaterialA });
	if (!TestNotNull(TEXT("The scene"), Scene.Component))
	{
		return false;
	}

	UMeshComponent* Components[] = { Scene.Component };
	{
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		FMeshPaintPreviewState& PreviewState = FMeshPaintPreviewState::FindOrAdd(Session);
		RunPreviewedDab(Components, TextureA, 1, DabLocation, Session);
		RunPreviewedDab(Components, TextureB, 1, DabLocation, Session);
		TestEqual(TEXT("Two previews"), PreviewState.GetNumPreviews(), 2);
		UTexture* OverrideB = Tests::GetMaterialTextureOverride(MaterialA, TextureB);
		TestNotNull(TEXT("Before the release, MA shows an override for TA"), Tests::GetMaterialTextureOverride(MaterialA, TextureA));
		TestNotNull(TEXT("Before the release, MA shows an override for TB"), OverrideB);

		// What a view that draws the paint texture itself is given in its place.
		FGpuWorkingTexture const* PreviewedTextureA = GpuSubsystem.FindWorkingTexture(TextureA);
		TestTrue(TEXT("The session gives the render target of TA as its preview texture"), PreviewedTextureA != nullptr && Session.FindPreviewTexture(TextureA) == PreviewedTextureA->RenderTarget.Get() && Session.FindPreviewTexture(TextureA) != nullptr);
		TestNull(TEXT("The session has no preview texture for a texture that is not previewed"), Session.FindPreviewTexture(MakeFilledTexture()));

		Session.ReleasePaintTexture(nullptr);
		TestEqual(TEXT("A null release changes nothing"), PreviewState.GetNumPreviews(), 2);
		Session.ReleasePaintTexture(MakeFilledTexture());
		TestEqual(TEXT("Releasing a texture without a preview changes nothing"), PreviewState.GetNumPreviews(), 2);

		Session.ReleasePaintTexture(TextureA);
		TestEqual(TEXT("One preview after TA is released"), PreviewState.GetNumPreviews(), 1);
		TestNull(TEXT("No override for TA on MA after its release"), Tests::GetMaterialTextureOverride(MaterialA, TextureA));
		TestNull(TEXT("No preview texture for TA after its release"), Session.FindPreviewTexture(TextureA));
		TestTrue(TEXT("The override for TB on MA stays"), OverrideB != nullptr && Tests::GetMaterialTextureOverride(MaterialA, TextureB) == OverrideB);
		FGpuWorkingTexture const* WorkingTextureA = GpuSubsystem.FindWorkingTexture(TextureA);
		if (TestNotNull(TEXT("TA still has a working texture right after its release"), WorkingTextureA))
		{
			TestEqual(TEXT("Nothing holds the working texture of TA"), WorkingTextureA->HoldCount, 0);
			TestEqual(TEXT("The working texture of TA holds no atlas"), WorkingTextureA->HeldAtlases.Num(), 0);
			TestFalse(TEXT("The working texture of TA keeps no preview bounds"), WorkingTextureA->PreviewWorldBounds.IsValid != 0);
		}

		// Nothing fits, so the next acquire evicts everything no stroke uses and no preview holds.
		BudgetVariable->SetWithCurrentPriority(0);
		FGpuWorkingTexture* WorkingTextureB = GpuSubsystem.AcquireWorkingTexture(TextureB);
		if (TestNotNull(TEXT("TB can be acquired"), WorkingTextureB))
		{
			GpuSubsystem.ReleaseWorkingTexture(WorkingTextureB);
		}
		BudgetVariable->SetWithCurrentPriority(PreviousBudget);
		TestNull(TEXT("The budget freed the working texture of TA"), GpuSubsystem.FindWorkingTexture(TextureA));
		TestNotNull(TEXT("The preview of TB still holds its working texture"), GpuSubsystem.FindWorkingTexture(TextureB));

		// A stroke paints TB: releasing it changes nothing.
		{
			FMeshPaintTextureTarget Target;
			Target.Texture = TextureB;
			Target.UVChannel = 1;
			FMeshPaintStroke Stroke(Components, Target, MakeSmallDab(), INVTEXT("Texture asset preview test stroke"), &Session);
			FMeshPaintDab Dab;
			Dab.Location = DabLocation;
			Dab.Normal = FVector::UpVector;
			Stroke.ApplyDabs(MakeArrayView(&Dab, 1));
			Stroke.UpdatePreview();
			UTexture* ActiveOverrideB = Tests::GetMaterialTextureOverride(MaterialA, TextureB);
			Session.ReleasePaintTexture(TextureB);
			TestEqual(TEXT("Releasing TB during its stroke keeps its preview"), PreviewState.GetNumPreviews(), 1);
			TestTrue(TEXT("Releasing TB during its stroke keeps its override"), ActiveOverrideB != nullptr && Tests::GetMaterialTextureOverride(MaterialA, TextureB) == ActiveOverrideB);
			FGpuWorkingTexture const* ActiveWorkingTextureB = GpuSubsystem.FindWorkingTexture(TextureB);
			TestTrue(TEXT("Releasing TB during its stroke keeps its hold"), ActiveWorkingTextureB != nullptr && ActiveWorkingTextureB->HoldCount == 1);
			Stroke.End();
		}
	}
	TestNull(TEXT("No override for TA once the session ends"), Tests::GetMaterialTextureOverride(MaterialA, TextureA));
	TestNull(TEXT("No override for TB once the session ends"), Tests::GetMaterialTextureOverride(MaterialA, TextureB));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewKeepsMeshPaintOverrideTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.KeepsMeshPaintOverride", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewKeepsMeshPaintOverrideTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	// Review Focus 5. The engine plane with its own mesh paint texture and MA, which samples TA on UV 0, in its slot. M2 samples
	// TA too, on a component far away and outside the session.
	Tests::FTestPaintScene Scene;
	if (!Scene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}
	UTexture2D* Texture = MakeFilledTexture();
	UMaterial* MaterialA = MakeSamplingMaterial(Texture);
	UMaterial* Material2 = MakeSamplingMaterial(Texture);
	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("Material A"), MaterialA) || !TestNotNull(TEXT("Material 2"), Material2) || !TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	Scene.Component->SetMaterial(0, MaterialA);
	Tests::FTestPaintScene Scene2(Mesh, { Material2, Material2 }, FarTransform);
	if (!TestNotNull(TEXT("Scene 2"), Scene2.Component))
	{
		return false;
	}

	UMeshComponent* Components[] = { Scene.Component };
	{
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		FMeshPaintPreviewState& PreviewState = FMeshPaintPreviewState::FindOrAdd(Session);

		{
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, MakeSmallDab(), INVTEXT("Mesh paint test stroke"), &Session);
			FMeshPaintDab Dab;
			Dab.Normal = FVector::UpVector;
			Stroke.ApplyDabs(MakeArrayView(&Dab, 1));
			Stroke.UpdatePreview();
			Stroke.End();
		}
		RunPreviewedDab(Components, Texture, 0, FVector::ZeroVector, Session);
		UTexture* Override = Scene.Component->MeshPaintTextureOverride;
		if (!TestNotNull(TEXT("The mesh paint texture is previewed"), Override))
		{
			return false;
		}
		TestEqual(TEXT("Two previews"), PreviewState.GetNumPreviews(), 2);
		TestNotNull(TEXT("Before the release, MA shows an override for TA"), Tests::GetMaterialTextureOverride(MaterialA, Texture));
		TestNotNull(TEXT("Before the release, M2 shows an override for TA"), Tests::GetMaterialTextureOverride(Material2, Texture));

		Session.ReleasePaintTexture(Texture);
		TestTrue(TEXT("The mesh paint override of the component is untouched"), Scene.Component->MeshPaintTextureOverride == Override);
		TestNull(TEXT("No override for TA on MA after its release"), Tests::GetMaterialTextureOverride(MaterialA, Texture));
		TestNull(TEXT("No override for TA on M2 after its release"), Tests::GetMaterialTextureOverride(Material2, Texture));
		TestEqual(TEXT("One preview after TA is released"), PreviewState.GetNumPreviews(), 1);
	}
	TestNull(TEXT("No mesh paint override once the session ends"), Scene.Component->MeshPaintTextureOverride.Get());
	return true;
}

namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview
{
	/** A runtime virtual texture component, without a virtual texture, on a transient actor in the editor world. The actor is destroyed with it. */
	struct FTestRuntimeVirtualTextureVolume
	{
		FTestRuntimeVirtualTextureVolume()
		{
			UWorld* World = (GEditor != nullptr) ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (World == nullptr)
			{
				return;
			}
			// The volume must not leave the level looking modified.
			bLevelWasDirty = World->GetOutermost()->IsDirty();
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.ObjectFlags = RF_Transient;
			AActor* SpawnedActor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParameters);
			if (SpawnedActor == nullptr)
			{
				return;
			}
			Actor = SpawnedActor;
			URuntimeVirtualTextureComponent* NewComponent = NewObject<URuntimeVirtualTextureComponent>(SpawnedActor, NAME_None, RF_Transient);
			SpawnedActor->SetRootComponent(NewComponent);
			NewComponent->RegisterComponent();
			Component = NewComponent;
		}

		~FTestRuntimeVirtualTextureVolume()
		{
			if (AActor* SpawnedActor = Actor.Get())
			{
				UWorld* World = SpawnedActor->GetWorld();
				World->DestroyActor(SpawnedActor);
				World->GetOutermost()->SetDirtyFlag(bLevelWasDirty);
			}
		}

		FTestRuntimeVirtualTextureVolume(FTestRuntimeVirtualTextureVolume const&) = delete;
		FTestRuntimeVirtualTextureVolume& operator=(FTestRuntimeVirtualTextureVolume const&) = delete;

		URuntimeVirtualTextureComponent* Component = nullptr;

	private:
		TWeakObjectPtr<AActor> Actor;
		bool bLevelWasDirty = false;
	};

	static bool WasSentTo(FMeshPaintPreviewState::FRuntimeVirtualTextureUpdate const& InUpdate, URuntimeVirtualTextureComponent const* InComponent)
	{
		return InUpdate.Components.ContainsByPredicate([InComponent](TWeakObjectPtr<URuntimeVirtualTextureComponent> const& InSentTo)
		{
			return InSentTo.Get() == InComponent;
		});
	}

	static bool IsSameBox(FBox const& InA, FBox const& InB)
	{
		return InA.IsValid && InB.IsValid && InA.Min.Equals(InB.Min) && InA.Max.Equals(InB.Max);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPreviewRuntimeVirtualTextureTest, "Editor.MeshPainting.Gpu.TextureAssetPreview.RuntimeVirtualTexture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPreviewRuntimeVirtualTextureTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAssetPreview;

	if (ShouldSkip(*this))
	{
		return true;
	}
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	FTestRuntimeVirtualTextureVolume Volume;
	if (!TestNotNull(TEXT("The runtime virtual texture component"), Volume.Component))
	{
		return false;
	}

	// MA samples TA and writes to a runtime virtual texture, M2 samples TB and does not, on a scene far away.
	UTexture2D* Texture = MakeFilledTexture();
	UTexture2D* TextureB = MakeFilledTexture();
	Tests::FTestTextureSample Sample;
	Sample.Texture = Texture;
	Sample.UVChannel = 1;
	UMaterial* MaterialA = Tests::MakeTestMaterial({ Sample }, /*bInStaticSwitch*/ false, /*bInRuntimeVirtualTextureOutput*/ true);
	UMaterial* Material2 = MakeSamplingMaterial(TextureB, 1);
	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("Material A"), MaterialA) || !TestNotNull(TEXT("Material 2"), Material2) || !TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	if (!TestTrue(TEXT("Material A writes to a runtime virtual texture"), MaterialA->WritesToRuntimeVirtualTexture()))
	{
		return false;
	}
	Tests::FTestPaintScene Scene(Mesh, { MaterialA, MaterialA });
	Tests::FTestPaintScene Scene2(Mesh, { Material2, Material2 }, FarTransform);
	if (!TestNotNull(TEXT("The scene"), Scene.Component) || !TestNotNull(TEXT("Scene 2"), Scene2.Component))
	{
		return false;
	}

	{
		UMeshComponent* Components[] = { Scene.Component };
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		FMeshPaintPreviewState& PreviewState = FMeshPaintPreviewState::FindOrAdd(Session);
		const FBox ComponentBox = Scene.Component->Bounds.GetBox();

		FMeshPaintTextureTarget Target;
		Target.Texture = Texture;
		Target.UVChannel = 1;
		FMeshPaintStroke Stroke(Components, Target, MakeSmallDab(), INVTEXT("Texture asset preview test stroke"), &Session);
		FMeshPaintDab Dab;
		Dab.Location = DabLocation;
		Dab.Normal = FVector::UpVector;
		Stroke.ApplyDabs(MakeArrayView(&Dab, 1));
		Stroke.UpdatePreview();
		const int32 NumUpdatesShown = PreviewState.GetNumRuntimeVirtualTextureUpdates();
		TestTrue(TEXT("Showing the preview invalidates runtime virtual textures"), NumUpdatesShown >= 1);
		const FMeshPaintPreviewState::FRuntimeVirtualTextureUpdate ShowUpdate = PreviewState.GetLastRuntimeVirtualTextureUpdate();
		TestTrue(TEXT("Show: the invalidation reached the runtime virtual texture component"), WasSentTo(ShowUpdate, Volume.Component));
		TestTrue(TEXT("Show: the invalidated box holds the dab"), ShowUpdate.WorldBounds.IsValid && ShowUpdate.WorldBounds.IsInsideOrOn(DabLocation));
		TestTrue(TEXT("Show: the invalidated box is the dab's, much smaller than the component"), ShowUpdate.WorldBounds.IsValid && ShowUpdate.WorldBounds.GetSize().X < 0.25 * ComponentBox.GetSize().X);

		Stroke.End();
		TestTrue(TEXT("Ending the stroke invalidates runtime virtual textures again"), PreviewState.GetNumRuntimeVirtualTextureUpdates() > NumUpdatesShown);
		const FMeshPaintPreviewState::FRuntimeVirtualTextureUpdate EndUpdate = PreviewState.GetLastRuntimeVirtualTextureUpdate();
		TestTrue(TEXT("End: the invalidation reached the runtime virtual texture component"), WasSentTo(EndUpdate, Volume.Component));
		// The commit invalidates what the whole stroke painted, here its one dab, not the bounds of the session.
		TestTrue(TEXT("End: the invalidated box is the box of the stroke"), IsSameBox(EndUpdate.WorldBounds, ShowUpdate.WorldBounds));
	}
	{
		UMeshComponent* Components[] = { Scene2.Component };
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		FMeshPaintPreviewState& PreviewState = FMeshPaintPreviewState::FindOrAdd(Session);
		RunPreviewedDab(Components, TextureB, 1, FarTransform.TransformPosition(DabLocation), Session);
		TestEqual(TEXT("Without the output: one preview"), PreviewState.GetNumPreviews(), 1);
		TestEqual(TEXT("Without the output: no runtime virtual texture update"), PreviewState.GetNumRuntimeVirtualTextureUpdates(), 0);
	}
	{
		// The material of the component is swapped for one that writes to a runtime virtual texture between two strokes of one
		// session. The material is made after the first stroke, so no material that samples TC wrote to one before.
		const FTransform SwapTransform(FVector(-5000.0, 0.0, 0.0));
		UTexture2D* TextureC = MakeFilledTexture();
		UMaterial* MaterialC = MakeSamplingMaterial(TextureC, 1);
		if (!TestNotNull(TEXT("Material C"), MaterialC))
		{
			return false;
		}
		Tests::FTestPaintScene Scene3(Mesh, { MaterialC, MaterialC }, SwapTransform);
		if (!TestNotNull(TEXT("Scene 3"), Scene3.Component))
		{
			return false;
		}
		UMeshComponent* Components[] = { Scene3.Component };
		UE::MeshPaintingCore::FMeshPaintSession Session;
		Session.SetComponents(Components);
		FMeshPaintPreviewState& PreviewState = FMeshPaintPreviewState::FindOrAdd(Session);
		RunPreviewedDab(Components, TextureC, 1, SwapTransform.TransformPosition(DabLocation), Session);
		TestEqual(TEXT("Before the swap: no runtime virtual texture update"), PreviewState.GetNumRuntimeVirtualTextureUpdates(), 0);

		Tests::FTestTextureSample SampleC;
		SampleC.Texture = TextureC;
		SampleC.UVChannel = 1;
		UMaterial* WritingMaterialC = Tests::MakeTestMaterial({ SampleC }, /*bInStaticSwitch*/ false, /*bInRuntimeVirtualTextureOutput*/ true);
		if (!TestNotNull(TEXT("The writing material C"), WritingMaterialC))
		{
			return false;
		}
		Scene3.Component->SetMaterial(0, WritingMaterialC);
		Scene3.Component->SetMaterial(1, WritingMaterialC);
		RunPreviewedDab(Components, TextureC, 1, SwapTransform.TransformPosition(DabLocation), Session);
		TestEqual(TEXT("After the swap: still one preview"), PreviewState.GetNumPreviews(), 1);
		TestTrue(TEXT("After the swap: the second stroke invalidates runtime virtual textures"), PreviewState.GetNumRuntimeVirtualTextureUpdates() >= 1);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

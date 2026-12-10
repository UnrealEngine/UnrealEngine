// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "AssetCompilingManager.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "IMeshPaintComponentAdapter.h"
#include "MeshPaintGpuSubsystem.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintScriptingSubsystem.h"
#include "MeshPaintSession.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTextureAssets.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Tests/MeshPaintGpuTestUtils.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingGpu::Tests::TextureAsset
{
	constexpr int32 TextureSize = 64;
	const FColor StartColor(64, 64, 64, 255);
	const FColor PaintedColor(255, 0, 0, 255);
	const FVector Section0Location(-10.0, 0.0, 0.0);
	const FVector Section1Location(23.5, 0.0, 0.0);

	static UTexture2D* MakeFilledTexture()
	{
		return MakeTestTexture(FIntPoint(TextureSize, TextureSize), [](const int32 InX, const int32 InY)
		{
			return StartColor;
		});
	}

	static FColor GetTexel(UTexture* InTexture, const int32 InX, const int32 InY)
	{
		const FImage Image = GetSourceImage(InTexture);
		return Image.AsBGRA8()[(int64)InY * Image.SizeX + InX];
	}

	static FLinearColor GetLinearTexel(UTexture* InTexture, const int32 InX, const int32 InY)
	{
		FImage Image;
		GetSourceImage(InTexture).CopyTo(Image, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
		return Image.AsRGBA32F()[(int64)InY * Image.SizeX + InX];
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

	/** A material that samples the texture on UV 0. */
	static UMaterial* MakeSamplingMaterial(UTexture* InTexture)
	{
		FTestTextureSample Sample;
		Sample.Texture = InTexture;
		return MakeTestMaterial({ Sample });
	}

	/** Returns the number of painted components. */
	static int32 RunStroke(TConstArrayView<UMeshComponent*> InComponents, UTexture2D* InTexture, const int32 InUVChannel, FMeshPaintBrush const& InBrush, TConstArrayView<FMeshPaintDab> InDabs,
		UE::MeshPaintingCore::FMeshPaintSession* InSession = nullptr)
	{
		FMeshPaintTextureTarget Target;
		Target.Texture = InTexture;
		Target.UVChannel = InUVChannel;
		FMeshPaintStroke Stroke(InComponents, Target, InBrush, INVTEXT("Texture asset test stroke"), InSession);
		Stroke.ApplyDabs(InDabs);
		Stroke.End();
		return Stroke.GetPaintedComponents().Num();
	}

	static int32 RunDab(TConstArrayView<UMeshComponent*> InComponents, UTexture2D* InTexture, const int32 InUVChannel, FMeshPaintBrush const& InBrush, FVector const& InLocation,
		UE::MeshPaintingCore::FMeshPaintSession* InSession = nullptr)
	{
		FMeshPaintDab Dab;
		Dab.Location = InLocation;
		return RunStroke(InComponents, InTexture, InUVChannel, InBrush, MakeArrayView(&Dab, 1), InSession);
	}

	static int32 GetNumActiveTransactions()
	{
		// Entries that were undone are still in the queue until the next transaction drops them.
		return GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount();
	}

	/** The GPU backend has a working texture of the texture, painted as a texture asset. */
	static bool IsPaintedOnGpu(UTexture const* InTexture)
	{
		FGpuWorkingTexture const* WorkingTexture = UMeshPaintGpuSubsystem::GetChecked().FindWorkingTexture(InTexture);
		return WorkingTexture != nullptr && WorkingTexture->bTextureAsset;
	}

	/**
	 * The texture asset stroke cases both backends share, run with the backend selected. With bInGpu, a painted texture must
	 * also have been painted by the GPU backend, and a refused one must have no working texture.
	 */
	static bool RunSharedStrokeCases(FAutomationTestBase& InOutTest, const bool bInGpu)
	{
		const FMeshPaintBrush SmallDab = MakeSmallDab();
		const auto TestPaintedOnGpu = [&InOutTest, bInGpu](TCHAR const* InWhat, UTexture const* InTexture)
		{
			if (bInGpu)
			{
				InOutTest.TestTrue(FString::Printf(TEXT("%s: painted by the GPU backend as a texture asset"), InWhat), IsPaintedOnGpu(InTexture));
			}
		};
		const auto TestNoWorkingTexture = [&InOutTest, bInGpu](TCHAR const* InWhat, UTexture const* InTexture)
		{
			if (bInGpu)
			{
				InOutTest.TestNull(FString::Printf(TEXT("%s: no GPU working texture"), InWhat), UMeshPaintGpuSubsystem::GetChecked().FindWorkingTexture(InTexture));
			}
		};

		UTexture2D* TextureA = MakeFilledTexture();
		UTexture2D* TextureB = MakeFilledTexture();
		UMaterial* MaterialA = MakeSamplingMaterial(TextureA);
		if (MaterialA == nullptr)
		{
			InOutTest.AddInfo(TEXT("Skipped, materials can't be compiled here."));
			return true;
		}
		UMaterial* MaterialB = MakeSamplingMaterial(TextureB);
		UStaticMesh* Mesh = MakeTwoSectionTestMesh();
		if (!InOutTest.TestNotNull(TEXT("Material B"), MaterialB) || !InOutTest.TestNotNull(TEXT("The two section mesh"), Mesh))
		{
			return false;
		}

		// The named texture is painted, not the mesh paint texture of the component, in one undo step.
		{
			FTestPaintScene Scene(Mesh, { MaterialA, MaterialA });
			if (!InOutTest.TestNotNull(TEXT("The scene"), Scene.Component))
			{
				return false;
			}
			UTexture2D* MeshPaintTexture = MakeFilledTexture();
			Scene.Component->SetMeshPaintTexture(MeshPaintTexture);
			const FGuid TextureAId = TextureA->GetPartial<FTextureBuildData>().Source.GetId();
			const FGuid MeshPaintTextureId = MeshPaintTexture->GetPartial<FTextureBuildData>().Source.GetId();
			const FImage StartImage = GetSourceImage(TextureA);

			const int32 NumActiveTransactions = GetNumActiveTransactions();
			UMeshComponent* Components[] = { Scene.Component };
			InOutTest.TestEqual(TEXT("Named texture: one painted component"), RunDab(Components, TextureA, 0, SmallDab, Section0Location), 1);
			TestPaintedOnGpu(TEXT("Named texture"), TextureA);
			InOutTest.TestTrue(TEXT("Named texture: TA texel (38, 32) is painted"), IsNearColor(GetTexel(TextureA, 38, 32), PaintedColor, 1));
			InOutTest.TestTrue(TEXT("Named texture: the source id of TA changed"), TextureA->GetPartial<FTextureBuildData>().Source.GetId() != TextureAId);
			InOutTest.TestTrue(TEXT("Named texture: the mesh paint texture is untouched"), MeshPaintTexture->GetPartial<FTextureBuildData>().Source.GetId() == MeshPaintTextureId);
			if (InOutTest.TestEqual(TEXT("Named texture: the stroke records one undo entry"), GetNumActiveTransactions(), NumActiveTransactions + 1))
			{
				GEditor->UndoTransaction();
				InOutTest.TestEqual(TEXT("Named texture: undo restores TA bit for bit"), CountDifferentTexels(GetSourceImage(TextureA), StartImage, 0), 0);
			}
		}

		// Only section 1 samples TA, and the sections overlap in UV0, so a dab on section 0 must not reach TA through its UVs.
		{
			UTexture2D* Texture = MakeFilledTexture();
			UMaterial* Material = MakeSamplingMaterial(Texture);
			FTestPaintScene Scene(Mesh, { MaterialB, Material });
			if (!InOutTest.TestNotNull(TEXT("The section filter scene"), Scene.Component))
			{
				return false;
			}
			const FImage StartImage = GetSourceImage(Texture);
			const FGuid StartId = Texture->GetPartial<FTextureBuildData>().Source.GetId();
			UMeshComponent* Components[] = { Scene.Component };

			InOutTest.TestEqual(TEXT("Section filter: a dab on section 0 paints no component"), RunDab(Components, Texture, 0, SmallDab, Section0Location), 0);
			InOutTest.TestEqual(TEXT("Section filter: a dab on section 0 leaves the texture bit exact"), CountDifferentTexels(GetSourceImage(Texture), StartImage, 0), 0);
			InOutTest.TestTrue(TEXT("Section filter: a dab on section 0 keeps the source id"), Texture->GetPartial<FTextureBuildData>().Source.GetId() == StartId);

			InOutTest.TestEqual(TEXT("Section filter: a dab on section 1 paints the component"), RunDab(Components, Texture, 0, SmallDab, Section1Location), 1);
			TestPaintedOnGpu(TEXT("Section filter"), Texture);
			InOutTest.TestTrue(TEXT("Section filter: texel (38, 32) is painted through section 1"), IsNearColor(GetTexel(Texture, 38, 32), PaintedColor, 1));
			const FImage Image = GetSourceImage(Texture);
			int32 NumChangedFar = 0;
			for (int32 Y = 0; Y < TextureSize; ++Y)
			{
				for (int32 X = 0; X < TextureSize; ++X)
				{
					const int64 TexelIndex = (int64)Y * TextureSize + X;
					if (Image.AsBGRA8()[TexelIndex] != StartImage.AsBGRA8()[TexelIndex] && (FMath::Abs(X - 38) > 8 || FMath::Abs(Y - 32) > 8))
					{
						++NumChangedFar;
					}
				}
			}
			InOutTest.TestEqual(TEXT("Section filter: every changed texel is within 8 texels of (38, 32)"), NumChangedFar, 0);

			FMeshPaintTextureTarget Target;
			Target.Texture = Texture;
			FMeshPaintStroke Stroke(Components, Target, SmallDab, INVTEXT("Texture asset test sample"));
			const FVector SampleLocations[] = { Section0Location, Section1Location };
			const TArray<FMeshPaintSample> Samples = Stroke.Sample(SampleLocations, 1.0f);
			if (InOutTest.TestEqual(TEXT("Section filter: one sample per location"), Samples.Num(), 2))
			{
				InOutTest.TestFalse(TEXT("Section filter: a sample on section 0 is not valid"), Samples[0].bValid);
				InOutTest.TestTrue(TEXT("Section filter: a sample on section 1 is valid"), Samples[1].bValid);
			}
			Stroke.Cancel();
		}

		// Both sections sample TA.
		{
			UTexture2D* Texture = MakeFilledTexture();
			UMaterial* Material = MakeSamplingMaterial(Texture);
			FTestPaintScene Scene(Mesh, { Material, Material });
			if (!InOutTest.TestNotNull(TEXT("The two slot scene"), Scene.Component))
			{
				return false;
			}
			UMeshComponent* Components[] = { Scene.Component };
			InOutTest.TestEqual(TEXT("Slots { MA, MA }: one painted component"), RunDab(Components, Texture, 0, SmallDab, Section0Location), 1);
			TestPaintedOnGpu(TEXT("Slots { MA, MA }"), Texture);
			InOutTest.TestTrue(TEXT("Slots { MA, MA }: texel (38, 32) is painted"), IsNearColor(GetTexel(Texture, 38, 32), PaintedColor, 1));
		}

		// No section samples TA.
		{
			UTexture2D* Texture = MakeFilledTexture();
			FTestPaintScene Scene(Mesh, { MaterialB, MaterialB });
			if (!InOutTest.TestNotNull(TEXT("The refused scene"), Scene.Component))
			{
				return false;
			}
			const FImage StartImage = GetSourceImage(Texture);
			FMeshPaintBrush LargeDab = SmallDab;
			LargeDab.Radius = 200.0f;
			UMeshComponent* Components[] = { Scene.Component };
			InOutTest.TestEqual(TEXT("Refused: no painted component"), RunDab(Components, Texture, 0, LargeDab, FVector::ZeroVector), 0);
			InOutTest.TestEqual(TEXT("Refused: the texture is bit exact"), CountDifferentTexels(GetSourceImage(Texture), StartImage, 0), 0);
			TestNoWorkingTexture(TEXT("Refused"), Texture);
		}

		// A normal map is refused with a warning.
		{
			UTexture2D* Texture = MakeFilledTexture();
			UMaterial* Material = MakeSamplingMaterial(Texture);
			// After the material is compiled, so the sampler type of the material stays valid.
			Texture->CompressionSettings = TC_Normalmap;
			FTestPaintScene Scene(Mesh, { Material, Material });
			if (!InOutTest.TestNotNull(TEXT("The normal map scene"), Scene.Component))
			{
				return false;
			}
			const FImage StartImage = GetSourceImage(Texture);
			InOutTest.AddExpectedMessage(TEXT("normal map"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
			UMeshComponent* Components[] = { Scene.Component };
			InOutTest.TestEqual(TEXT("Normal map: no painted component"), RunDab(Components, Texture, 0, SmallDab, Section0Location), 0);
			InOutTest.TestEqual(TEXT("Normal map: the texture is bit exact"), CountDifferentTexels(GetSourceImage(Texture), StartImage, 0), 0);
			TestNoWorkingTexture(TEXT("Normal map"), Texture);
		}

		// The UV channel of the target maps the texture, not the one of the material.
		{
			UTexture2D* Texture = MakeFilledTexture();
			UMaterial* Material = MakeSamplingMaterial(Texture);
			FTestPaintScene Scene(Mesh, { Material, Material });
			if (!InOutTest.TestNotNull(TEXT("The UV channel 1 scene"), Scene.Component))
			{
				return false;
			}
			UMeshComponent* Components[] = { Scene.Component };
			InOutTest.TestEqual(TEXT("UV channel 1: one painted component"), RunDab(Components, Texture, 1, SmallDab, FVector(-10.0, 20.0, 0.0)), 1);
			TestPaintedOnGpu(TEXT("UV channel 1"), Texture);
			InOutTest.TestTrue(TEXT("UV channel 1: texel (25, 19) is painted"), IsNearColor(GetTexel(Texture, 25, 19), PaintedColor, 1));
			InOutTest.TestTrue(TEXT("UV channel 1: texel (38, 44) is unchanged"), GetTexel(Texture, 38, 44) == StartColor);
		}

		// A UV channel one mesh of the stroke lacks: that mesh takes no paint, the other one does. The engine plane renders two
		// UV channels, so the two section mesh gets a third one, a copy of UV1, and the stroke maps UV 2.
		{
			UTexture2D* Texture = MakeFilledTexture();
			UMaterial* Material = MakeSamplingMaterial(Texture);
			UStaticMesh* ThreeChannelMesh = MakeTwoSectionTestMesh(true);
			if (!InOutTest.TestNotNull(TEXT("The two section mesh with three UV channels"), ThreeChannelMesh))
			{
				return false;
			}
			FTestPaintScene SectionScene(ThreeChannelMesh, { Material, Material });
			FTestPaintScene PlaneScene(nullptr, { Material });
			if (!InOutTest.TestNotNull(TEXT("The two section scene"), SectionScene.Component) || !InOutTest.TestNotNull(TEXT("The plane scene"), PlaneScene.Component))
			{
				return false;
			}
			constexpr int32 UVChannel = 2;
			// The paint adapter counts the UV channels of the render data.
			if (!InOutTest.TestTrue(TEXT("Missing UV channel: the plane lacks the UV channel"), PlaneScene.Component->GetStaticMesh()->GetNumTexCoords(0) <= UVChannel))
			{
				return false;
			}
			const FImage StartImage = GetSourceImage(Texture);
			UMeshComponent* Components[] = { SectionScene.Component, PlaneScene.Component };
			FMeshPaintTextureTarget Target;
			Target.Texture = Texture;
			Target.UVChannel = UVChannel;
			FMeshPaintStroke Stroke(Components, Target, SmallDab, INVTEXT("Texture asset test stroke"));
			FMeshPaintDab Dab;
			Dab.Location = Section0Location;
			Stroke.ApplyDab(Dab);
			Stroke.End();
			const TArray<UMeshComponent*> PaintedComponents = Stroke.GetPaintedComponents();
			InOutTest.TestTrue(TEXT("Missing UV channel: only the two section mesh is painted"), PaintedComponents.Num() == 1 && PaintedComponents[0] == SectionScene.Component);
			TestPaintedOnGpu(TEXT("Missing UV channel"), Texture);
			InOutTest.TestTrue(TEXT("Missing UV channel: texel (25, 32) is painted through UV 2"), IsNearColor(GetTexel(Texture, 25, 32), PaintedColor, 1));

			// The control: with a UV channel the plane has, the same stroke paints both, so the plane above was left out for its UV channel.
			// The texture starts over, because the GPU backend only reports components whose texels changed.
			Texture->GetPartial<FTextureBuildData>().Source.Init(StartImage);
			Texture->UpdateResource();
			if (bInGpu)
			{
				// The two meshes have their own atlas on the GPU.
				InOutTest.AddExpectedMessage(TEXT("is painted through components that use different meshes"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
			}
			FMeshPaintTextureTarget ControlTarget;
			ControlTarget.Texture = Texture;
			ControlTarget.UVChannel = 1;
			FMeshPaintStroke ControlStroke(Components, ControlTarget, SmallDab, INVTEXT("Texture asset test stroke"));
			ControlStroke.ApplyDab(Dab);
			ControlStroke.End();
			const TArray<UMeshComponent*> ControlPaintedComponents = ControlStroke.GetPaintedComponents();
			InOutTest.TestTrue(TEXT("Missing UV channel control: UV 1 paints both components"), ControlPaintedComponents.Num() == 2
				&& ControlPaintedComponents.Contains(SectionScene.Component) && ControlPaintedComponents.Contains(PlaneScene.Component));
		}

		// Review Focus 1: the texture reaches slot 0 only through an instance parameter override.
		{
			UTexture2D* Texture = MakeFilledTexture();
			FTestTextureSample ParameterSample;
			ParameterSample.Texture = TextureB;
			ParameterSample.ParameterName = TEXT("PaintTexture");
			UMaterial* ParameterMaterial = MakeTestMaterial({ ParameterSample });
			if (!InOutTest.TestNotNull(TEXT("The parameter material"), ParameterMaterial))
			{
				return false;
			}
			UMaterialInstanceConstant* Instance = MakeTestMaterialInstance(ParameterMaterial, TEXT("PaintTexture"), Texture);
			FTestPaintScene Scene(Mesh, { Instance, MaterialB });
			if (!InOutTest.TestNotNull(TEXT("The instance scene"), Scene.Component))
			{
				return false;
			}
			UMeshComponent* Components[] = { Scene.Component };
			InOutTest.TestEqual(TEXT("Instance override: one painted component"), RunDab(Components, Texture, 0, SmallDab, Section0Location), 1);
			TestPaintedOnGpu(TEXT("Instance override"), Texture);
			InOutTest.TestTrue(TEXT("Instance override: texel (38, 32) is painted"), IsNearColor(GetTexel(Texture, 38, 32), PaintedColor, 1));
		}

		// Without a texture, a stroke over paintable components begins none of them and leaves no undo entry. It never falls back
		// to the mesh paint texture of the component.
		{
			FTestPaintScene Scene(Mesh, { MaterialA, MaterialA });
			if (!InOutTest.TestNotNull(TEXT("The null texture scene"), Scene.Component))
			{
				return false;
			}
			UTexture2D* MeshPaintTexture = MakeFilledTexture();
			Scene.Component->SetMeshPaintTexture(MeshPaintTexture);
			const FGuid MeshPaintTextureId = MeshPaintTexture->GetPartial<FTextureBuildData>().Source.GetId();
			InOutTest.AddExpectedMessage(TEXT("A texture asset stroke was started without a texture"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
			const FImage StartImage = GetSourceImage(TextureA);
			const int32 NumActiveTransactions = GetNumActiveTransactions();
			UMeshComponent* Components[] = { Scene.Component };
			InOutTest.TestEqual(TEXT("Null texture: no painted component"), RunDab(Components, nullptr, 0, SmallDab, Section0Location), 0);
			InOutTest.TestEqual(TEXT("Null texture: no undo entry"), GetNumActiveTransactions(), NumActiveTransactions);
			InOutTest.TestEqual(TEXT("Null texture: TA is untouched"), CountDifferentTexels(GetSourceImage(TextureA), StartImage, 0), 0);
			InOutTest.TestTrue(TEXT("Null texture: the mesh paint texture of the component is untouched"), MeshPaintTexture->GetPartial<FTextureBuildData>().Source.GetId() == MeshPaintTextureId);
			TestNoWorkingTexture(TEXT("Null texture: the mesh paint texture"), MeshPaintTexture);
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetCpuStrokeTest, "Editor.MeshPainting.Gpu.TextureAsset.CpuStroke", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetCpuStrokeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(false);
	return Tests::TextureAsset::RunSharedStrokeCases(*this, false);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetGpuStrokeTest, "Editor.MeshPainting.Gpu.TextureAsset.GpuStroke", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetGpuStrokeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAsset;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	UMeshPaintGpuSubsystem& GpuSubsystem = UMeshPaintGpuSubsystem::GetChecked();
	const FMeshPaintBrush SmallDab = MakeSmallDab();
	UTexture2D* TextureB = MakeFilledTexture();
	UMaterial* MaterialB = MakeSamplingMaterial(TextureB);
	if (MaterialB == nullptr)
	{
		AddInfo(TEXT("Skipped, materials can't be compiled here."));
		return true;
	}

	// The meshes of this test are painted through atlases. The two section mesh overlaps in UV0 and would get a sample list
	// otherwise, which TextureAsset.OverlappingUVs and the SampleListPaint tests cover.
	IConsoleVariable* PositionSource = IConsoleManager::Get().FindConsoleVariable(TEXT("MeshPaint.Gpu.PositionSource"));
	if (!TestNotNull(TEXT("MeshPaint.Gpu.PositionSource exists"), PositionSource))
	{
		return false;
	}
	const int32 PositionSourceBefore = PositionSource->GetInt();
	PositionSource->Set(1);
	ON_SCOPE_EXIT
	{
		PositionSource->Set(PositionSourceBefore);
	};

	// The two section mesh overlaps in UV0, and the warning comes once per atlas. How many atlases the cases bake is not the
	// point of this test, so any number of warnings is expected.
	GpuSubsystem.ReleaseAll();
	AddExpectedMessagePlain(TEXT("overlap in channel 0 for the surfaces that use"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);

	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);
	if (!RunSharedStrokeCases(*this, true))
	{
		return false;
	}

	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	TCHAR const* BackendNames[] = { TEXT("CPU"), TEXT("GPU") };

	// Parity, on section 0 only. The dabs reach into section 1, which doesn't sample the texture.
	{
		UTexture2D* Textures[2] = { MakeFilledTexture(), MakeFilledTexture() };
		const FImage StartImage = Tests::GetSourceImage(Textures[0]);
		const FMeshPaintBrush Brush = Tests::MakeTestBrush(0.5f);
		const TArray<FMeshPaintDab> Dabs = Tests::MakeDabLine(Section0Location, FVector::UpVector);
		for (int32 BackendIndex = 0; BackendIndex < 2; ++BackendIndex)
		{
			UMaterial* Material = MakeSamplingMaterial(Textures[BackendIndex]);
			Tests::FTestPaintScene Scene(Mesh, { Material, MaterialB });
			if (!TestNotNull(TEXT("The parity scene"), Scene.Component))
			{
				return false;
			}
			BackendChoice.UseGpu(BackendIndex == 1);
			UMeshComponent* Components[] = { Scene.Component };
			TestEqual(FString::Printf(TEXT("Parity, %s: one painted component"), BackendNames[BackendIndex]), RunStroke(Components, Textures[BackendIndex], 0, Brush, Dabs), 1);
		}
		TestTrue(TEXT("Parity: the GPU painted its copy"), IsPaintedOnGpu(Textures[1]));
		TestTrue(TEXT("Parity: the stroke painted something"), Tests::CountDifferentTexels(Tests::GetSourceImage(Textures[0]), StartImage, Tests::ParityTolerance) > 0);
		TestEqual(TEXT("Parity: every texel matches the CPU backend"), Tests::CountDifferentTexels(Tests::GetSourceImage(Textures[0]), Tests::GetSourceImage(Textures[1]), Tests::ParityTolerance), 0);
	}

	// The cases below run on both backends.
	for (int32 BackendIndex = 0; BackendIndex < 2; ++BackendIndex)
	{
		const bool bGpu = BackendIndex == 1;
		TCHAR const* BackendName = BackendNames[BackendIndex];
		BackendChoice.UseGpu(bGpu);

		// Fill with slots { MB, MA }: only the texels of section 1 change.
		{
			UTexture2D* Texture = MakeFilledTexture();
			UMaterial* Material = MakeSamplingMaterial(Texture);
			Tests::FTestPaintScene Scene(Mesh, { MaterialB, Material });
			if (!TestNotNull(TEXT("The fill scene"), Scene.Component))
			{
				return false;
			}
			const FImage StartImage = Tests::GetSourceImage(Texture);
			UMeshComponent* Components[] = { Scene.Component };
			FMeshPaintTextureTarget Target;
			Target.Texture = Texture;
			{
				FMeshPaintStroke Stroke(Components, Target, SmallDab, INVTEXT("Texture asset test fill"));
				Stroke.Fill();
				Stroke.End();
			}
			if (bGpu)
			{
				TestTrue(TEXT("Fill, GPU: painted by the GPU backend as a texture asset"), IsPaintedOnGpu(Texture));
			}
			TestTrue(FString::Printf(TEXT("Fill, %s: texel (38, 32) is painted"), BackendName), Tests::IsNearColor(GetTexel(Texture, 38, 32), PaintedColor, 1));
			const FImage Image = Tests::GetSourceImage(Texture);
			int32 NumChangedLeft = 0;
			for (int32 Y = 0; Y < TextureSize; ++Y)
			{
				for (int32 X = 0; X <= 13; ++X)
				{
					const int64 TexelIndex = (int64)Y * TextureSize + X;
					if (Image.AsBGRA8()[TexelIndex] != StartImage.AsBGRA8()[TexelIndex])
					{
						++NumChangedLeft;
					}
				}
			}
			TestEqual(FString::Printf(TEXT("Fill, %s: every texel with x <= 13 is bit exact"), BackendName), NumChangedLeft, 0);
		}

		// An HDR source keeps its format and its values above one.
		{
			UTexture2D* Texture = Tests::MakeTestTextureOfFormat(FIntPoint(TextureSize, TextureSize), TSF_RGBA16F, FLinearColor(4.0f, 4.0f, 4.0f, 1.0f), false);
			UMaterial* Material = MakeSamplingMaterial(Texture);
			if (!TestNotNull(TEXT("The HDR material"), Material))
			{
				return false;
			}
			Tests::FTestPaintScene Scene(Mesh, { Material, Material });
			if (!TestNotNull(TEXT("The HDR scene"), Scene.Component))
			{
				return false;
			}
			FMeshPaintBrush Brush = SmallDab;
			Brush.PaintColor = FLinearColor(0.5f, 0.25f, 0.125f, 1.0f);
			UMeshComponent* Components[] = { Scene.Component };
			TestEqual(FString::Printf(TEXT("HDR, %s: one painted component"), BackendName), RunDab(Components, Texture, 0, Brush, Section0Location), 1);
			if (bGpu)
			{
				TestTrue(TEXT("HDR, GPU: painted by the GPU backend as a texture asset"), IsPaintedOnGpu(Texture));
			}
			TestEqual(FString::Printf(TEXT("HDR, %s: the source is still RGBA16F"), BackendName), (int32)Texture->GetPartial<FTextureBuildData>().Source.GetFormat(), (int32)TSF_RGBA16F);
			const FLinearColor Painted = GetLinearTexel(Texture, 38, 32);
			TestTrue(FString::Printf(TEXT("HDR, %s: texel (38, 32) is the paint color"), BackendName), FVector3f(Painted.R, Painted.G, Painted.B).Equals(FVector3f(0.5f, 0.25f, 0.125f), 1.e-3f));
			TestTrue(FString::Printf(TEXT("HDR, %s: texel (0, 0) is exactly (4, 4, 4, 1)"), BackendName), GetLinearTexel(Texture, 0, 0) == FLinearColor(4.0f, 4.0f, 4.0f, 1.0f));
		}

		// A size that is neither a power of two nor square, and a dab that covers the whole mesh.
		{
			UTexture2D* Texture = Tests::MakeTestTexture(FIntPoint(100, 60), [](const int32 InX, const int32 InY)
			{
				return StartColor;
			});
			UMaterial* Material = MakeSamplingMaterial(Texture);
			Tests::FTestPaintScene Scene(Mesh, { Material, Material });
			if (!TestNotNull(TEXT("The odd size scene"), Scene.Component))
			{
				return false;
			}
			FMeshPaintBrush Brush = SmallDab;
			Brush.Radius = 200.0f;
			UMeshComponent* Components[] = { Scene.Component };
			TestEqual(FString::Printf(TEXT("Odd size, %s: one painted component"), BackendName), RunDab(Components, Texture, 0, Brush, FVector::ZeroVector), 1);
			if (bGpu)
			{
				TestTrue(TEXT("Odd size, GPU: painted by the GPU backend as a texture asset"), IsPaintedOnGpu(Texture));
			}
			if (TestTrue(FString::Printf(TEXT("Odd size, %s: the source is still 100 x 60"), BackendName), Texture->GetPartial<FTextureBuildData>().Source.GetSizeX() == 100 && Texture->GetPartial<FTextureBuildData>().Source.GetSizeY() == 60))
			{
				TestTrue(FString::Printf(TEXT("Odd size, %s: texel (0, 0) is painted"), BackendName), Tests::IsNearColor(GetTexel(Texture, 0, 0), PaintedColor, 1));
				TestTrue(FString::Printf(TEXT("Odd size, %s: texel (99, 59) is painted"), BackendName), Tests::IsNearColor(GetTexel(Texture, 99, 59), PaintedColor, 1));
			}
		}

		// Review Focus 2: an sRGB source holds the sRGB encoding of the painted linear color.
		{
			UTexture2D* Texture = Tests::MakeTestTextureOfFormat(FIntPoint(TextureSize, TextureSize), TSF_BGRA8, FLinearColor(StartColor), true);
			UMaterial* Material = MakeSamplingMaterial(Texture);
			if (!TestNotNull(TEXT("The sRGB material"), Material))
			{
				return false;
			}
			Tests::FTestPaintScene Scene(Mesh, { Material, Material });
			if (!TestNotNull(TEXT("The sRGB scene"), Scene.Component))
			{
				return false;
			}
			FMeshPaintBrush Brush = SmallDab;
			Brush.PaintColor = FLinearColor(0.5f, 0.5f, 0.5f, 1.0f);
			UMeshComponent* Components[] = { Scene.Component };
			TestEqual(FString::Printf(TEXT("sRGB, %s: one painted component"), BackendName), RunDab(Components, Texture, 0, Brush, Section0Location), 1);
			if (bGpu)
			{
				TestTrue(TEXT("sRGB, GPU: painted by the GPU backend as a texture asset"), IsPaintedOnGpu(Texture));
			}
			FColor Expected = FLinearColor(0.5f, 0.5f, 0.5f).ToFColorSRGB();
			const FColor Committed = GetTexel(Texture, 38, 32);
			Expected.A = Committed.A;
			TestTrue(FString::Printf(TEXT("sRGB, %s: texel (38, 32) is the sRGB encoding of 0.5"), BackendName), Tests::IsNearColor(Committed, Expected, 1));
		}

		// The texture repeats: UVs one whole tile over paint the texels they map to in the tile of the texture.
		{
			UTexture2D* Texture = MakeFilledTexture();
			UMaterial* Material = MakeSamplingMaterial(Texture);
			UStaticMesh* ShiftedMesh = Tests::MakeTwoSectionTestMesh(false, FVector2f(1.0f, 0.0f));
			if (!TestNotNull(TEXT("The shifted UV mesh"), ShiftedMesh))
			{
				return false;
			}
			Tests::FTestPaintScene Scene(ShiftedMesh, { Material, Material });
			if (!TestNotNull(TEXT("The shifted UV scene"), Scene.Component))
			{
				return false;
			}
			const FImage StartImage = Tests::GetSourceImage(Texture);
			const FGuid StartId = Texture->GetPartial<FTextureBuildData>().Source.GetId();
			FMeshPaintBrush Brush = SmallDab;
			Brush.Radius = 200.0f;
			UMeshComponent* Components[] = { Scene.Component };
			TestEqual(FString::Printf(TEXT("UVs in another tile, %s: one painted component"), BackendName), RunDab(Components, Texture, 0, Brush, FVector::ZeroVector), 1);
			TestTrue(FString::Printf(TEXT("UVs in another tile, %s: the texture is painted"), BackendName), Tests::CountDifferentTexels(Tests::GetSourceImage(Texture), StartImage, 0) > 0);
			TestTrue(FString::Printf(TEXT("UVs in another tile, %s: the source id changed"), BackendName), Texture->GetPartial<FTextureBuildData>().Source.GetId() != StartId);
		}
	}
	BackendChoice.UseGpu(true);

	// Review Focus 4: a material reassigned between two strokes of one session moves the texture to another section.
	{
		UStaticMesh* SessionMesh = Tests::MakeTwoSectionTestMesh();
		UTexture2D* Texture = MakeFilledTexture();
		UMaterial* Material = MakeSamplingMaterial(Texture);
		if (!TestNotNull(TEXT("The reassignment mesh"), SessionMesh))
		{
			return false;
		}
		Tests::FTestPaintScene Scene(SessionMesh, { MaterialB, Material });
		if (!TestNotNull(TEXT("The reassignment scene"), Scene.Component))
		{
			return false;
		}
		UE::MeshPaintingCore::FMeshPaintSession PaintSession;
		UMeshComponent* Components[] = { Scene.Component };
		PaintSession.SetComponents(Components);
		const FImage StartImage = Tests::GetSourceImage(Texture);

		TestEqual(TEXT("Reassignment: the first stroke paints the component"), RunDab(Components, Texture, 0, SmallDab, Section1Location, &PaintSession), 1);
		TestTrue(TEXT("Reassignment: the first stroke paints texel (38, 32) through section 1"), Tests::IsNearColor(GetTexel(Texture, 38, 32), PaintedColor, 1));

		Texture->GetPartial<FTextureBuildData>().Source.Init(StartImage);
		Texture->UpdateResource();
		TestTrue(TEXT("Reassignment: texel (38, 32) is reset between the strokes"), GetTexel(Texture, 38, 32) == StartColor);

		Scene.Component->SetMaterial(0, Material);
		Scene.Component->SetMaterial(1, MaterialB);
		TestEqual(TEXT("Reassignment: the second stroke paints the component"), RunDab(Components, Texture, 0, SmallDab, Section0Location, &PaintSession), 1);
		TestTrue(TEXT("Reassignment: painted by the GPU backend as a texture asset"), IsPaintedOnGpu(Texture));
		TestTrue(TEXT("Reassignment: the second stroke paints texel (38, 32) through section 0"), Tests::IsNearColor(GetTexel(Texture, 38, 32), PaintedColor, 1));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetOverlappingUVsTest, "Editor.MeshPainting.Gpu.TextureAsset.OverlappingUVs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetOverlappingUVsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAsset;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);
	UMeshPaintGpuSubsystem& GpuSubsystem = UMeshPaintGpuSubsystem::GetChecked();
	if (MakeSamplingMaterial(MakeFilledTexture()) == nullptr)
	{
		AddInfo(TEXT("Skipped, materials can't be compiled here."));
		return true;
	}
	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	// Every atlas is baked in this test, so the warning count doesn't depend on the tests that ran before. The sections overlap
	// in UV0 for u 0.25..0.75.
	GpuSubsystem.ReleaseAll();

	// Paint through the overlap: through a position atlas, which only reaches a texel through its first surface, then as
	// the mesh is painted when nothing is asked for, through a sample list, which reaches it through both sections.
	IConsoleVariable* PositionSource = IConsoleManager::Get().FindConsoleVariable(TEXT("MeshPaint.Gpu.PositionSource"));
	if (!TestNotNull(TEXT("MeshPaint.Gpu.PositionSource exists"), PositionSource))
	{
		return false;
	}
	const int32 PositionSourceBefore = PositionSource->GetInt();
	ON_SCOPE_EXIT
	{
		PositionSource->Set(PositionSourceBefore);
	};
	for (const bool bThroughAtlas : { true, false })
	{
		PositionSource->Set(bThroughAtlas ? 1 : 0);
		UTexture2D* Texture = MakeFilledTexture();
		UMaterial* Material = MakeSamplingMaterial(Texture);
		Tests::FTestPaintScene Scene(Mesh, { Material, Material });
		// Another component of the mesh, away from the dabs, on the same atlas.
		Tests::FTestPaintScene FarScene(Mesh, { Material, Material }, FTransform(FVector(0.0, 500.0, 0.0)));
		if (!TestNotNull(TEXT("The paint scene"), Scene.Component) || !TestNotNull(TEXT("The far scene"), FarScene.Component))
		{
			return false;
		}
		const FImage StartImage = Tests::GetSourceImage(Texture);
		// Once for the life of the atlas. The first stroke warns, and the count of 1 also proves that the second stroke, on the
		// same atlas, logs nothing more. Matched on more than "overlap", which the names of the checks contain.
		if (bThroughAtlas)
		{
			AddExpectedMessagePlain(FString::Printf(TEXT("overlap in channel 0 for the surfaces that use %s ("), *Texture->GetPathName()), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		}

		UMeshComponent* Components[] = { Scene.Component, FarScene.Component };
		TestEqual(TEXT("Section 0: one painted component"), RunDab(Components, Texture, 0, MakeSmallDab(), Section0Location), 1);
		TestTrue(TEXT("Section 0: texel (38, 32) is painted"), Tests::IsNearColor(GetTexel(Texture, 38, 32), PaintedColor, 1));

		Texture->GetPartial<FTextureBuildData>().Source.Init(StartImage);
		Texture->UpdateResource();
		UMeshComponent* NearComponents[] = { Scene.Component };
		// The small dab on section 1 only reaches overlapped texels. Radius 15 spans x 8.5..38.5, all on section 1, which reaches
		// u 0.83 past the overlap, and still covers the point that maps to (38, 32).
		FMeshPaintBrush WideBrush = MakeSmallDab();
		WideBrush.Radius = 15.0f;
		TestEqual(TEXT("Section 1: one painted component"), RunDab(NearComponents, Texture, 0, WideBrush, Section1Location), 1);
		const FImage Image = Tests::GetSourceImage(Texture);
		int32 NumChangedSection1Only = 0;
		for (int32 Y = 0; Y < TextureSize; ++Y)
		{
			for (int32 X = 48; X < TextureSize; ++X)
			{
				const int64 TexelIndex = (int64)Y * TextureSize + X;
				if (Image.AsBGRA8()[TexelIndex] != StartImage.AsBGRA8()[TexelIndex])
				{
					++NumChangedSection1Only;
				}
			}
		}
		TestTrue(TEXT("Section 1: the dab painted texels that only section 1 maps to"), NumChangedSection1Only > 0);
		if (bThroughAtlas)
		{
			// The limit of an atlas: section 0 is rasterized first and holds the texel, so a dab on section 1 doesn't reach it.
			TestTrue(TEXT("Section 1: texel (38, 32) is unchanged through an atlas"), GetTexel(Texture, 38, 32) == StartColor);
		}
		else
		{
			TestTrue(TEXT("Section 1: texel (38, 32) is painted through a sample list, as the CPU backend paints it"), GetTexel(Texture, 38, 32) != StartColor);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetScriptingTest, "Editor.MeshPainting.Gpu.TextureAsset.Scripting", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetScriptingTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAsset;

	UMeshPaintScriptingSubsystem* Scripting = GEditor->GetEditorSubsystem<UMeshPaintScriptingSubsystem>();
	if (!TestNotNull(TEXT("The scripting subsystem"), Scripting))
	{
		return false;
	}

	UTexture2D* TextureA = MakeFilledTexture();
	UTexture2D* TextureB = MakeFilledTexture();
	UMaterial* MaterialA = MakeSamplingMaterial(TextureA);
	if (MaterialA == nullptr)
	{
		AddInfo(TEXT("Skipped, materials can't be compiled here."));
		return true;
	}
	UMaterial* MaterialB = MakeSamplingMaterial(TextureB);
	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("Material B"), MaterialB) || !TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	Tests::FTestPaintScene Scene(Mesh, { MaterialB, MaterialA });
	if (!TestNotNull(TEXT("The scene"), Scene.Component))
	{
		return false;
	}

	const TArray<UMeshComponent*> Components = { Scene.Component };
	const FMeshPaintBrush SmallDab = MakeSmallDab();
	FMeshPaintDab Dab;
	Dab.Location = Section1Location;
	const TArray<FMeshPaintDab> Dabs = { Dab };

	TestEqual(TEXT("PaintStroke on a texture asset: one painted component"), Scripting->PaintStroke(Components, EMeshPaintStrokeTarget::TextureAsset, SmallDab, Dabs, TextureA, 0), 1);
	TestTrue(TEXT("PaintStroke on a texture asset: texel (38, 32) is painted through section 1"), Tests::IsNearColor(GetTexel(TextureA, 38, 32), PaintedColor, 1));

	const TArray<FVector> Locations = { Section1Location, Section0Location };
	const TArray<FMeshPaintSample> Samples = Scripting->SamplePaint(Components, EMeshPaintStrokeTarget::TextureAsset, Locations, 1.0f, 0, TextureA, 0);
	if (TestEqual(TEXT("SamplePaint on a texture asset: one sample per location"), Samples.Num(), 2))
	{
		TestTrue(TEXT("SamplePaint on a texture asset: the sample on section 1 is valid"), Samples[0].bValid);
		TestTrue(TEXT("SamplePaint on a texture asset: the sample on section 1 is the paint color"),
			FVector3f(Samples[0].Color.R, Samples[0].Color.G, Samples[0].Color.B).Equals(FVector3f(1.0f, 0.0f, 0.0f), 0.01f));
		TestFalse(TEXT("SamplePaint on a texture asset: the sample on section 0, which doesn't sample the texture, is not valid"), Samples[1].bValid);
	}

	// PaintStroke is one undoable transaction, named by the description.
	TestEqual(TEXT("PaintStroke: the undo entry has the default name"), GEditor->Trans->GetUndoContext().Title.ToString(), FString(TEXT("Mesh Paint Stroke")));
	GEditor->UndoTransaction();
	TestTrue(TEXT("PaintStroke on a texture asset: one undo restores texel (38, 32) to its start value"), GetTexel(TextureA, 38, 32) == StartColor);

	// Fill paints every section that samples the texture, and only those.
	TestEqual(TEXT("Fill on a texture asset: one painted component"), Scripting->Fill(Components, EMeshPaintStrokeTarget::TextureAsset, SmallDab, TextureA, 0, INVTEXT("Scripted Fill")), 1);
	TestTrue(TEXT("Fill on a texture asset: texel (38, 32) on section 1 is painted"), Tests::IsNearColor(GetTexel(TextureA, 38, 32), PaintedColor, 1));
	TestEqual(TEXT("Fill: the undo entry has the name given"), GEditor->Trans->GetUndoContext().Title.ToString(), FString(TEXT("Scripted Fill")));
	GEditor->UndoTransaction();
	TestTrue(TEXT("Fill on a texture asset: one undo restores texel (38, 32) to its start value"), GetTexel(TextureA, 38, 32) == StartColor);

	// The deprecated texture functions still paint and sample.
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	TestEqual(TEXT("PaintTextureStroke (deprecated): one painted component"), Scripting->PaintTextureStroke(Components, TextureA, 0, SmallDab, Dabs), 1);
	TestEqual(TEXT("SampleTexturePaint (deprecated): one sample per location"), Scripting->SampleTexturePaint(Components, TextureA, 0, Locations, 1.0f).Num(), 2);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	GEditor->UndoTransaction();

	// RaiseScriptError only reports from inside a script frame, as Python calls run. The frame logs each error as a script warning.
	const auto CaptureScriptErrors = [](TFunction<void()>&& InCall) -> FString
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(InCall));
		return Capture.GetCapturedMessage();
	};

	AddExpectedError(TEXT("texture is None"), EAutomationExpectedErrorFlags::Contains, 2, false);
	int32 NumPainted = INDEX_NONE;
	FString Errors = CaptureScriptErrors([Scripting, &Components, &SmallDab, &Dabs, &NumPainted]()
	{
		NumPainted = Scripting->PaintStroke(Components, EMeshPaintStrokeTarget::TextureAsset, SmallDab, Dabs);
	});
	TestEqual(TEXT("PaintStroke on a texture asset without a texture returns 0"), NumPainted, 0);
	TestTrue(TEXT("PaintStroke on a texture asset without a texture raises one script error"), Errors.Contains(TEXT("texture is None")) && !Errors.Contains(TEXT("\n")));

	TArray<FMeshPaintSample> NullTextureSamples;
	Errors = CaptureScriptErrors([Scripting, &Components, &Locations, &NullTextureSamples]()
	{
		NullTextureSamples = Scripting->SamplePaint(Components, EMeshPaintStrokeTarget::TextureAsset, Locations, 1.0f);
	});
	TestTrue(TEXT("SamplePaint on a texture asset without a texture returns no sample"), NullTextureSamples.IsEmpty());
	TestTrue(TEXT("SamplePaint on a texture asset without a texture raises one script error"), Errors.Contains(TEXT("texture is None")) && !Errors.Contains(TEXT("\n")));

	AddExpectedError(TEXT("uv_channel must not be negative, got -1"), EAutomationExpectedErrorFlags::Contains, 1, false);
	Errors = CaptureScriptErrors([Scripting, &Components, TextureA, &SmallDab, &Dabs, &NumPainted]()
	{
		NumPainted = Scripting->PaintStroke(Components, EMeshPaintStrokeTarget::TextureAsset, SmallDab, Dabs, TextureA, -1);
	});
	TestEqual(TEXT("PaintStroke with a negative UV channel returns 0"), NumPainted, 0);
	TestTrue(TEXT("PaintStroke with a negative UV channel raises a script error"), Errors.Contains(TEXT("uv_channel must not be negative, got -1.")));

	UTexture2D* NormalMap = MakeFilledTexture();
	NormalMap->PreEditChange(nullptr);
	NormalMap->CompressionSettings = TC_Normalmap;
	NormalMap->PostEditChange();
	AddExpectedError(TEXT("texture can't be painted: "), EAutomationExpectedErrorFlags::Contains, 1, false);
	Errors = CaptureScriptErrors([Scripting, &Components, NormalMap, &SmallDab, &Dabs, &NumPainted]()
	{
		NumPainted = Scripting->PaintStroke(Components, EMeshPaintStrokeTarget::TextureAsset, SmallDab, Dabs, NormalMap, 0);
	});
	TestEqual(TEXT("PaintStroke with a normal map returns 0"), NumPainted, 0);
	const FString NormalMapText = UE::MeshPaintingCore::GetTextureAssetPaintSupportText(UE::MeshPaintingCore::ETextureAssetPaintSupport::NormalMap).ToString();
	TestTrue(TEXT("PaintStroke with a normal map raises the support text"), Errors.Contains(FString::Printf(TEXT("texture can't be painted: %s"), *NormalMapText)) && !Errors.Contains(TEXT("..")));

	AddExpectedError(TEXT("texture is only used by the TEXTURE_ASSET target."), EAutomationExpectedErrorFlags::Contains, 2, false);
	Errors = CaptureScriptErrors([Scripting, &Components, TextureA, &SmallDab, &Dabs, &NumPainted]()
	{
		NumPainted = Scripting->PaintStroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, SmallDab, Dabs, TextureA, 0);
	});
	TestEqual(TEXT("PaintStroke with a texture on another target returns 0"), NumPainted, 0);
	TestTrue(TEXT("PaintStroke with a texture on another target raises a script error"), Errors.Contains(TEXT("texture is only used by the TEXTURE_ASSET target.")));

	TArray<FMeshPaintSample> OtherTargetSamples;
	Errors = CaptureScriptErrors([Scripting, &Components, &Locations, TextureA, &OtherTargetSamples]()
	{
		OtherTargetSamples = Scripting->SamplePaint(Components, EMeshPaintStrokeTarget::VertexColor, Locations, 1.0f, 0, TextureA, 0);
	});
	TestTrue(TEXT("SamplePaint with a texture on another target returns no sample"), OtherTargetSamples.IsEmpty());
	TestTrue(TEXT("SamplePaint with a texture on another target raises a script error"), Errors.Contains(TEXT("texture is only used by the TEXTURE_ASSET target.")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetPaintableListTest, "Editor.MeshPainting.Gpu.TextureAsset.PaintableList", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetPaintableListTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using namespace UE::MeshPaintingGpu::Tests::TextureAsset;
	using namespace UE::MeshPaintingCore;

	UTexture2D* TextureA = MakeFilledTexture();
	UTexture2D* TextureB = MakeFilledTexture();
	UTexture2D* TextureH = Tests::MakeTestTextureOfFormat(FIntPoint(TextureSize, TextureSize), TSF_RGBA16F, FLinearColor(0.25f, 0.25f, 0.25f, 1.0f), false);
	UTexture2D* TextureN = MakeFilledTexture();
	TextureN->PreEditChange(nullptr);
	TextureN->CompressionSettings = TC_Normalmap;
	TextureN->PostEditChange();
	UTexture2D* TextureM = MakeFilledTexture();

	const auto MakeSample = [](UTexture* InTexture, const int32 InUVChannel, const bool bInCoordinateNode = false, const bool bInDefault = false)
	{
		Tests::FTestTextureSample Sample;
		Sample.Texture = InTexture;
		Sample.UVChannel = InUVChannel;
		Sample.bCoordinateNode = bInCoordinateNode;
		Sample.bDefaultPaintTexture = bInDefault;
		return Sample;
	};
	UMaterial* Material10 = Tests::MakeTestMaterial({ MakeSample(TextureA, 0), MakeSample(TextureH, 0) });
	if (Material10 == nullptr)
	{
		AddInfo(TEXT("Skipped, materials can't be compiled here."));
		return true;
	}
	UMaterial* Material11 = Tests::MakeTestMaterial({ MakeSample(TextureB, 1, true), MakeSample(TextureN, 0) });
	UMaterial* Material2 = Tests::MakeTestMaterial({ MakeSample(TextureA, 0), MakeSample(TextureB, 1, false, true) });
	UMaterial* Material3 = Tests::MakeTestMaterial({ MakeSample(TextureB, 0) });
	UStaticMesh* Mesh = Tests::MakeTwoSectionTestMesh();
	if (!TestNotNull(TEXT("Material 1 slot 1"), Material11) || !TestNotNull(TEXT("Material 2"), Material2) || !TestNotNull(TEXT("Material 3"), Material3)
		|| !TestNotNull(TEXT("The two section mesh"), Mesh))
	{
		return false;
	}
	// Set before the spline mesh uses it, so the material doesn't set the usage itself and log that.
	Material3->SetUsageByFlag(MATUSAGE_SplineMesh, true);
	Material3->PreEditChange(nullptr);
	Material3->PostEditChange();
	FAssetCompilingManager::Get().FinishAllCompilation();

	Tests::FTestPaintScene Scene1(Mesh, { Material10, Material11 });
	Tests::FTestPaintScene Scene2(Mesh, { Material2, Material2 });
	Tests::FTestPaintScene Scene3(Mesh, { Material3, Material3 }, FTransform::Identity, UInstancedStaticMeshComponent::StaticClass());
	if (!TestNotNull(TEXT("Scene 1"), Scene1.Component) || !TestNotNull(TEXT("Scene 2"), Scene2.Component) || !TestNotNull(TEXT("Scene 3"), Scene3.Component))
	{
		return false;
	}
	Scene1.Component->SetMeshPaintTexture(TextureM);

	const auto Describe = [](TConstArrayView<FPaintableTexture> InTextures, TConstArrayView<TPair<UTexture*, FString>> InNames)
	{
		FString Text;
		for (FPaintableTexture const& Entry : InTextures)
		{
			FString Name = TEXT("?");
			for (TPair<UTexture*, FString> const& Pair : InNames)
			{
				if (Pair.Key == Entry.Texture)
				{
					Name = Pair.Value;
				}
			}
			Text += FString::Printf(TEXT("%s%s/%d%s"), Text.IsEmpty() ? TEXT("") : TEXT(" "), *Name, Entry.UVChannelIndex, Entry.bIsMeshTexture ? TEXT("m") : TEXT(""));
		}
		return Text;
	};
	const TArray<TPair<UTexture*, FString>> Names = { { TextureA, TEXT("TA") }, { TextureB, TEXT("TB") }, { TextureH, TEXT("TH") }, { TextureN, TEXT("TN") }, { TextureM, TEXT("TM") } };

	UE::MeshPaintingCore::Private::FAdapterCache AdapterCache;
	const auto FindAdapter = [&AdapterCache](UMeshComponent* InComponent) -> IMeshPaintComponentAdapter const*
	{
		return AdapterCache.FindOrCreate(InComponent, 0).Get();
	};

	{
		UMeshComponent* Components[] = { Scene1.Component };
		const FTextureAssetChoices Choices = FindPaintableTextureAssets(Components, FindAdapter, nullptr, 0);
		TestEqual(TEXT("{ 1 }: the list"), Describe(Choices.Textures, Names), FString(TEXT("TA/0 TH/0 TB/1")));
		TestEqual(TEXT("{ 1 }: selected the first, there is no default"), Choices.SelectedIndex, 0);

		int32 DefaultIndex = INDEX_NONE;
		TArray<FPaintableTexture> LegacyTextures;
		IMeshPaintComponentAdapter::DefaultQueryPaintableTextures(0, Scene1.Component, DefaultIndex, LegacyTextures);
		TestEqual(TEXT("Legacy list of slot 1.0 is unchanged: TA, then the mesh paint texture, no TH"), Describe(LegacyTextures, Names), FString(TEXT("TA/0 TM/0m")));
	}

	{
		UMeshComponent* Components[] = { Scene1.Component, Scene2.Component };
		const FTextureAssetChoices NoCurrent = FindPaintableTextureAssets(Components, FindAdapter, nullptr, 0);
		TestEqual(TEXT("{ 1, 2 }: the list"), Describe(NoCurrent.Textures, Names), FString(TEXT("TA/0 TB/1")));
		TestEqual(TEXT("{ 1, 2 }, no current texture: the default TB is selected"), NoCurrent.SelectedIndex, 1);
		TestEqual(TEXT("{ 1, 2 }, current TA: TA is selected"), FindPaintableTextureAssets(Components, FindAdapter, TextureA, 0).SelectedIndex, 0);
		TestEqual(TEXT("{ 1, 2 }, current TA on another UV channel: TA is selected"), FindPaintableTextureAssets(Components, FindAdapter, TextureA, 3).SelectedIndex, 0);
		TestEqual(TEXT("{ 1, 2 }, current TH, not in the list: the default TB is selected"), FindPaintableTextureAssets(Components, FindAdapter, TextureH, 0).SelectedIndex, 1);
	}

	{
		UMeshComponent* Components[] = { Scene1.Component, Scene3.Component };
		const FTextureAssetChoices Choices = FindPaintableTextureAssets(Components, FindAdapter, nullptr, 0);
		TestEqual(TEXT("{ 1, 3 }: the instanced mesh is skipped"), Describe(Choices.Textures, Names), FString(TEXT("TA/0 TH/0 TB/1")));
	}

	{
		UMeshComponent* Components[] = { Scene3.Component };
		const FTextureAssetChoices Choices = FindPaintableTextureAssets(Components, FindAdapter, nullptr, 0);
		TestTrue(TEXT("{ 3 }: an empty list"), Choices.Textures.IsEmpty());
		TestEqual(TEXT("{ 3 }: nothing selected"), Choices.SelectedIndex, (int32)INDEX_NONE);
	}

	// A parent instance sets the parameter to TP, the instance on the component replaces it with TB. Nothing samples TP.
	{
		UTexture2D* ParentTexture = MakeFilledTexture();
		UTexture2D* DefaultTexture = MakeFilledTexture();
		const FName ParameterName(TEXT("PaintTexture"));
		Tests::FTestTextureSample ParameterSample;
		ParameterSample.Texture = DefaultTexture;
		ParameterSample.UVChannel = 1;
		ParameterSample.ParameterName = ParameterName;
		UMaterial* ParameterMaterial = Tests::MakeTestMaterial({ ParameterSample });
		if (!TestNotNull(TEXT("The parameter material"), ParameterMaterial))
		{
			return false;
		}
		UMaterialInstanceConstant* ParentInstance = Tests::MakeTestMaterialInstance(ParameterMaterial, ParameterName, ParentTexture);
		UMaterialInstanceConstant* Instance = Tests::MakeTestMaterialInstance(ParentInstance, ParameterName, TextureB);
		Tests::FTestPaintScene InstanceScene(Mesh, { Instance, Instance });
		if (!TestNotNull(TEXT("The instance scene"), InstanceScene.Component))
		{
			return false;
		}

		UMeshComponent* Components[] = { InstanceScene.Component };
		const FTextureAssetChoices Choices = FindPaintableTextureAssets(Components, FindAdapter, nullptr, 0);
		const bool bListsParentTexture = Choices.Textures.ContainsByPredicate([ParentTexture](FPaintableTexture const& InEntry) { return InEntry.Texture == ParentTexture; });
		const bool bListsTextureB = Choices.Textures.ContainsByPredicate([TextureB](FPaintableTexture const& InEntry) { return InEntry.Texture == TextureB; });
		TestTrue(TEXT("The value of the component's instance is listed"), bListsTextureB);
		TestFalse(TEXT("The replaced value of the parent instance is not listed"), bListsParentTexture);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

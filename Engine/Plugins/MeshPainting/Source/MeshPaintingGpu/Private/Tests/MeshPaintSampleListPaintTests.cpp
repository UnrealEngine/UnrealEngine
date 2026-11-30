// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/StaticMeshComponent.h"
#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "MeshPaintCore.h"
#include "MeshPaintGpuSubsystem.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintTextureGpuBackend.h"
#include "MeshPaintUVAtlas.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "DynamicRHI.h"
#include "RHIFeatureLevel.h"
#include "RHIGlobals.h"
#include "Templates/Function.h"
#include "Tests/MeshPaintGpuTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

// Painting a mesh whose UVs map several surface points to a texel. The CPU backend rasterizes every triangle under a dab,
// so it paints a texel through any of its surfaces and is what the GPU is held to. Through a position atlas the GPU only
// reaches a texel through its first surface, through a sample list it reaches it through all of them.

namespace UE::MeshPaintingGpu::Tests
{
	/** Quads in the plane z = 0 that face +Z, each with a UV rect of its own choosing, so they can be stacked in UV space. */
	struct FStackedPaintQuads
	{
		/** A quad from InMin to InMax, mapped corner for corner to the UV rect. With bInMirror it is the image across x = 0. */
		void AddQuad(const FVector2f InMin, const FVector2f InMax, const FVector2f InUVMin, const FVector2f InUVMax, const bool bInMirror = false)
		{
			const float Sign = bInMirror ? -1.0f : 1.0f;
			const uint32 First = (uint32)Storage.Positions.Num();
			Storage.Positions.Add(FVector3f(Sign * InMin.X, InMin.Y, 0.0f));
			Storage.Positions.Add(FVector3f(Sign * InMax.X, InMin.Y, 0.0f));
			Storage.Positions.Add(FVector3f(Sign * InMax.X, InMax.Y, 0.0f));
			Storage.Positions.Add(FVector3f(Sign * InMin.X, InMax.Y, 0.0f));
			Storage.UVs.Add(FVector2f(InUVMin.X, InUVMin.Y));
			Storage.UVs.Add(FVector2f(InUVMax.X, InUVMin.Y));
			Storage.UVs.Add(FVector2f(InUVMax.X, InUVMax.Y));
			Storage.UVs.Add(FVector2f(InUVMin.X, InUVMax.Y));
			// The paint adapters call a triangle front facing from the side of (V2 - V0) x (V1 - V0). The mirror image
			// winds the other way to face +Z as well.
			const uint32 Plain[6] = { First, First + 2, First + 1, First, First + 3, First + 2 };
			const uint32 Mirrored[6] = { First, First + 1, First + 2, First, First + 2, First + 3 };
			Storage.Indices.Append(bInMirror ? Mirrored : Plain, 6);
		}

		FUVAtlasGeometry GetGeometry() const
		{
			FUVAtlasGeometry Geometry;
			Geometry.Positions = Storage.Positions;
			Geometry.UVs = Storage.UVs;
			Geometry.Indices = Storage.Indices;
			return Geometry;
		}

		FTestGeometryStorage Storage;
	};

	/** How a stroke of the fixture is painted. */
	enum class EStackedPaintBackend : uint8
	{
		Cpu,
		/** On the GPU with MeshPaint.Gpu.PositionSource left automatic. */
		Gpu,
		/** On the GPU through a position atlas, as before sample lists. */
		GpuAtlas,
		/** With MeshPaint.Gpu.AllowSampleLists off, as on a machine that can't paint through sample lists. */
		GpuWithoutSampleLists,
	};

	/** Sets the cvars a backend choice stands for, and puts them back. */
	struct FScopedStackedPaintBackend
	{
		explicit FScopedStackedPaintBackend(const EStackedPaintBackend InBackend)
			: PositionSource(IConsoleManager::Get().FindConsoleVariable(TEXT("MeshPaint.Gpu.PositionSource")))
			, AllowSampleLists(IConsoleManager::Get().FindConsoleVariable(TEXT("MeshPaint.Gpu.AllowSampleLists")))
		{
			BackendChoice.UseGpu(InBackend != EStackedPaintBackend::Cpu);
			if (PositionSource != nullptr && AllowSampleLists != nullptr)
			{
				PositionSourceBefore = PositionSource->GetInt();
				bAllowSampleListsBefore = AllowSampleLists->GetBool();
				PositionSource->Set((InBackend == EStackedPaintBackend::GpuAtlas) ? 1 : 0);
				AllowSampleLists->Set(InBackend != EStackedPaintBackend::GpuWithoutSampleLists);
			}
			UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
		}

		~FScopedStackedPaintBackend()
		{
			if (PositionSource != nullptr && AllowSampleLists != nullptr)
			{
				PositionSource->Set(PositionSourceBefore);
				AllowSampleLists->Set(bAllowSampleListsBefore);
			}
			UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
		}

		FScopedBackendChoice BackendChoice;
		IConsoleVariable* PositionSource = nullptr;
		IConsoleVariable* AllowSampleLists = nullptr;
		int32 PositionSourceBefore = 0;
		bool bAllowSampleListsBefore = true;
	};

	/**
	 * Builds the mesh and a grey texture, lets InPaint paint the component, and returns the committed source. An image
	 * without a size when the scene can't be set up.
	 */
	static FImage PaintStackedQuads(FStackedPaintQuads const& InQuads, const FIntPoint InSize, const EStackedPaintBackend InBackend, TFunctionRef<void(UStaticMeshComponent*)> InPaint)
	{
		const FScopedStackedPaintBackend ScopedBackend(InBackend);
		UStaticMesh* Mesh = MakeTestStaticMesh(InQuads.GetGeometry());
		UTexture2D* Texture = MakeTestTextureOfFormat(InSize, TSF_BGRA8, FLinearColor(0.25f, 0.25f, 0.25f, 1.0f), false);
		FTestPaintScene Scene(Mesh, Texture);
		if (Mesh == nullptr || Texture == nullptr || !Scene.IsValid())
		{
			return FImage();
		}
		InPaint(Scene.Component);
		return GetSourceImage(Texture);
	}

	static void RunStackedStroke(UStaticMeshComponent* InComponent, FMeshPaintBrush const& InBrush, TConstArrayView<FMeshPaintDab> InDabs)
	{
		UMeshComponent* Components[] = { InComponent };
		FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, InBrush, INVTEXT("Mesh paint test stroke"));
		Stroke.ApplyDabs(InDabs);
		Stroke.End();
	}

	/** Dabs along x through InCenter, facing +Z. */
	static TArray<FMeshPaintDab> MakeStackedDabs(FVector const& InCenter, const int32 InNumDabs, const double InSpacing)
	{
		TArray<FMeshPaintDab> Dabs;
		for (int32 Index = 0; Index < InNumDabs; ++Index)
		{
			FMeshPaintDab& Dab = Dabs.AddDefaulted_GetRef();
			Dab.Location = InCenter + FVector(((double)Index - 0.5 * (double)(InNumDabs - 1)) * InSpacing, 0.0, 0.0);
			Dab.Normal = FVector::UpVector;
		}
		return Dabs;
	}

	/**
	 * Of the texels where two images differ by more than a tolerance in a channel, how many are further from the start in
	 * InOther than in InReference, and how many are nearer.
	 */
	static void CountTexelsWithOtherPaint(FImage const& InReference, FImage const& InOther, FImage const& InStart, const int32 InTolerance, int32& OutNumWithMorePaint, int32& OutNumWithLessPaint)
	{
		OutNumWithMorePaint = 0;
		OutNumWithLessPaint = 0;
		const TArrayView64<const FColor> Reference = InReference.AsBGRA8();
		const TArrayView64<const FColor> Other = InOther.AsBGRA8();
		const TArrayView64<const FColor> Start = InStart.AsBGRA8();
		const auto GetPaint = [](FColor const& InTexel, FColor const& InStartTexel) -> int32
		{
			return FMath::Abs((int32)InTexel.R - (int32)InStartTexel.R) + FMath::Abs((int32)InTexel.G - (int32)InStartTexel.G) + FMath::Abs((int32)InTexel.B - (int32)InStartTexel.B);
		};
		for (int64 Index = 0; Index < Reference.Num(); ++Index)
		{
			if (FMath::Abs((int32)Reference[Index].R - (int32)Other[Index].R) <= InTolerance && FMath::Abs((int32)Reference[Index].G - (int32)Other[Index].G) <= InTolerance
				&& FMath::Abs((int32)Reference[Index].B - (int32)Other[Index].B) <= InTolerance)
			{
				continue;
			}
			if (GetPaint(Other[Index], Start[Index]) > GetPaint(Reference[Index], Start[Index]))
			{
				++OutNumWithMorePaint;
			}
			else
			{
				++OutNumWithLessPaint;
			}
		}
	}

	/** How far the 8 bit values of an image are from a grey start, summed over the texels. A measure of the paint on it. */
	static int64 SumDistanceFromStart(FImage const& InImage, FImage const& InStart)
	{
		int64 Sum = 0;
		const TArrayView64<const FColor> Texels = InImage.AsBGRA8();
		const TArrayView64<const FColor> StartTexels = InStart.AsBGRA8();
		for (int64 Index = 0; Index < Texels.Num(); ++Index)
		{
			Sum += FMath::Abs((int32)Texels[Index].R - (int32)StartTexels[Index].R) + FMath::Abs((int32)Texels[Index].G - (int32)StartTexels[Index].G) + FMath::Abs((int32)Texels[Index].B - (int32)StartTexels[Index].B);
		}
		return Sum;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintSampleListPaintParityTest, "Editor.MeshPainting.Gpu.SampleListPaint.Parity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintSampleListPaintParityTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;
	using Tests::EStackedPaintBackend;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	const FIntPoint Size(200, 140);
	const FVector2f UVMin(0.1f, 0.1f);
	const FVector2f UVMax(0.9f, 0.9f);

	// Two shells with the same UVs, the second 200 units along x from the first. The first is the one an atlas keeps.
	Tests::FStackedPaintQuads Shells;
	Shells.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(100.0f, 100.0f), UVMin, UVMax);
	Shells.AddQuad(FVector2f(200.0f, 0.0f), FVector2f(300.0f, 100.0f), UVMin, UVMax);
	// A half and its mirror image across x = 0, welded along the mirror line.
	Tests::FStackedPaintQuads Mirror;
	Mirror.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(100.0f, 100.0f), UVMin, UVMax);
	Mirror.AddQuad(FVector2f(0.0f, 0.0f), FVector2f(100.0f, 100.0f), UVMin, UVMax, true);

	const FImage StartImage = Tests::PaintStackedQuads(Shells, Size, EStackedPaintBackend::Cpu, [](UStaticMeshComponent*) {});
	if (!TestTrue(TEXT("The scene could be set up"), StartImage.SizeX == Size.X && StartImage.SizeY == Size.Y))
	{
		return false;
	}

	// The parity below would also hold if the GPU handed the mesh to the CPU backend. So first: the stroke of the GPU
	// backend on the shells holds the scratch texture that only the passes through sample lists use, 4 bytes per texel
	// more than the same stroke through an atlas.
	{
		const FMeshPaintBrush Brush = Tests::MakeTestBrush(0.5f);
		// On the first shell, which an atlas reaches too.
		const TArray<FMeshPaintDab> Dabs = Tests::MakeStackedDabs(FVector(50.0, 50.0, 0.0), 3, 10.0);
		uint64 StrokeMemory[2] = { 0, 0 };
		bool bBegan[2] = { false, false };
		for (int32 Index = 0; Index < 2; ++Index)
		{
			Tests::PaintStackedQuads(Shells, Size, (Index == 0) ? EStackedPaintBackend::GpuAtlas : EStackedPaintBackend::Gpu, [&Brush, &Dabs, &StrokeMemory, &bBegan, Index](UStaticMeshComponent* InComponent)
			{
				FTextureGpuBackend Backend;
				bBegan[Index] = Backend.BeginTarget(FMeshPaintTargetKey(InComponent));
				Backend.ApplyDabs(Dabs, Brush);
				StrokeMemory[Index] = Backend.GetStrokeMemorySize();
				Backend.Cancel();
			});
		}
		TestTrue(TEXT("The GPU backend takes the shells through an atlas and through a sample list"), bBegan[0] && bBegan[1]);
		TestTrue(TEXT("A stroke through an atlas holds stroke textures"), StrokeMemory[0] > 0);
		// Where the backend can't paint through sample lists the shells go to the CPU, as they should. The rule is the one
		// of the backend: Shader Model 6 on D3D12 or Vulkan.
		const ERHIInterfaceType InterfaceType = RHIGetInterfaceType();
		if (GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM6 && (InterfaceType == ERHIInterfaceType::D3D12 || InterfaceType == ERHIInterfaceType::Vulkan))
		{
			TestEqual(TEXT("A stroke on the shells is painted through a sample list: it holds the scratch as well"), (int64)StrokeMemory[1] - (int64)StrokeMemory[0], (int64)Size.X * Size.Y * 4);
		}
		else
		{
			AddInfo(TEXT("The sample list stroke was not checked, this GPU or RHI can't paint through sample lists."));
		}
	}

	struct FCase
	{
		TCHAR const* Name;
		Tests::FStackedPaintQuads const* Quads;
		FMeshPaintBrush Brush;
		TArray<FMeshPaintDab> Dabs;
		/** Whether an atlas misses the paint: the dabs only reach texels through a surface that is not their first. */
		bool bAtlasMissesPaint = false;
		/** The edge of the brush runs along the diagonals of the quads for long enough to meet the gutter rule of the CPU backend. */
		bool bCrossesBrushEdgeAlongDiagonal = false;
	};
	TArray<FCase> Cases;
	{
		// On the second shell only.
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Name = TEXT("Soft brush on the second shell");
		Case.Quads = &Shells;
		Case.Brush = Tests::MakeTestBrush(0.5f);
		Case.Dabs = Tests::MakeStackedDabs(FVector(250.0, 50.0, 0.0), 5, 10.0);
		Case.bAtlasMissesPaint = true;
	}
	{
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Name = TEXT("Hard brush on the second shell");
		Case.Quads = &Shells;
		Case.Brush = Tests::MakeHardBrush(25.0f);
		Case.Dabs = Tests::MakeStackedDabs(FVector(240.0, 60.0, 0.0), 4, 12.0);
		Case.bAtlasMissesPaint = true;
	}
	{
		// Paint and erase in turn: a run of one color per dab, each composed before the next.
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Name = TEXT("Paint and erase in turn on the second shell");
		Case.Quads = &Shells;
		Case.Brush = Tests::MakeTestBrush(0.5f);
		Case.Brush.EraseColor = FLinearColor(0.0f, 0.3f, 1.0f, 1.0f);
		Case.Dabs = Tests::MakeStackedDabs(FVector(250.0, 50.0, 0.0), 6, 12.0);
		for (int32 Index = 0; Index < Case.Dabs.Num(); ++Index)
		{
			Case.Dabs[Index].bErase = (Index % 2) == 1;
		}
		Case.bAtlasMissesPaint = true;
	}
	{
		// Flow below 1 where every dab reaches a texel through the same surface.
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Name = TEXT("Flow 0.25 on the second shell");
		Case.Quads = &Shells;
		Case.Brush = Tests::MakeTestBrush(0.5f);
		Case.Brush.Flow = 0.25f;
		Case.Dabs = Tests::MakeStackedDabs(FVector(250.0, 50.0, 0.0), 8, 5.0);
		Case.bAtlasMissesPaint = true;
	}
	{
		// More dabs than one pass takes, on both shells: several runs.
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Name = TEXT("A long stroke over both shells");
		Case.Quads = &Shells;
		Case.Brush = Tests::MakeTestBrush(0.5f);
		Case.Brush.Radius = 12.0f;
		Case.Dabs = Tests::MakeStackedDabs(FVector(150.0, 40.0, 0.0), 150, 2.0);
		Case.bAtlasMissesPaint = false;
		Case.bCrossesBrushEdgeAlongDiagonal = true;
	}
	{
		// On the mirror image only, up to the mirror line.
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Name = TEXT("Soft brush on the mirror image");
		Case.Quads = &Mirror;
		Case.Brush = Tests::MakeTestBrush(0.5f);
		Case.Dabs = Tests::MakeStackedDabs(FVector(-40.0, 50.0, 0.0), 5, 10.0);
		Case.bAtlasMissesPaint = false;
	}

	for (FCase const& Case : Cases)
	{
		const auto Paint = [&Case](UStaticMeshComponent* InComponent)
		{
			Tests::RunStackedStroke(InComponent, Case.Brush, Case.Dabs);
		};
		const FImage CpuImage = Tests::PaintStackedQuads(*Case.Quads, Size, EStackedPaintBackend::Cpu, Paint);
		const FImage GpuImage = Tests::PaintStackedQuads(*Case.Quads, Size, EStackedPaintBackend::Gpu, Paint);
		const FImage AtlasImage = Tests::PaintStackedQuads(*Case.Quads, Size, EStackedPaintBackend::GpuAtlas, Paint);
		const FImage FallbackImage = Tests::PaintStackedQuads(*Case.Quads, Size, EStackedPaintBackend::GpuWithoutSampleLists, Paint);
		if (!TestTrue(*FString::Printf(TEXT("%s: every backend committed an image"), Case.Name), CpuImage.SizeX == Size.X && GpuImage.SizeX == Size.X && AtlasImage.SizeX == Size.X && FallbackImage.SizeX == Size.X))
		{
			continue;
		}
		TestTrue(*FString::Printf(TEXT("%s: the stroke painted something"), Case.Name), Tests::CountDifferentTexels(CpuImage, StartImage, Tests::ParityTolerance) > 0);
		if (Case.bCrossesBrushEdgeAlongDiagonal)
		{
			// A texel inside one triangle of a quad, next to its diagonal and just out of reach of a dab, takes a little paint
			// from the gutter of the other triangle in the CPU backend. A sample list has no gutter sample on a texel a
			// triangle covers, like an atlas, so those few texels get less paint, never more.
			int32 NumWithMorePaint = 0;
			int32 NumWithLessPaint = 0;
			Tests::CountTexelsWithOtherPaint(CpuImage, GpuImage, StartImage, Tests::ParityTolerance, NumWithMorePaint, NumWithLessPaint);
			TestEqual(*FString::Printf(TEXT("%s: no texel has more paint than in the CPU backend"), Case.Name), NumWithMorePaint, 0);
			TestTrue(*FString::Printf(TEXT("%s: only a few texels along the diagonals have less paint than in the CPU backend (%d)"), Case.Name, NumWithLessPaint), NumWithLessPaint <= 8);
		}
		else
		{
			TestEqual(*FString::Printf(TEXT("%s: every texel matches the CPU backend"), Case.Name), Tests::CountDifferentTexels(CpuImage, GpuImage, Tests::ParityTolerance), 0);
		}
		TestEqual(*FString::Printf(TEXT("%s: without sample lists the stroke is painted as the CPU backend paints it"), Case.Name), Tests::CountDifferentTexels(CpuImage, FallbackImage, Tests::ParityTolerance), 0);
		if (Case.bAtlasMissesPaint)
		{
			// The check of the test itself: through an atlas the paint doesn't arrive.
			TestEqual(*FString::Printf(TEXT("%s: through an atlas the paint doesn't reach the texels"), Case.Name), Tests::CountDifferentTexels(AtlasImage, StartImage, 0), 0);
		}
	}

	// Flow below 1 with the dabs of one run on both shells in turn, at the same place in the texture. The CPU backend takes
	// the larger coverage per dab, a sample list lets each surface run the dabs by itself and takes the larger result. That
	// is never more paint, and it is the same at flow 1.
	{
		TArray<FMeshPaintDab> Dabs;
		for (int32 Index = 0; Index < 8; ++Index)
		{
			FMeshPaintDab& Dab = Dabs.AddDefaulted_GetRef();
			Dab.Location = FVector(((Index % 2) == 0) ? 50.0 : 250.0, 50.0, 0.0);
			Dab.Normal = FVector::UpVector;
		}
		for (const float Flow : { 1.0f, 0.5f })
		{
			FMeshPaintBrush Brush = Tests::MakeTestBrush(0.5f);
			Brush.Flow = Flow;
			const auto Paint = [&Brush, &Dabs](UStaticMeshComponent* InComponent)
			{
				Tests::RunStackedStroke(InComponent, Brush, Dabs);
			};
			const FImage CpuImage = Tests::PaintStackedQuads(Shells, Size, EStackedPaintBackend::Cpu, Paint);
			const FImage GpuImage = Tests::PaintStackedQuads(Shells, Size, EStackedPaintBackend::Gpu, Paint);
			if (!TestTrue(*FString::Printf(TEXT("Both shells in turn at flow %.1f: both backends committed an image"), Flow), CpuImage.SizeX == Size.X && GpuImage.SizeX == Size.X))
			{
				continue;
			}
			const int64 CpuPaint = Tests::SumDistanceFromStart(CpuImage, StartImage);
			const int64 GpuPaint = Tests::SumDistanceFromStart(GpuImage, StartImage);
			TestTrue(*FString::Printf(TEXT("Both shells in turn at flow %.1f: the stroke painted something"), Flow), GpuPaint > 0);
			if (Flow == 1.0f)
			{
				TestEqual(TEXT("Both shells in turn at flow 1: every texel matches the CPU backend"), Tests::CountDifferentTexels(CpuImage, GpuImage, Tests::ParityTolerance), 0);
			}
			else
			{
				const int64 Slack = (int64)Size.X * Size.Y * 3 * Tests::ParityTolerance;
				TestTrue(*FString::Printf(TEXT("Both shells in turn at flow %.1f: the GPU never paints more than the CPU backend (%lld against %lld)"), Flow, GpuPaint, CpuPaint), GpuPaint <= CpuPaint + Slack);
				// Each shell takes half of the dabs. A surface alone would bring at least what four dabs at this flow give.
				TestTrue(*FString::Printf(TEXT("Both shells in turn at flow %.1f: the GPU paints most of what the CPU backend does (%lld against %lld)"), Flow, GpuPaint, CpuPaint), GpuPaint * 2 >= CpuPaint);
			}
		}
	}

	// A fill reaches every texel either way.
	{
		const FMeshPaintBrush Brush = Tests::MakeTestBrush(0.5f);
		const auto Fill = [&Brush](UStaticMeshComponent* InComponent)
		{
			UMeshComponent* Components[] = { InComponent };
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, Brush, INVTEXT("Mesh paint test fill"));
			Stroke.Fill();
			Stroke.End();
		};
		const FImage CpuImage = Tests::PaintStackedQuads(Shells, Size, EStackedPaintBackend::Cpu, Fill);
		const FImage GpuImage = Tests::PaintStackedQuads(Shells, Size, EStackedPaintBackend::Gpu, Fill);
		if (TestTrue(TEXT("Fill: both backends committed an image"), CpuImage.SizeX == Size.X && GpuImage.SizeX == Size.X))
		{
			TestTrue(TEXT("Fill: the fill painted something"), Tests::CountDifferentTexels(CpuImage, StartImage, Tests::ParityTolerance) > 0);
			TestEqual(TEXT("Fill: every texel matches the CPU backend"), Tests::CountDifferentTexels(CpuImage, GpuImage, Tests::ParityTolerance), 0);
		}
	}

	// Two strokes one after the other, the first cancelled half way: the scratch of the first must not leak into the second.
	{
		const FMeshPaintBrush Brush = Tests::MakeTestBrush(0.5f);
		const TArray<FMeshPaintDab> FirstDabs = Tests::MakeStackedDabs(FVector(230.0, 30.0, 0.0), 4, 10.0);
		const TArray<FMeshPaintDab> SecondDabs = Tests::MakeStackedDabs(FVector(260.0, 70.0, 0.0), 4, 10.0);
		const auto Paint = [&Brush, &FirstDabs, &SecondDabs](UStaticMeshComponent* InComponent)
		{
			{
				UMeshComponent* Components[] = { InComponent };
				FMeshPaintStroke Cancelled(Components, EMeshPaintStrokeTarget::MeshPaintTexture, Brush, INVTEXT("Mesh paint test stroke"));
				Cancelled.ApplyDabs(FirstDabs);
				Cancelled.Cancel();
			}
			Tests::RunStackedStroke(InComponent, Brush, SecondDabs);
			Tests::RunStackedStroke(InComponent, Brush, FirstDabs);
		};
		const FImage CpuImage = Tests::PaintStackedQuads(Shells, Size, EStackedPaintBackend::Cpu, Paint);
		const FImage GpuImage = Tests::PaintStackedQuads(Shells, Size, EStackedPaintBackend::Gpu, Paint);
		if (TestTrue(TEXT("Cancel then two strokes: both backends committed an image"), CpuImage.SizeX == Size.X && GpuImage.SizeX == Size.X))
		{
			TestEqual(TEXT("Cancel then two strokes: every texel matches the CPU backend"), Tests::CountDifferentTexels(CpuImage, GpuImage, Tests::ParityTolerance), 0);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintSampleListPaintOneSurfaceTest, "Editor.MeshPainting.Gpu.SampleListPaint.OneSurface", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintSampleListPaintOneSurfaceTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	IConsoleVariable* PositionSource = IConsoleManager::Get().FindConsoleVariable(TEXT("MeshPaint.Gpu.PositionSource"));
	if (!TestNotNull(TEXT("MeshPaint.Gpu.PositionSource exists"), PositionSource))
	{
		return false;
	}
	const int32 PositionSourceBefore = PositionSource->GetInt();
	ON_SCOPE_EXIT
	{
		PositionSource->Set(PositionSourceBefore);
		UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	};
	Tests::FScopedBackendChoice BackendChoice;
	BackendChoice.UseGpu(true);

	// A mesh with one surface per texel paints the same through a sample list as through its atlas: islands with gutters
	// between them, a soft stroke with paint and erase, and a fill.
	const FIntPoint Size(256, 256);
	Tests::FTestGeometryStorage Storage;
	const FUVAtlasGeometry Geometry = Tests::MakeFragmentedGeometry(Size, 24.0f, 6.0f, Storage);
	FMeshPaintBrush Brush = Tests::MakeTestBrush(0.5f);
	Brush.Radius = 1.6f * Tests::GFragmentedQuadSize;
	Brush.EraseColor = FLinearColor(0.0f, 0.3f, 1.0f, 1.0f);
	TArray<FMeshPaintDab> Dabs;
	for (int32 Index = 0; Index < 9; ++Index)
	{
		FMeshPaintDab& Dab = Dabs.AddDefaulted_GetRef();
		Dab.Location = FVector(1.0 + 0.7 * (double)Index, 2.0 + 0.4 * (double)Index, 0.0) * Tests::GFragmentedQuadSize;
		Dab.Normal = FVector::UpVector;
		Dab.bErase = (Index % 3) == 2;
	}

	for (const bool bFill : { false, true })
	{
		FImage Images[2];
		for (int32 Index = 0; Index < 2; ++Index)
		{
			PositionSource->Set((Index == 0) ? 1 : 2);
			UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
			UStaticMesh* Mesh = Tests::MakeTestStaticMesh(Geometry);
			UTexture2D* Texture = Tests::MakeTestTextureOfFormat(Size, TSF_BGRA8, FLinearColor(0.25f, 0.25f, 0.25f, 1.0f), false);
			Tests::FTestPaintScene Scene(Mesh, Texture);
			if (!TestTrue(TEXT("The scene could be set up"), Mesh != nullptr && Texture != nullptr && Scene.IsValid()))
			{
				return false;
			}
			UMeshComponent* Components[] = { Scene.Component };
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, Brush, INVTEXT("Mesh paint test stroke"));
			if (bFill)
			{
				Stroke.Fill();
			}
			else
			{
				Stroke.ApplyDabs(Dabs);
			}
			Stroke.End();
			Images[Index] = Tests::GetSourceImage(Texture);
		}
		TCHAR const* What = bFill ? TEXT("Fill") : TEXT("Stroke");
		if (!TestTrue(*FString::Printf(TEXT("%s: both committed an image"), What), Images[0].SizeX == Size.X && Images[1].SizeX == Size.X))
		{
			continue;
		}
		const UTexture2D* StartTexture = Tests::MakeTestTextureOfFormat(Size, TSF_BGRA8, FLinearColor(0.25f, 0.25f, 0.25f, 1.0f), false);
		const FImage StartImage = Tests::GetSourceImage(const_cast<UTexture2D*>(StartTexture));
		TestTrue(*FString::Printf(TEXT("%s: the atlas path painted something"), What), Tests::CountDifferentTexels(Images[0], StartImage, Tests::ParityTolerance) > 0);
		// One step for the layer color, which a list blends in once per run where the atlas blends it in per dab.
		TestEqual(*FString::Printf(TEXT("%s: a sample list paints what the atlas paints"), What), Tests::CountDifferentTexels(Images[0], Images[1], 1), 0);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

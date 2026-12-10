// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "HAL/PlatformTime.h"
#include "HeadMeshFromRenderData.h"
#include "HeadMeshFromSkeletalMesh.h"
#include "Math/Float16.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkinnedAssetCompiler.h"
#include "TextureModel.h"
#include "TextureSynthesisTestUtils.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::TextureSynthesis::Tests::RenderDataParity
{
	struct FParityCase
	{
		const TCHAR* Label;
		const TCHAR* MountPoint;
		const TCHAR* Package;
		const TCHAR* ObjectPath;
		/** nullptr: NAME_None, the default head slot of both functions. */
		const TCHAR* SlotName;
		EHeadLayout ExpectedLayout;
		/** Also rebuild a transient copy at the other UV precision, to show the effect of that build setting. */
		bool bOtherPrecisionRebuild;
	};

	// No FNv2 face mesh is in the Fort or TS content. The MetaHuman face archetype stands in for it: its head is detected
	// as FNv2 (DESIGN.md section 9.2) and its head slot is head_shader_shader.
	static const FParityCase Cases[] =
	{
		{ TEXT("FNv1 Fort archetype"), TestFaceMeshMountPoint, TestFaceMeshPackage, TestFaceMeshPath, nullptr, EHeadLayout::FNv1, true },
		{ TEXT("FNv2 MetaHuman face archetype"), TEXT("/MetaHumanCharacter/"), TEXT("/MetaHumanCharacter/Face/SKM_Face"),
			TEXT("/MetaHumanCharacter/Face/SKM_Face.SKM_Face"), TEXT("head_shader_shader"), EHeadLayout::FNv2, false },
	};

	/** The four test characters of DESIGN.md section 19, as in the baseline test. */
	static const int32 HFIndices[] = { 94, 15, 62, 19 };

	struct FMeshDiff
	{
		int32 NumCornersEditor = 0;
		int32 NumCornersRenderData = 0;
		/** Corners whose positions or UVs are not equal; a NaN on either side counts as unequal. */
		int32 NumPositionsDiffering = 0;
		int32 NumUVsDiffering = 0;
		/** For the log only; a NaN difference is kept. */
		double MaxUVDiff = 0.0;
		/** UVs (both components) of the render data that equal the editor UV rounded to a 16-bit float. */
		int32 NumUVsHalfRounded = 0;

		bool IsIdentical() const
		{
			return NumCornersEditor == NumCornersRenderData && NumPositionsDiffering == 0 && NumUVsDiffering == 0;
		}
	};

	static FMeshDiff CompareMeshes(const FHeadMesh& Editor, const FHeadMesh& RenderData)
	{
		FMeshDiff Diff;
		Diff.NumCornersEditor = Editor.Positions.Num();
		Diff.NumCornersRenderData = RenderData.Positions.Num();
		const int32 Num = FMath::Min(Diff.NumCornersEditor, Diff.NumCornersRenderData);
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const FVector3f& A = Editor.Positions[Index];
			const FVector3f& B = RenderData.Positions[Index];
			Diff.NumPositionsDiffering += (A.X == B.X && A.Y == B.Y && A.Z == B.Z) ? 0 : 1;

			const FVector2f& UVA = Editor.UVs[Index];
			const FVector2f& UVB = RenderData.UVs[Index];
			Diff.NumUVsDiffering += (UVA.X == UVB.X && UVA.Y == UVB.Y) ? 0 : 1;
			for (const double UVDiff : { FMath::Abs(static_cast<double>(UVA.X) - UVB.X), FMath::Abs(static_cast<double>(UVA.Y) - UVB.Y) })
			{
				if (FMath::IsNaN(UVDiff) || UVDiff > Diff.MaxUVDiff)
				{
					Diff.MaxUVDiff = UVDiff;
				}
			}
			const float HalfX = FFloat16(UVA.X).GetFloat();
			const float HalfY = FFloat16(UVA.Y).GetFloat();
			Diff.NumUVsHalfRounded += (HalfX == UVB.X && HalfY == UVB.Y) ? 1 : 0;
		}
		return Diff;
	}

	struct FImageDiff
	{
		int64 NumBytesDiffering = 0;
		int64 NumPixelsDiffering = 0;
		int32 MaxDelta = 0;
	};

	static void AccumulateImageDiff(TConstArrayView<FColor> A, TConstArrayView<FColor> B, FImageDiff& InOutDiff)
	{
		check(A.Num() == B.Num());
		for (int32 Index = 0; Index < A.Num(); ++Index)
		{
			const uint8 ChannelsA[4] = { A[Index].R, A[Index].G, A[Index].B, A[Index].A };
			const uint8 ChannelsB[4] = { B[Index].R, B[Index].G, B[Index].B, B[Index].A };
			bool bPixelDiffers = false;
			for (int32 Channel = 0; Channel < 4; ++Channel)
			{
				const int32 Delta = FMath::Abs(static_cast<int32>(ChannelsA[Channel]) - static_cast<int32>(ChannelsB[Channel]));
				if (Delta != 0)
				{
					++InOutDiff.NumBytesDiffering;
					InOutDiff.MaxDelta = FMath::Max(InOutDiff.MaxDelta, Delta);
					bPixelDiffers = true;
				}
			}
			InOutDiff.NumPixelsDiffering += bPixelDiffers ? 1 : 0;
		}
	}

	/** Sets the head on a model of its own (the loaded model is shared) and synthesizes the HF indices. */
	static bool Synthesize(FAutomationTestBase& Test, const FString& What, const FHeadMesh& Head, EHeadLayout& OutLayout,
		TArray<TArray<FColor>>& OutImages)
	{
		FString Error;
		FTextureModel Model;
		if (!TestTrueWithError(Test, What + TEXT(": model loads"), Model.Load(FString(), Error, ETextureModelSharing::Shared), Error))
		{
			return false;
		}
		const bool bSet = Model.SetHeadMesh(Head.GetView(), EHeadLayout::Auto, Error);
		OutLayout = Model.GetHeadLayoutReport().Layout;
		if (!TestTrueWithError(Test, What + TEXT(": SetHeadMesh"), bSet, Error))
		{
			return false;
		}
		FColor SkinColor(ForceInit);
		FColor LipColor(ForceInit);
		if (!TestTrueWithError(Test, What + TEXT(": skin picker color"), Model.GetPickerColor(EColorPicker::SkinTone, 18, 0.42, 0.61, SkinColor, Error), Error)
			|| !TestTrueWithError(Test, What + TEXT(": lip picker color"), Model.GetPickerColor(EColorPicker::LipColor, 18, 0.50, 0.50, LipColor, Error), Error))
		{
			return false;
		}
		const FIntPoint Size = Model.GetTextureSize();
		for (const int32 HFIndex : HFIndices)
		{
			FSynthesizeParams Params;
			Params.SkinColor = SkinColor;
			Params.LipColor = LipColor;
			Params.HFIndex = HFIndex;
			Params.Resolution = Size;
			TArray<FColor>& Pixels = OutImages.AddDefaulted_GetRef();
			Pixels.SetNumUninitialized(Size.X * Size.Y);
			if (!TestTrueWithError(Test, FString::Printf(TEXT("%s: GetTexture %d"), *What, HFIndex), Model.GetTexture(Pixels, Params, Error), Error))
			{
				return false;
			}
		}
		return true;
	}

	static FImageDiff CompareImages(const TArray<TArray<FColor>>& A, const TArray<TArray<FColor>>& B)
	{
		FImageDiff Diff;
		for (int32 Index = 0; Index < FMath::Min(A.Num(), B.Num()); ++Index)
		{
			AccumulateImageDiff(A[Index], B[Index], Diff);
		}
		return Diff;
	}

	static FString DescribeMeshDiff(const FMeshDiff& Diff)
	{
		return FString::Printf(TEXT("corners editor %d, render data %d; positions differing %d; UVs differing %d (max abs diff %.9g); UVs equal to the editor UV rounded to 16 bits %d"),
			Diff.NumCornersEditor, Diff.NumCornersRenderData, Diff.NumPositionsDiffering, Diff.NumUVsDiffering, Diff.MaxUVDiff, Diff.NumUVsHalfRounded);
	}

	static FString DescribeImageDiff(const FImageDiff& Diff, int64 NumBytes)
	{
		return FString::Printf(TEXT("%lld of %lld bytes differ (%lld pixels), max delta %d"), Diff.NumBytesDiffering, NumBytes, Diff.NumPixelsDiffering, Diff.MaxDelta);
	}

	static int64 CountBytes(const TArray<TArray<FColor>>& Images)
	{
		int64 Num = 0;
		for (const TArray<FColor>& Image : Images)
		{
			Num += static_cast<int64>(Image.Num()) * 4;
		}
		return Num;
	}

	/**
	 * A transient copy of the mesh with LOD 0 rebuilt at the other UV precision, through the editor's mesh build, as a
	 * re-save of the asset with that setting would do. Shows what the render data path gives for an asset with the
	 * other setting.
	 */
	static USkeletalMesh* MakeCopyWithUVPrecision(const USkeletalMesh* Mesh, bool bFullPrecisionUVs)
	{
		USkeletalMesh* Copy = DuplicateObject<USkeletalMesh>(Mesh, GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), USkeletalMesh::StaticClass(),
			FName(TEXT("TS_RenderDataParity_UVPrecision"))));
		if (!Copy)
		{
			return nullptr;
		}
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ Copy });
		FSkeletalMeshLODInfo* LODInfo = Copy->GetLODInfo(0);
		if (!LODInfo)
		{
			return nullptr;
		}
		LODInfo->BuildSettings.bUseFullPrecisionUVs = bFullPrecisionUVs;
		Copy->Build();
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ Copy });
		return Copy;
	}

	/** A head mesh that a refused call must leave as it is. */
	static FHeadMesh MakeSentinelHead()
	{
		FHeadMesh Head;
		Head.Positions.Add(FVector3f(1.0f, 2.0f, 3.0f));
		Head.UVs.Add(FVector2f(0.25f, 0.75f));
		return Head;
	}

	/** MakeHeadMeshFromRenderData refuses the call with ExpectedError and leaves both outputs unchanged. */
	static void TestRefusal(FAutomationTestBase& Test, const FString& What, const USkeletalMesh* Mesh, FName Slot, int32 LODIndex, const FString& ExpectedError)
	{
		const FHeadMesh Sentinel = MakeSentinelHead();
		FHeadMesh Head = Sentinel;
		bool bFullPrecisionUVs = false;
		FString Error;
		const bool bMade = MakeHeadMeshFromRenderData(Mesh, Slot, LODIndex, Head, bFullPrecisionUVs, Error);
		Test.TestFalse(What + TEXT(": refused"), bMade);
		Test.TestEqual(What + TEXT(": error"), Error, ExpectedError);
		Test.TestTrue(What + TEXT(": the head mesh is unchanged"), Head.Positions == Sentinel.Positions && Head.UVs == Sentinel.UVs);
		Test.TestFalse(What + TEXT(": the UV precision is unchanged"), bFullPrecisionUVs);
	}
}

/**
 * MakeHeadMeshFromRenderData (TextureSynthesis, runtime) against MakeHeadMeshFromSkeletalMesh (TextureSynthesisEditor, imported
 * model) on the FNv1 Fort archetype and the MetaHuman face archetype (FNv2 layout): the refusals with their exact errors,
 * corner counts, the detected layout, position and UV differences, and the synthesized textures of the four baseline
 * characters. The render data stores UVs as 16-bit floats unless the LOD is built with full precision UVs, so the UVs
 * and the texture may differ by that rounding; positions and corners must match exactly. For the FNv1 head a transient
 * copy is rebuilt at the other UV precision and compared the same way, and its texture with the original's. Only the
 * textures need a real RHI (skipped under -nullrhi).
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisHeadMeshRenderDataParityTest,
	"TextureSynthesis.HeadMesh.RenderDataParity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisHeadMeshRenderDataParityTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::RenderDataParity;

	const bool bCanRender = FApp::CanEverRender();
	if (!bCanRender)
	{
		AddInfo(TEXT("No RHI: the texture comparison is skipped, the meshes are still compared."));
	}

	TestRefusal(*this, TEXT("No mesh"), nullptr, NAME_None, 0, TEXT("No face mesh was given."));
	{
		const FHeadMesh Sentinel = MakeSentinelHead();
		FHeadMesh Head = Sentinel;
		FString Error;
		const bool bMade = MakeHeadMeshFromRenderData(nullptr, NAME_None, Head, Error);
		TestFalse(TEXT("No mesh, LOD 0 form: refused"), bMade);
		TestEqual(TEXT("No mesh, LOD 0 form: error"), Error, FString(TEXT("No face mesh was given.")));
		TestTrue(TEXT("No mesh, LOD 0 form: the head mesh is unchanged"), Head.Positions == Sentinel.Positions && Head.UVs == Sentinel.UVs);
	}
	{
		const USkeletalMesh* NoRenderData = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
		TestRefusal(*this, TEXT("A mesh without render data"), NoRenderData, NAME_None, 0,
			FString::Printf(TEXT("%s has no render data for LOD 0."), *NoRenderData->GetPathName()));
	}

	for (const FParityCase& Case : Cases)
	{
		if (!FPackageName::MountPointExists(Case.MountPoint) || !FPackageName::DoesPackageExist(Case.Package))
		{
			AddInfo(FString::Printf(TEXT("%s: %s is not available; skipping it."), Case.Label, Case.Package));
			continue;
		}
		const USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, Case.ObjectPath);
		if (!TestNotNull(FString::Printf(TEXT("%s loads"), Case.Label), Mesh))
		{
			continue;
		}
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ const_cast<USkeletalMesh*>(Mesh) });
		const FName Slot = Case.SlotName ? FName(Case.SlotName) : NAME_None;

		constexpr int32 MissingLOD = 99;
		TestRefusal(*this, FString::Printf(TEXT("%s, LOD %d"), Case.Label, MissingLOD), Mesh, Slot, MissingLOD,
			FString::Printf(TEXT("%s has no render data for LOD %d."), *Mesh->GetPathName(), MissingLOD));
		TestRefusal(*this, FString::Printf(TEXT("%s, a slot that does not exist"), Case.Label), Mesh, FName(TEXT("TS_NoSuchSlot")), 0,
			FString::Printf(TEXT("%s has no material slot named TS_NoSuchSlot."), *Mesh->GetPathName()));

		FHeadMesh EditorHead;
		FHeadMesh RenderHead;
		bool bFullPrecisionUVs = false;
		FString Error;
		const bool bEditorMade = MakeHeadMeshFromSkeletalMesh(Mesh, Slot, EditorHead, Error);
		if (!TestTrueWithError(*this, FString::Printf(TEXT("%s: head mesh from the imported model"), Case.Label), bEditorMade, Error))
		{
			continue;
		}
		const bool bRenderMade = MakeHeadMeshFromRenderData(Mesh, Slot, 0, RenderHead, bFullPrecisionUVs, Error);
		if (!TestTrueWithError(*this, FString::Printf(TEXT("%s: head mesh from the render data"), Case.Label), bRenderMade, Error))
		{
			continue;
		}

		const FSkeletalMeshLODRenderData& LODData = Mesh->GetResourceForRendering()->LODRenderData[0];
		const FSkeletalMeshLODInfo* LODInfo = Mesh->GetLODInfo(0);
		AddInfo(FString::Printf(TEXT("%s: LOD 0 render data: %u vertices, %d indices (%d-bit), full precision UVs %s, Allow CPU Access %s"), Case.Label,
			LODData.GetNumVertices(), LODData.MultiSizeIndexContainer.GetIndexBuffer()->Num(), LODData.MultiSizeIndexContainer.GetDataTypeSize() * 8,
			bFullPrecisionUVs ? TEXT("yes") : TEXT("no"), LODInfo && LODInfo->bAllowCPUAccess ? TEXT("yes") : TEXT("no")));
		TestEqual(FString::Printf(TEXT("%s: the reported UV precision is the render data's"), Case.Label), bFullPrecisionUVs,
			LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetUseFullPrecisionUVs());

		const FMeshDiff MeshDiff = CompareMeshes(EditorHead, RenderHead);
		AddInfo(FString::Printf(TEXT("%s: %s"), Case.Label, *DescribeMeshDiff(MeshDiff)));
		TestEqual(FString::Printf(TEXT("%s: corner count"), Case.Label), MeshDiff.NumCornersRenderData, MeshDiff.NumCornersEditor);
		TestEqual(FString::Printf(TEXT("%s: UVs per corner"), Case.Label), RenderHead.UVs.Num(), RenderHead.Positions.Num());
		TestEqual(FString::Printf(TEXT("%s: positions differing"), Case.Label), MeshDiff.NumPositionsDiffering, 0);
		if (bFullPrecisionUVs)
		{
			TestEqual(FString::Printf(TEXT("%s: UVs differing with full precision UVs"), Case.Label), MeshDiff.NumUVsDiffering, 0);
		}
		else
		{
			// The only allowed UV difference is the rounding of the 16-bit UV channel of the render data.
			TestEqual(FString::Printf(TEXT("%s: every render data UV is the editor UV rounded to 16 bits"), Case.Label), MeshDiff.NumUVsHalfRounded,
				MeshDiff.NumCornersEditor);
		}

		// The copy at the other UV precision needs no RHI; only its textures do.
		USkeletalMesh* Copy = nullptr;
		FString CopyLabel;
		FHeadMesh CopyRenderHead;
		FHeadMesh CopyEditorHead;
		FMeshDiff CopyDiff;
		FMeshDiff CopyVsOriginal;
		bool bCopyHeads = false;
		if (Case.bOtherPrecisionRebuild)
		{
			const bool bCopyFullPrecision = !bFullPrecisionUVs;
			CopyLabel = FString::Printf(TEXT("%s, copy with %s UVs"), Case.Label, bCopyFullPrecision ? TEXT("full precision") : TEXT("16-bit"));
			const double RebuildStart = FPlatformTime::Seconds();
			Copy = MakeCopyWithUVPrecision(Mesh, bCopyFullPrecision);
			if (TestNotNull(CopyLabel, Copy))
			{
				bool bCopyRenderFullPrecision = !bCopyFullPrecision;
				const bool bCopyRender = MakeHeadMeshFromRenderData(Copy, Slot, 0, CopyRenderHead, bCopyRenderFullPrecision, Error);
				TestTrueWithError(*this, CopyLabel + TEXT(": head mesh from the render data"), bCopyRender, Error);
				const bool bCopyEditor = MakeHeadMeshFromSkeletalMesh(Copy, Slot, CopyEditorHead, Error);
				TestTrueWithError(*this, CopyLabel + TEXT(": head mesh from the imported model"), bCopyEditor, Error);
				AddInfo(FString::Printf(TEXT("%s: rebuilt in %.1f s, render data full precision UVs %s"), *CopyLabel, FPlatformTime::Seconds() - RebuildStart,
					bCopyRenderFullPrecision ? TEXT("yes") : TEXT("no")));
				TestEqual(CopyLabel + TEXT(": the rebuild applied the UV precision"), bCopyRenderFullPrecision, bCopyFullPrecision);

				// The LOD 0 form warns about 16-bit UVs, once per mesh however often it reads it.
				if (!bCopyRenderFullPrecision)
				{
					AddExpectedMessage(TEXT("stores its UVs as 16-bit floats"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
				}
				for (int32 Read = 0; Read < 2; ++Read)
				{
					FHeadMesh ShortFormHead;
					const bool bShortForm = MakeHeadMeshFromRenderData(Copy, Slot, ShortFormHead, Error);
					TestTrueWithError(*this, FString::Printf(TEXT("%s: LOD 0 form, read %d"), *CopyLabel, Read + 1), bShortForm, Error);
					TestTrue(FString::Printf(TEXT("%s: LOD 0 form, read %d, gives the same head"), *CopyLabel, Read + 1), CompareMeshes(CopyRenderHead, ShortFormHead).IsIdentical());
				}

				if (bCopyRender && bCopyEditor)
				{
					bCopyHeads = true;
					CopyDiff = CompareMeshes(CopyEditorHead, CopyRenderHead);
					const FMeshDiff CopyEditorVsOriginal = CompareMeshes(EditorHead, CopyEditorHead);
					CopyVsOriginal = CompareMeshes(EditorHead, CopyRenderHead);
					AddInfo(FString::Printf(TEXT("%s: render data vs its imported model: %s"), *CopyLabel, *DescribeMeshDiff(CopyDiff)));
					AddInfo(FString::Printf(TEXT("%s: its imported model vs the original imported model: %s"), *CopyLabel, *DescribeMeshDiff(CopyEditorVsOriginal)));
					AddInfo(FString::Printf(TEXT("%s: render data vs the original imported model: %s"), *CopyLabel, *DescribeMeshDiff(CopyVsOriginal)));
					TestEqual(CopyLabel + TEXT(": corner count"), CopyDiff.NumCornersRenderData, CopyDiff.NumCornersEditor);
					TestEqual(CopyLabel + TEXT(": positions differing"), CopyDiff.NumPositionsDiffering, 0);
					if (bCopyRenderFullPrecision)
					{
						TestEqual(CopyLabel + TEXT(": UVs differing"), CopyDiff.NumUVsDiffering, 0);
					}
					else
					{
						TestEqual(CopyLabel + TEXT(": every render data UV is the editor UV rounded to 16 bits"), CopyDiff.NumUVsHalfRounded, CopyDiff.NumCornersEditor);
					}
				}
			}
		}

		if (bCanRender)
		{
			EHeadLayout EditorLayout = EHeadLayout::Auto;
			EHeadLayout RenderLayout = EHeadLayout::Auto;
			TArray<TArray<FColor>> EditorImages;
			TArray<TArray<FColor>> RenderImages;
			const bool bEditorOk = Synthesize(*this, FString::Printf(TEXT("%s, imported model"), Case.Label), EditorHead, EditorLayout, EditorImages);
			const bool bRenderOk = Synthesize(*this, FString::Printf(TEXT("%s, render data"), Case.Label), RenderHead, RenderLayout, RenderImages);
			AddInfo(FString::Printf(TEXT("%s: layout imported model %s, render data %s"), Case.Label, LexToString(EditorLayout), LexToString(RenderLayout)));
			TestTrue(FString::Printf(TEXT("%s: layout of the imported model head"), Case.Label), EditorLayout == Case.ExpectedLayout);
			TestTrue(FString::Printf(TEXT("%s: both heads detect the same layout"), Case.Label), RenderLayout == EditorLayout);
			if (bEditorOk && bRenderOk)
			{
				const FImageDiff ImageDiff = CompareImages(EditorImages, RenderImages);
				AddInfo(FString::Printf(TEXT("%s: textures (%d characters): %s"), Case.Label, static_cast<int32>(UE_ARRAY_COUNT(HFIndices)),
					*DescribeImageDiff(ImageDiff, CountBytes(EditorImages))));
				if (MeshDiff.IsIdentical())
				{
					TestEqual(FString::Printf(TEXT("%s: identical heads give identical textures"), Case.Label), ImageDiff.NumBytesDiffering, int64(0));
				}

				if (bCopyHeads)
				{
					EHeadLayout CopyLayout = EHeadLayout::Auto;
					TArray<TArray<FColor>> CopyImages;
					if (Synthesize(*this, CopyLabel + TEXT(", render data"), CopyRenderHead, CopyLayout, CopyImages))
					{
						const FImageDiff CopyImageDiff = CompareImages(EditorImages, CopyImages);
						AddInfo(FString::Printf(TEXT("%s: layout %s; textures of its render data head vs the original imported model: %s"), *CopyLabel,
							LexToString(CopyLayout), *DescribeImageDiff(CopyImageDiff, CountBytes(EditorImages))));
						TestTrue(CopyLabel + TEXT(": layout"), CopyLayout == EditorLayout);
						if (CopyVsOriginal.IsIdentical())
						{
							TestEqual(CopyLabel + TEXT(": identical heads give identical textures"), CopyImageDiff.NumBytesDiffering, int64(0));
						}
					}

					// The rebuild also rebuilds the copy's imported model from the mesh description, which need not be the original
					// imported model. The copy's own imported model isolates the effect of the UV precision of its render data.
					EHeadLayout CopyEditorLayout = EHeadLayout::Auto;
					TArray<TArray<FColor>> CopyEditorImages;
					if (!CopyImages.IsEmpty() && Synthesize(*this, CopyLabel + TEXT(", imported model"), CopyEditorHead, CopyEditorLayout, CopyEditorImages))
					{
						const FImageDiff OwnDiff = CompareImages(CopyEditorImages, CopyImages);
						AddInfo(FString::Printf(TEXT("%s: layout of its imported model %s; textures of its render data head vs its imported model head: %s"), *CopyLabel,
							LexToString(CopyEditorLayout), *DescribeImageDiff(OwnDiff, CountBytes(CopyEditorImages))));
						TestTrue(CopyLabel + TEXT(": both heads of the copy detect the same layout"), CopyEditorLayout == CopyLayout);
						if (CopyDiff.IsIdentical())
						{
							TestEqual(CopyLabel + TEXT(": identical heads of the copy give identical textures"), OwnDiff.NumBytesDiffering, int64(0));
						}
					}
				}
			}
		}
		if (Copy)
		{
			Copy->MarkAsGarbage();
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

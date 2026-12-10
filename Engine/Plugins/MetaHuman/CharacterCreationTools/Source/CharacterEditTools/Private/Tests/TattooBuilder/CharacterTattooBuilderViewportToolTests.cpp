// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderTestUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/AutomationTest.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderToolTestHooks.h"
#include "Tools/TattooBuilder/Compositor/ICharacterTattooBuilderCompositor.h"
#include "Tools/TattooBuilder/Picking/ICharacterTattooBuilderPicker.h"
#include "UObject/ScriptInterface.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

/**
 * Tool viewport model: Tool.TraceSkin, Tool.AnchorFromHit, Tool.KeyboardTransforms, Tool.StampPreview, and fixes of the tool .cpp
 * (artwork aspect, BeginDestroy, SetBody, InteractiveResolution).
 */

namespace UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests
{
	constexpr EAutomationTestFlags ViewportTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
	const FName ViewportBodyId = TEXT("m_med");
	const FName ViewportToolName = TEXT("TattooBuilder");
	const FVector ViewportCentre(1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0);

	/**
	 * Face (Native): a 4 x 4 grid of 5 cm cells at z = 0, x -10..10. Body m_med (Transfer): the same grid at x -30..-10 with a transfer of the
	 * whole UV0 square to .4 p + (.5, .1). Seam { Body, Face }.
	 */
	struct FViewportFixture
	{
		TStrongObjectPtr<UTexture2D> Art;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Face;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Body;
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config;
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool;

		explicit FViewportFixture(bool bInInitialize = true)
		{
			Art.Reset(MakeSolidTexture(FColor::Red, 8));
			Face.Reset(MakeGridSurfaceData(4, 4, 5.f, true, TEXT("vt-face")));
			Body.Reset(MakeGridSurfaceData(4, 4, 5.f, true, TEXT("vt-body")));
			for (FVector3f& Position : Body->Positions)
			{
				Position.X -= 20.f;
			}
			FinalizeTestGeometry(Body.Get());
			Body->TransferTargetUVs.Reset();
			AppendQuad(Body->TransferTargetUVs, 0.f, 0.f, 1.f, 1.f);
			Body->TransferSourceUVs.Reset();
			for (const FVector2f& UV : Body->TransferTargetUVs)
			{
				Body->TransferSourceUVs.Add(UV * 0.4f + FVector2f(0.5f, 0.1f));
			}
			Body->AuthoringTriangleUVs = Body->TransferSourceUVs;
			Body->MappingRevision = Body->LayoutRevision = TEXT("vt-body-mapping");
			Config.Reset(MakeTestConfigWithBodies({ { ViewportBodyId, Body.Get() } }, Art.Get(), Face.Get()));
			for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
			{
				ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
			}
			Config->Quality.CompositorBackend = ECharacterTattooBuilderBackend::CPU;
			// These tests assert the CPU projection's patch-precision semantics (SurfaceTriangles layer lookup, cached previews); the
			// config default is GPU now.
			Config->Quality.StampProjection = TEXT("CPU");
			if (bInInitialize)
			{
				Initialize();
			}
		}

		void Initialize()
		{
			Tool.Reset(NewObject<UCharacterEditTattooBuilderTool>());
			FCharacterTattooBuilderToolInitParams Params;
			Params.Config = Config.Get();
			Params.BodyId = ViewportBodyId;
			Params.ToolName = ViewportToolName;
			Tool->Initialize(Params);
		}

		~FViewportFixture()
		{
			if (Tool)
			{
				Tool->Shutdown();
			}
		}

		FGuid AddStamp(FName InSurface, int32 InTriangle, const FVector& InBarycentric, const FVector2D& InSizeCm, FText& OutError) const
		{
			FCharacterTattooBuilderSurfaceAnchor Anchor;
			if (!Tool->MakeAnchorFromSurfacePoint(InSurface, InTriangle, InBarycentric, Anchor, OutError))
			{
				return FGuid();
			}
			return Tool->AddStamp(Art.Get(), Anchor, InSizeCm, 0.f, 0.f, OutError);
		}
	};

	FCharacterTattooBuilderSurfaceHit MakeViewportHit(FName InSurface, int32 InTriangle, const FVector& InBarycentric)
	{
		FCharacterTattooBuilderSurfaceHit Hit;
		Hit.bHit = true;
		Hit.Surface = InSurface;
		Hit.Triangle = InTriangle;
		Hit.Barycentric = InBarycentric;
		return Hit;
	}

	FCharacterTattooBuilderUVPlacement ViewportPlacement(FName InSurface, const FVector2D& InCenter, const FVector2D& InSize, double InRotation = 0.0)
	{
		FCharacterTattooBuilderUVPlacement Result;
		Result.Surface = InSurface;
		Result.Center = InCenter;
		Result.Size = InSize;
		Result.RotationDegrees = InRotation;
		return Result;
	}

	/** Face triangle 18 is near the face centre (cell 1, 2); its centroid is (-5/3, 5/3, 0). */
	constexpr int32 ViewportFaceTriangle = 18;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolAnchorFromHitTest, "CharacterCreationTools.TattooBuilder.Tool.AnchorFromHit", UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests::ViewportTestFlags)
bool FCharacterTattooBuilderToolAnchorFromHitTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests;

	FViewportFixture Fixture;
	UCharacterEditTattooBuilderTool* Tool = Fixture.Tool.Get();
	FCharacterTattooBuilderSurfaceAnchor Anchor;
	FText Error;

	// Refusals say why (and GetLastError holds it).
	TestFalse(TEXT("A miss has no anchor"), Tool->MakeAnchorFromHit(FCharacterTattooBuilderSurfaceHit(), true, Anchor, Error));
	TestTrue(*FString::Printf(TEXT("Miss reason (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("did not hit")) && Tool->GetLastError().EqualTo(Error));
	TestFalse(TEXT("Unknown surface"), Tool->MakeAnchorFromHit(MakeViewportHit(TEXT("Chest"), 0, ViewportCentre), true, Anchor, Error));
	TestFalse(TEXT("Triangle out of range"), Tool->MakeAnchorFromHit(MakeViewportHit(FaceSurface, 10000, ViewportCentre), true, Anchor, Error));

	// Single sample = the single-sample upright rule (MakeAnchorFromSurfacePoint).
	FCharacterTattooBuilderSurfaceAnchor Expected;
	TestTrue(TEXT("Surface point anchor"), Tool->MakeAnchorFromSurfacePoint(FaceSurface, ViewportFaceTriangle, ViewportCentre, Expected, Error));
	TestTrue(TEXT("Single-sample anchor"), Tool->MakeAnchorFromHit(MakeViewportHit(FaceSurface, ViewportFaceTriangle, ViewportCentre), false, Anchor, Error));
	TestTrue(TEXT("bContinueFrame = false is the single-sample upright rule"), Anchor == Expected);
	TestTrue(TEXT("A success clears GetLastError"), Tool->GetLastError().IsEmpty());

	// Barycentric noise of a ray hit is clamped into the triangle.
	TestTrue(TEXT("Slightly negative barycentric"), Tool->MakeAnchorFromHit(MakeViewportHit(FaceSurface, ViewportFaceTriangle, FVector(-1e-5, 0.5, 0.50001)), true, Anchor, Error));
	TestTrue(TEXT("Clamped barycentric"), Anchor.Barycentric.GetMin() >= 0.0);

	// Continued: the history spans Face and Body (one per tool) and the anchor is placed where the hit says.
	TestTrue(TEXT("Body continues"), Tool->MakeAnchorFromHit(MakeViewportHit(BodySurface, 22, FVector(0.0, 0.5, 0.5)), true, Anchor, Error));
	TestEqual(TEXT("Body anchor surface"), Anchor.Surface, BodySurface);

	// AddStamp from a hit anchor, then ResetAnchorFrame / selection restart the history from the stamp.
	const FGuid Stamp = Tool->AddStamp(Fixture.Art.Get(), Anchor, FVector2D(6.0, 6.0), 0.f, 0.f, Error);
	TestTrue(*FString::Printf(TEXT("Stamp from a hit anchor (%s)"), *Error.ToString()), Stamp.IsValid());
	Tool->ResetAnchorFrame(FCharacterTattooBuilderSurfaceAnchor());
	FCharacterTattooBuilderSurfaceAnchor Fresh;
	TestTrue(TEXT("After reset"), Tool->MakeAnchorFromHit(MakeViewportHit(FaceSurface, ViewportFaceTriangle, ViewportCentre), true, Fresh, Error));
	TestTrue(TEXT("After ResetAnchorFrame the next anchor is a fresh one"), Fresh == Expected);
	Tool->ResetAnchorFrame(Anchor);
	FCharacterTattooBuilderSurfaceAnchor Again;
	TestTrue(TEXT("Seeded"), Tool->MakeAnchorFromHit(MakeViewportHit(BodySurface, 22, FVector(0.0, 0.5, 0.5)), true, Again, Error));
	TestTrue(TEXT("Seeded from the stamp: the same point gives the stamp's frame"), Again.Right.Equals(Anchor.Right, 1e-9) && Again.Normal.Equals(Anchor.Normal, 1e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolKeyboardTransformsTest, "CharacterCreationTools.TattooBuilder.Tool.KeyboardTransforms", UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests::ViewportTestFlags)
bool FCharacterTattooBuilderToolKeyboardTransformsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests;

	// Prototype StampTransform.Shortcuts and SelectionPoints.UVShortcuts with the config steps (Viewport.KeyboardResizeFactor / RotateDegrees).
	FViewportFixture Fixture;
	UCharacterEditTattooBuilderTool* Tool = Fixture.Tool.Get();
	const float Factor = Fixture.Config->Viewport.KeyboardResizeFactor;
	const float Degrees = Fixture.Config->Viewport.KeyboardRotateDegrees;
	FText Error;
	int32 Commits = 0;
	Tool->OnCommitted.AddLambda([&Commits](FConstStructView) { ++Commits; });

	// UV layer (aspect unlocked): W keeps the ratio and the centre, S reverses it; RotateLayer adds the step to the rotation (header
	// contract). The command layer sends -step on A for UV layers (A turns them left on the canvas, UV rotation is clockwise) and +step on D.
	const FGuid UV = Tool->AddUVLayer(Fixture.Art.Get(), ViewportPlacement(FaceSurface, FVector2D(0.4, 0.6), FVector2D(0.2, 0.1), 25.0), false, Error);
	Tool->SetAspectLocked(UV, false, Error);
	FCharacterTattooBuilderLayer Layer;
	Commits = 0;
	TestTrue(TEXT("W on a UV layer"), Tool->ScaleLayer(UV, Factor, Error));
	TestEqual(TEXT("One commit per key"), Commits, 1);
	Tool->GetLayer(UV, Layer);
	TestEqual(TEXT("Width x factor"), Layer.UV.Size.X, 0.2 * Factor, 1e-6);
	TestEqual(TEXT("Ratio kept even when unlocked"), Layer.UV.Size.Y / Layer.UV.Size.X, 0.5, 1e-6);
	TestEqual(TEXT("ViewportCentre unchanged"), Layer.UV.Center, FVector2D(0.4, 0.6));
	TestFalse(TEXT("The author's lock setting is kept"), Layer.bAspectLocked);
	TestTrue(TEXT("S on a UV layer"), Tool->ScaleLayer(UV, 1.f / Factor, Error));
	Tool->GetLayer(UV, Layer);
	TestEqual(TEXT("S reverses W"), Layer.UV.Size.X, 0.2, 1e-6);
	TestTrue(TEXT("RotateLayer(+step) on a UV layer (D)"), Tool->RotateLayer(UV, Degrees, Error));
	Tool->GetLayer(UV, Layer);
	TestEqual(TEXT("RotateLayer adds KeyboardRotateDegrees to the UV rotation (header contract)"), double(Layer.UV.RotationDegrees), 25.0 + Degrees, 1e-6);
	TestTrue(TEXT("RotateLayer(-step) on a UV layer (A)"), Tool->RotateLayer(UV, -Degrees, Error));
	Tool->GetLayer(UV, Layer);
	TestEqual(TEXT("Opposite keys restore the rotation"), double(Layer.UV.RotationDegrees), 25.0, 1e-6);
	for (int32 Index = 0; Index < 100; ++Index)
	{
		Tool->ScaleLayer(UV, Factor, Error);
	}
	Tool->GetLayer(UV, Layer);
	TestTrue(*FString::Printf(TEXT("UV size clamped to HandleUVSizeRange (%s)"), *Layer.UV.Size.ToString()), Layer.UV.Size.GetMax() <= Fixture.Config->Limits.HandleUVSizeRange.Y + 1e-6);
	TestEqual(TEXT("Ratio kept at the clamp"), Layer.UV.Size.Y / Layer.UV.Size.X, 0.5, 1e-6);

	// Stamp: W/S scale ratio-clamped to HandleStampSizeRangeCm with the depth rule; A = +5 in the projector frame.
	const FGuid Stamp = Fixture.AddStamp(FaceSurface, ViewportFaceTriangle, ViewportCentre, FVector2D(12.0, 6.0), Error);
	TestTrue(*FString::Printf(TEXT("Stamp (%s)"), *Error.ToString()), Stamp.IsValid());
	Commits = 0;
	TestTrue(TEXT("W on a stamp"), Tool->ScaleLayer(Stamp, Factor, Error));
	TestEqual(TEXT("One commit"), Commits, 1);
	Tool->GetLayer(Stamp, Layer);
	TestEqual(TEXT("Stamp width x factor"), Layer.Stamp.SizeCm.X, 12.0 * Factor, 1e-5);
	TestEqual(TEXT("Stamp ratio kept"), Layer.Stamp.SizeCm.Y / Layer.Stamp.SizeCm.X, 0.5, 1e-6);
	const double Depth = FMath::Clamp(Layer.Stamp.SizeCm.GetMax() * Fixture.Config->Limits.DepthRatio, double(Fixture.Config->Limits.DepthClampCm.X), double(Fixture.Config->Limits.DepthClampCm.Y));
	TestEqual(TEXT("Depth by the rule"), double(Layer.Stamp.DepthCm), Depth, 1e-5);
	TestTrue(TEXT("S on a stamp"), Tool->ScaleLayer(Stamp, 1.f / Factor, Error));
	Tool->GetLayer(Stamp, Layer);
	TestEqual(TEXT("S restores the stamp size"), Layer.Stamp.SizeCm.X, 12.0, 1e-5);
	TestTrue(TEXT("A on a stamp"), Tool->RotateLayer(Stamp, Degrees, Error));
	Tool->GetLayer(Stamp, Layer);
	TestEqual(TEXT("A turns the stamp +5 (projector frame)"), double(Layer.Stamp.RotationDegrees), double(Degrees), 1e-6);
	for (int32 Index = 0; Index < 100; ++Index)
	{
		Tool->ScaleLayer(Stamp, Factor, Error);
	}
	Tool->GetLayer(Stamp, Layer);
	TestTrue(TEXT("Stamp size clamped to HandleStampSizeRangeCm"), Layer.Stamp.SizeCm.GetMax() <= Fixture.Config->Limits.HandleStampSizeRangeCm.Y + 1e-4);
	for (int32 Index = 0; Index < 200; ++Index)
	{
		Tool->ScaleLayer(Stamp, 1.f / Factor, Error);
	}
	Tool->GetLayer(Stamp, Layer);
	TestTrue(TEXT("Stamp size clamped to the handle minimum"), Layer.Stamp.SizeCm.GetMin() >= Fixture.Config->Limits.HandleStampSizeRangeCm.X - 1e-4);

	// Refusals: no commit, a reason.
	Commits = 0;
	TestFalse(TEXT("Unknown layer"), Tool->ScaleLayer(FGuid::NewGuid(), Factor, Error));
	TestTrue(TEXT("Unknown layer reason"), Error.ToString().Contains(TEXT("no tattoo layer")));
	TestFalse(TEXT("Zero factor"), Tool->ScaleLayer(Stamp, 0.f, Error));
	TestFalse(TEXT("NaN factor"), Tool->ScaleLayer(Stamp, std::numeric_limits<float>::quiet_NaN(), Error));
	TestFalse(TEXT("NaN rotation"), Tool->RotateLayer(Stamp, std::numeric_limits<float>::quiet_NaN(), Error));
	TestFalse(TEXT("NaN nudge"), Tool->NudgeLayer(Stamp, FVector2D(std::numeric_limits<double>::quiet_NaN(), 0.0), Error));
	TestFalse(TEXT("Nudge off the skin"), Tool->NudgeLayer(Stamp, FVector2D(1.0e6, 0.0), Error));
	TestTrue(TEXT("Off-skin reason"), Error.ToString().Contains(TEXT("no skin there")));
	TestEqual(TEXT("Refusals don't commit"), Commits, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolKeyboardNudgeTest, "CharacterCreationTools.TattooBuilder.Tool.KeyboardNudge", UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests::ViewportTestFlags)
bool FCharacterTattooBuilderToolKeyboardNudgeTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests;

	FViewportFixture Fixture;
	UCharacterEditTattooBuilderTool* Tool = Fixture.Tool.Get();
	FText Error;
	int32 Commits = 0;
	Tool->OnCommitted.AddLambda([&Commits](FConstStructView) { ++Commits; });

	// UV layer: +X moves right, +Y moves up on the canvas (-V); opposite nudges restore the centre.
	const FGuid UV = Tool->AddUVLayer(Fixture.Art.Get(), ViewportPlacement(FaceSurface, FVector2D(0.4, 0.6), FVector2D(0.2, 0.1), 0.0), false, Error);
	FCharacterTattooBuilderLayer Layer;
	Commits = 0;
	TestTrue(TEXT("Right on a UV layer"), Tool->NudgeLayer(UV, FVector2D(0.01, 0.0), Error));
	TestEqual(TEXT("One commit per key"), Commits, 1);
	Tool->GetLayer(UV, Layer);
	TestTrue(TEXT("Right adds to U"), Layer.UV.Center.Equals(FVector2D(0.41, 0.6), 1e-9));
	TestTrue(TEXT("Up on a UV layer"), Tool->NudgeLayer(UV, FVector2D(0.0, 0.01), Error));
	Tool->GetLayer(UV, Layer);
	TestTrue(TEXT("Up subtracts from V"), Layer.UV.Center.Equals(FVector2D(0.41, 0.59), 1e-9));
	Tool->NudgeLayer(UV, FVector2D(-0.01, -0.01), Error);
	Tool->GetLayer(UV, Layer);
	TestTrue(TEXT("Opposite nudges restore the UV centre"), Layer.UV.Center.Equals(FVector2D(0.4, 0.6), 1e-9));

	// Stamp: a nudge re-anchors on the skin and keeps size/rotation; opposite nudges return to the start point.
	const FGuid Stamp = Fixture.AddStamp(FaceSurface, ViewportFaceTriangle, ViewportCentre, FVector2D(4.0, 4.0), Error);
	TestTrue(*FString::Printf(TEXT("Stamp (%s)"), *Error.ToString()), Stamp.IsValid());
	FCharacterTattooBuilderLayer Start;
	Tool->GetLayer(Stamp, Start);
	Commits = 0;
	const double Step = Fixture.Config->Viewport.KeyboardMoveStampCm;
	TestTrue(*FString::Printf(TEXT("Right on a stamp (%s)"), *Error.ToString()), Tool->NudgeLayer(Stamp, FVector2D(Step, 0.0), Error));
	TestEqual(TEXT("One stamp commit"), Commits, 1);
	Tool->GetLayer(Stamp, Layer);
	TestFalse(TEXT("The anchor moved"), Layer.Stamp.Anchor.Triangle == Start.Stamp.Anchor.Triangle && Layer.Stamp.Anchor.Barycentric.Equals(Start.Stamp.Anchor.Barycentric, 1e-9));
	TestEqual(TEXT("Size kept"), Layer.Stamp.SizeCm, Start.Stamp.SizeCm);
	TestEqual(TEXT("Rotation kept"), Layer.Stamp.RotationDegrees, Start.Stamp.RotationDegrees);
	TestTrue(TEXT("Up on a stamp"), Tool->NudgeLayer(Stamp, FVector2D(0.0, Step), Error));
	TestTrue(TEXT("Left on a stamp"), Tool->NudgeLayer(Stamp, FVector2D(-Step, 0.0), Error));
	TestTrue(TEXT("Down on a stamp"), Tool->NudgeLayer(Stamp, FVector2D(0.0, -Step), Error));
	Tool->GetLayer(Stamp, Layer);
	const bool bSameTriangle = Layer.Stamp.Anchor.Triangle == Start.Stamp.Anchor.Triangle;
	TestTrue(*FString::Printf(TEXT("Opposite nudges return to the start (tri %d -> %d, bary %s -> %s)"), Start.Stamp.Anchor.Triangle, Layer.Stamp.Anchor.Triangle,
		*Start.Stamp.Anchor.Barycentric.ToString(), *Layer.Stamp.Anchor.Barycentric.ToString()),
		bSameTriangle && Layer.Stamp.Anchor.Barycentric.Equals(Start.Stamp.Anchor.Barycentric, 1e-4));
	TestTrue(TEXT("Normal kept on a flat patch"), Layer.Stamp.Anchor.Normal.Equals(Start.Stamp.Anchor.Normal, 1e-4));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolStampPreviewTest, "CharacterCreationTools.TattooBuilder.Tool.StampPreview", UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests::ViewportTestFlags)
bool FCharacterTattooBuilderToolStampPreviewTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests;

	// test_stamp_hover: the preview never edits the recipe, a stale request never replaces the newest one, errors hide the ghost.
	FViewportFixture Fixture;
	UCharacterEditTattooBuilderTool* Tool = Fixture.Tool.Get();
	const FName Slot = TEXT("Hover");
	FText Error;
	int32 Commits = 0;
	int32 Changes = 0;
	TArray<FName> Ready;
	Tool->OnCommitted.AddLambda([&Commits](FConstStructView) { ++Commits; });
	Tool->OnChanged.AddLambda([&Changes](FConstStructView) { ++Changes; });
	Tool->OnStampPreviewReadyNative.AddLambda([&Ready](FName InSlot) { Ready.Add(InSlot); });
	const FCharacterTattooBuilderState Before = Tool->GetState();

	FCharacterTattooBuilderSurfaceAnchor Anchor;
	TestTrue(TEXT("Anchor"), Tool->MakeAnchorFromHit(MakeViewportHit(FaceSurface, ViewportFaceTriangle, ViewportCentre), true, Anchor, Error));
	FCharacterTattooBuilderLayer Hover = MakeStampLayer(Anchor, FVector2D(6.0, 6.0), Fixture.Art.Get());
	UCharacterEditTattooBuilderTool::FStampPreviewMesh Mesh;
	TestFalse(TEXT("The first request is pending (no mesh yet)"), Tool->GetStampPreviewMesh(Slot, Hover, Mesh));
	Tool->WaitForIdle(10.f);
	TestTrue(TEXT("Ready fired for the slot"), Ready.Contains(Slot));
	TestTrue(TEXT("Ready mesh"), Tool->GetStampPreviewMesh(Slot, Hover, Mesh));
	if (!TestTrue(TEXT("3 positions, normals, artwork UVs and facings per triangle"), Mesh.Positions.Num() > 0 && Mesh.Positions.Num() % 3 == 0
		&& Mesh.Normals.Num() == Mesh.Positions.Num() && Mesh.ArtworkUVs.Num() == Mesh.Positions.Num() && Mesh.Facing.Num() == Mesh.Positions.Num()))
	{
		return false;
	}
	bool bOffset = true;
	bool bInStamp = true;
	for (int32 Index = 0; Index < Mesh.Positions.Num(); ++Index)
	{
		// Reference pose without host components: the skin plane z = 0, offset along +Z by GhostSurfaceOffsetCm.
		bOffset &= FMath::IsNearlyEqual(Mesh.Positions[Index].Z, Fixture.Config->Viewport.GhostSurfaceOffsetCm, 1e-5f) && Mesh.Normals[Index].Equals(FVector3f::UnitZ(), 1e-5f);
		bInStamp &= FMath::Abs(Mesh.Positions[Index].X + 5.f / 3.f) <= 3.f + 1e-3f && FMath::Abs(Mesh.Positions[Index].Y - 5.f / 3.f) <= 3.f + 1e-3f;
	}
	TestTrue(TEXT("Posed (reference) skin + normal * GhostSurfaceOffsetCm"), bOffset);
	TestTrue(TEXT("The mesh covers the stamp's 6 x 6 cm around the anchor"), bInStamp);
	TestFalse(TEXT("The key is the projection key"), Mesh.Key.IsEmpty());
	TestTrue(TEXT("No error"), Tool->GetLastPreviewError(Slot).IsEmpty());

	// Latest wins per slot: two quick requests, only the newest lands; the last ready mesh stays visible meanwhile.
	FCharacterTattooBuilderLayer A = Hover;
	A.Stamp.SizeCm = FVector2D(4.0, 4.0);
	FCharacterTattooBuilderLayer B = Hover;
	B.Stamp.SizeCm = FVector2D(5.0, 5.0);
	UCharacterEditTattooBuilderTool::FStampPreviewMesh Meanwhile;
	TestTrue(TEXT("While A computes, the last mesh is returned"), Tool->GetStampPreviewMesh(Slot, A, Meanwhile) && Meanwhile.Key == Mesh.Key);
	Tool->GetStampPreviewMesh(Slot, B, Meanwhile);
	Tool->WaitForIdle(10.f);
	UCharacterEditTattooBuilderTool::FStampPreviewMesh Newest;
	TestTrue(TEXT("B ready"), Tool->GetStampPreviewMesh(Slot, B, Newest));
	TestTrue(TEXT("B's mesh differs from the first"), Newest.Key != Mesh.Key);
	UCharacterEditTattooBuilderTool::FStampPreviewMesh ExpectedB;
	Tool->GetStampPreviewMesh(TEXT("ExpectedB"), B, ExpectedB);
	Tool->WaitForIdle(10.f);
	TestTrue(TEXT("A separate slot produces B's preview"), Tool->GetStampPreviewMesh(TEXT("ExpectedB"), B, ExpectedB));
	TestEqual(TEXT("The newest mesh belongs to B, not merely a different request"), Newest.Key, ExpectedB.Key);
	UCharacterEditTattooBuilderTool::FStampPreviewMesh Stale;
	// A was cancelled: asking for A again starts a new projection (pending) and shows B's mesh meanwhile.
	Tool->GetStampPreviewMesh(Slot, A, Stale);
	TestEqual(TEXT("A stale request never replaced B"), Stale.Key, ExpectedB.Key);
	Tool->WaitForIdle(10.f);

	// Slots are independent.
	UCharacterEditTattooBuilderTool::FStampPreviewMesh Drag;
	Tool->GetStampPreviewMesh(TEXT("Drag"), Hover, Drag);
	Tool->WaitForIdle(10.f);
	TestTrue(TEXT("Second slot"), Tool->GetStampPreviewMesh(TEXT("Drag"), Hover, Drag));

	// Hidden preview: projects to an empty mesh (prototype hidden stamps).
	FCharacterTattooBuilderLayer Hidden = Hover;
	Hidden.bVisible = false;
	UCharacterEditTattooBuilderTool::FStampPreviewMesh Empty;
	Tool->GetStampPreviewMesh(TEXT("Hidden"), Hidden, Empty);
	Tool->WaitForIdle(10.f);
	TestTrue(TEXT("Hidden: an empty mesh"), Tool->GetStampPreviewMesh(TEXT("Hidden"), Hidden, Empty) && Empty.Positions.IsEmpty());

	// Errors clear the slot's mesh and say why.
	FCharacterTattooBuilderLayer Broken = Hover;
	Broken.Stamp.Anchor.Triangle = 100000;
	TestFalse(TEXT("Unresolved anchor: no mesh"), Tool->GetStampPreviewMesh(Slot, Broken, Mesh));
	TestFalse(TEXT("The error is reported"), Tool->GetLastPreviewError(Slot).IsEmpty());
	TestFalse(TEXT("UV layers have no preview mesh"), Tool->GetStampPreviewMesh(Slot, MakeLayer(FaceSurface, FVector2D(0.5, 0.5), FVector2D(0.1, 0.1)), Mesh));

	// All preview paths above, including invalid and hidden requests, leave the recipe and notifications untouched.
	TestTrue(TEXT("Previews before placing never edit the recipe"), Tool->GetState() == Before && Tool->GetWorkingState() == Before && Commits == 0 && Changes == 0);

	// A stamp of the state is previewed from the projection cache at once (drag of a placed stamp).
	const FGuid Placed = Tool->AddStamp(Fixture.Art.Get(), Anchor, FVector2D(6.0, 6.0), 0.f, 0.f, Error);
	Tool->WaitForIdle(10.f);
	FCharacterTattooBuilderLayer PlacedLayer;
	Tool->GetLayer(Placed, PlacedLayer);
	const FCharacterTattooBuilderState AfterPlace = Tool->GetState();
	const int32 CommitsAfterPlace = Commits;
	const int32 ChangesAfterPlace = Changes;
	TestTrue(TEXT("A placed stamp's preview is ready at once"), Tool->GetStampPreviewMesh(TEXT("Move"), PlacedLayer, Mesh));
	Tool->GetStampPreviewMesh(Slot, Hover, Mesh);
	Tool->WaitForIdle(10.f);
	TestTrue(TEXT("Previews after placement never edit the recipe"), Tool->GetState() == AfterPlace && Tool->GetWorkingState() == AfterPlace
		&& Commits == CommitsAfterPlace && Changes == ChangesAfterPlace);
	TestEqual(TEXT("Before placing, the state was untouched"), Before.Layers.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolTraceSkinTest, "CharacterCreationTools.TattooBuilder.Tool.TraceSkin", UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests::ViewportTestFlags)
bool FCharacterTattooBuilderToolTraceSkinTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests;

	// Without host components: the reference pose in reference space (bPosed = false); UV = authoring UV; LayerId = the layer under the hit.
	FViewportFixture Fixture;
	UCharacterEditTattooBuilderTool* Tool = Fixture.Tool.Get();
	TestNotNull(TEXT("The tool has a picker after Initialize"), Tool->GetPicker());
	TestFalse(TEXT("A ray past the skin misses"), Tool->TraceSkin(FVector(0, 0, 10), FVector(1, 0, 0)).bHit);
	TestFalse(TEXT("A zero direction misses"), Tool->TraceSkin(FVector(0, 0, 10), FVector::ZeroVector).bHit);

	// The picker hits the reference-pose skin; a miss here is an error.
	if (!TestNotNull(TEXT("The tool has a picker"), Tool->GetPicker())
		|| !TestTrue(TEXT("The picker hits the face from above"), Tool->GetPicker()->PickNow(FRay(FVector(-1.5, 1.5, 10.0), FVector(0, 0, -1), true)).bHit))
	{
		return false;
	}

	// Face (Native): point (-1.5, 1.5) is in triangle 18 (cell 1, 2; corners (-5,0), (0,0), (0,5)).
	const FCharacterTattooBuilderSurfaceHit Hit = Tool->TraceSkin(FVector(-1.5, 1.5, 10.0), FVector(0, 0, -2));
	if (!TestTrue(TEXT("Face hit"), Hit.bHit))
	{
		return false;
	}
	TestEqual(TEXT("Face surface"), Hit.Surface, FaceSurface);
	TestEqual(TEXT("Surface-data triangle"), Hit.Triangle, ViewportFaceTriangle);
	TestTrue(*FString::Printf(TEXT("World position (%s)"), *Hit.WorldPosition.ToString()), Hit.WorldPosition.Equals(FVector(-1.5, 1.5, 0.0), 1e-4));
	TestEqual(TEXT("Distance along the unit ray"), Hit.Distance, 10.0, 1e-4);
	TestFalse(TEXT("Reference pose without host components"), Hit.bPosed);
	// MakeGridSurfaceData: u = .045 (x + 10), v = .045 (y + 10) on the left half.
	TestTrue(*FString::Printf(TEXT("Native UV = UV0 (%s)"), *Hit.UV.ToString()), Hit.UV.Equals(FVector2D(0.045 * 8.5, 0.045 * 11.5), 1e-5));
	TestFalse(TEXT("No layer under the hit yet"), Hit.LayerId.IsValid());

	FText Error;
	const FGuid UV = Tool->AddUVLayer(Fixture.Art.Get(), ViewportPlacement(FaceSurface, Hit.UV, FVector2D(0.3, 0.3)), false, Error);
	if (!TestTrue(FString::Printf(TEXT("The containing UV layer is created (%s)"), *Error.ToString()), UV.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("The UV layer under the hit"), Tool->TraceSkin(FVector(-1.5, 1.5, 10.0), FVector(0, 0, -1)).LayerId, UV);
	FCharacterTattooBuilderSurfaceAnchor Anchor;
	TestTrue(TEXT("Anchor from the hit"), Tool->MakeAnchorFromHit(Hit, true, Anchor, Error));
	const FGuid Stamp = Tool->AddStamp(Fixture.Art.Get(), Anchor, FVector2D(4.0, 4.0), 0.f, 0.f, Error);
	Tool->WaitForIdle(10.f);
	TestEqual(TEXT("A stamp covering the hit wins over the UV layer"), Tool->TraceSkin(FVector(-1.5, 1.5, 10.0), FVector(0, 0, -1)).LayerId, Stamp);
	const FCharacterTattooBuilderSurfaceHit OutsideStamp = Tool->TraceSkin(FVector(-1.5 + 2.2, 1.5, 10.0), FVector(0, 0, -1));
	TestTrue(TEXT("The outside-stamp probe still hits the face"), OutsideStamp.bHit && OutsideStamp.Surface == FaceSurface);
	TestEqual(TEXT("Outside the stamp, the known UV layer is selected"), OutsideStamp.LayerId, UV);

	// Body (Transfer): the authoring UV is the transfer source (.4 UV0 + (.5, .1)).
	const FCharacterTattooBuilderSurfaceHit BodyHit = Tool->TraceSkin(FVector(-21.5, -3.5, 10.0), FVector(0, 0, -1));
	TestTrue(TEXT("Body hit"), BodyHit.bHit && BodyHit.Surface == BodySurface);
	const FVector2D UV0(0.045 * (-21.5 + 30.0), 0.045 * (-3.5 + 10.0));
	TestTrue(*FString::Printf(TEXT("Transfer UV = authoring UV (%s)"), *BodyHit.UV.ToString()), BodyHit.UV.Equals(UV0 * 0.4 + FVector2D(0.5, 0.1), 1e-5));

	// From below: no back-face culling, the same triangle.
	const FCharacterTattooBuilderSurfaceHit Below = Tool->TraceSkin(FVector(-1.5, 1.5, -10.0), FVector(0, 0, 1));
	TestTrue(TEXT("Back faces are hit"), Below.bHit && Below.Triangle == ViewportFaceTriangle);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolPickerBackendTest, "CharacterCreationTools.TattooBuilder.Tool.PickerBackend", UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests::ViewportTestFlags)
bool FCharacterTattooBuilderToolPickerBackendTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests;

	FViewportFixture Fixture;
	UCharacterEditTattooBuilderTool* Tool = Fixture.Tool.Get();
	FText Error;
	TestNotNull(TEXT("Picker made in Initialize"), Tool->GetPicker());
	// The config's backend; a GPU config falls back to the CPU picker without a renderer (-nullrhi), as the factory documents.
	const ECharacterTattooBuilderBackend ExpectedBackend = Fixture.Config->Quality.PickerBackend == ECharacterTattooBuilderBackend::GPU && !FApp::CanEverRender() ? ECharacterTattooBuilderBackend::CPU : Fixture.Config->Quality.PickerBackend;
	TestTrue(TEXT("Config backend"), Tool->GetPicker() && Tool->GetPicker()->GetBackend() == ExpectedBackend);
	TestTrue(TEXT("CPU"), Tool->SetPickerBackend(ECharacterTattooBuilderBackend::CPU, Error) && Tool->GetPicker() && Tool->GetPicker()->GetBackend() == ECharacterTattooBuilderBackend::CPU);
	// GPU: the GPU picker when available, else the CPU fallback with a note (never a refusal).
	TestTrue(TEXT("GPU accepted"), Tool->SetPickerBackend(ECharacterTattooBuilderBackend::GPU, Error) && Tool->GetPicker());
	if (Tool->GetPicker() && Tool->GetPicker()->GetBackend() != ECharacterTattooBuilderBackend::GPU)
	{
		TestTrue(*FString::Printf(TEXT("Fallback note (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("not available")));
	}
	// SetSkinComponents rebuilds the picker; unknown surfaces are ignored.
	ICharacterTattooBuilderPicker* Before = Tool->GetPicker();
	AddExpectedMessage(TEXT("SetSkinComponents for unknown surface"), EAutomationExpectedMessageFlags::Contains, 1);
	Tool->SetSkinComponents({ { TEXT("Chest"), nullptr } });
	TestEqual(TEXT("Same backend keeps the picker object"), Tool->GetPicker(), Before);
	Tool->Shutdown();
	TestNull(TEXT("No picker after Shutdown"), Tool->GetPicker());
	Fixture.Tool.Reset();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolReviewFixesTest, "CharacterCreationTools.TattooBuilder.Tool.ReviewFixesS4T", UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests::ViewportTestFlags)
bool FCharacterTattooBuilderToolReviewFixesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests;

	FText Error;

	// SetBody refreshes the layer issues and broadcasts OnChanged.
	{
		FViewportFixture Fixture;
		int32 Changes = 0;
		Fixture.Tool->OnChanged.AddLambda([&Changes](FConstStructView) { ++Changes; });
		Fixture.Tool->SetBody(ViewportBodyId, Error);
		TestTrue(TEXT("L3: SetBody broadcasts OnChanged"), Changes > 0);
	}

	// A tool destroyed with an open batch neither commits nor broadcasts OnCommitted.
	{
		FViewportFixture Fixture;
		int32 Commits = 0;
		Fixture.Tool->OnCommitted.AddLambda([&Commits](FConstStructView) { ++Commits; });
		Fixture.Tool->BeginEdit(FText::FromString(TEXT("Batch")));
		Fixture.Tool->AddUVLayer(Fixture.Art.Get(), ViewportPlacement(FaceSurface, FVector2D(0.5, 0.5), FVector2D(0.1, 0.1)), false, Error);
		TestTrue(TEXT("M6: the batch is open"), Fixture.Tool->GetState().Layers.IsEmpty() && !Fixture.Tool->GetWorkingState().Layers.IsEmpty());
		// Destroyed by GC without Shutdown (the tool is not shut down on purpose).
		const TWeakObjectPtr<UCharacterEditTattooBuilderTool> Weak(Fixture.Tool.Get());
		Fixture.Tool->MarkAsGarbage();
		Fixture.Tool.Reset();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		TestFalse(TEXT("M6: the tool was collected"), Weak.IsValid());
		TestEqual(TEXT("M6: BeginDestroy neither commits nor broadcasts OnCommitted"), Commits, 0);
	}

	// Live edits composite the changed surface at InteractiveResolution; Commit renders it again at full resolution.
	{
		FViewportFixture Fixture(/*bInInitialize*/ false);
		Fixture.Config->Quality.bUseInteractiveResolution = true;
		Fixture.Config->Quality.InteractiveResolution = ECharacterTattooBuilderResolution::Res128;
		Fixture.Initialize();
		UCharacterEditTattooBuilderTool* Tool = Fixture.Tool.Get();
		const FGuid UV = Tool->AddUVLayer(Fixture.Art.Get(), ViewportPlacement(FaceSurface, FVector2D(0.5, 0.5), FVector2D(0.2, 0.2)), false, Error);
		Tool->WaitForIdle(10.f);
		TArray<TPair<FName, int32>> Submitted;
		UE::CharacterEditTools::Tattoo::ToolTestHooks::FObserver Observer;
		Observer.OnSubmit = [&Submitted](TNotNull<const UCharacterEditTattooBuilderTool*>, const FCharacterTattooBuilderCompositeRequest& InRequest)
		{
			for (const FCharacterTattooBuilderSurfaceRequest& Surface : InRequest.Surfaces)
			{
				Submitted.Emplace(Surface.Surface, Surface.Resolution);
			}
		};
		UE::CharacterEditTools::Tattoo::ToolTestHooks::FScopedObserver ScopedObserver(Observer);
		FCharacterTattooBuilderLayer Layer;
		Tool->GetLayer(UV, Layer);
		Layer.UV.Center = FVector2D(0.45, 0.5);
		TestTrue(TEXT("Preview"), Tool->PreviewLayer(Layer, Error));
		Tool->WaitForIdle(10.f);
		TestTrue(TEXT("L9: the live edit renders the face at InteractiveResolution"), Submitted.Contains(TPair<FName, int32>(FaceSurface, 128)));
		TestFalse(TEXT("L9: the unchanged body keeps its full-resolution map"), Submitted.ContainsByPredicate([](const TPair<FName, int32>& InEntry) { return InEntry.Key == BodySurface; }));
		Submitted.Reset();
		Tool->Commit(FText::FromString(TEXT("Move")));
		Tool->WaitForIdle(10.f);
		TestTrue(TEXT("L9: Commit renders the face at full resolution"), Submitted.Contains(TPair<FName, int32>(FaceSurface, 256)));
		Submitted.Reset();
		Tool->Commit(FText::FromString(TEXT("Nothing")));
		TestTrue(TEXT("L9: no redundant recomposite once the maps are full resolution"), Submitted.IsEmpty());
	}

#if WITH_EDITORONLY_DATA
	// The artwork aspect comes from the source size when there is no platform data (-nullrhi, compiling), else square.
	{
		FViewportFixture Fixture;
		UCharacterEditTattooBuilderTool* Tool = Fixture.Tool.Get();
		Tool->SetAutoUpdate(false);
		UTexture2D* Wide = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
		TArray<FColor> Pixels;
		Pixels.Init(FColor::White, 64 * 16);
		Wide->GetPartial<FTextureBuildData>().Source.Init(64, 16, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
		const TStrongObjectPtr<UTexture2D> KeepWide(Wide);
		const FGuid A = Tool->AddUVLayer(Wide, ViewportPlacement(FaceSurface, FVector2D(0.5, 0.5), FVector2D(0.4, 0.4)), /*bInMatchTextureAspect*/ true, Error);
		FCharacterTattooBuilderLayer Layer;
		TestTrue(*FString::Printf(TEXT("H1: a texture without platform data is accepted (%s)"), *Error.ToString()), A.IsValid() && Tool->GetLayer(A, Layer));
		TestEqual(TEXT("H1: height = width * source aspect"), Layer.UV.Size.Y, 0.1, 1e-9);
		const FGuid B = Tool->AddUVLayer(Fixture.Art.Get(), ViewportPlacement(FaceSurface, FVector2D(0.5, 0.5), FVector2D(0.4, 0.2)), false, Error);
		Tool->SetAspectLocked(B, true, Error);
		TestTrue(TEXT("H1: the aspect-locked texture swap"), Tool->SetLayerTexture(B, Wide, Error));
		Tool->GetLayer(B, Layer);
		TestEqual(TEXT("H1: locked height follows the new source aspect"), Layer.UV.Size.Y, 0.1, 1e-9);
	}
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderBenchmarkViewportModelTest, "CharacterCreationTools.TattooBuilder.Benchmark.ViewportModel", UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests::ViewportTestFlags)
bool FCharacterTattooBuilderBenchmarkViewportModelTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ViewportToolTests;

	// Per-operation cost of the viewport model: game-thread cost of the CPU paths (these operations have no GPU variant; GPU picking is
	// measured by Benchmark.Picking). Face 40 x 40 and body 40 x 40 grids of 1 cm cells (3 200 triangles each), a 12 cm stamp. Median of the runs.
	const TStrongObjectPtr<UTexture2D> Art(MakeSolidTexture(FColor::Red, 8));
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Face(MakeGridSurfaceData(40, 40, 1.f, true, TEXT("bench-face")));
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Body(MakeGridSurfaceData(40, 40, 1.f, true, TEXT("bench-body")));
	for (FVector3f& Position : Body->Positions)
	{
		Position.X -= 40.f;
	}
	FinalizeTestGeometry(Body.Get());
	AppendQuad(Body->TransferTargetUVs, 0.f, 0.f, 1.f, 1.f);
	for (const FVector2f& UV : Body->TransferTargetUVs)
	{
		Body->TransferSourceUVs.Add(UV * 0.4f + FVector2f(0.5f, 0.1f));
	}
	Body->MappingRevision = TEXT("bench-body-mapping");
	const TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeTestConfigWithBodies({ { ViewportBodyId, Body.Get() } }, Art.Get(), Face.Get()));
	for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
	{
		ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
	}
	Config->Quality.CompositorBackend = ECharacterTattooBuilderBackend::CPU;
	const TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>());
	FCharacterTattooBuilderToolInitParams Params;
	Params.Config = Config.Get();
	Params.BodyId = ViewportBodyId;
	Params.ToolName = ViewportToolName;
	Tool->Initialize(Params);

	struct FRow
	{
		FString Operation;
		FString Case;
		double Ms = -1.0;
		int32 Runs = 0;
		FString Note;
	};
	TArray<FRow> Rows;
	auto Median = [](TArray<double>& InOutValues)
	{
		InOutValues.Sort();
		return InOutValues.IsEmpty() ? -1.0 : InOutValues[InOutValues.Num() / 2];
	};
	auto Measure = [&Rows, &Median](const FString& InOperation, const FString& InCase, int32 InRuns, TFunctionRef<void(int32)> InBody, const FString& InNote = FString())
	{
		TArray<double> Values;
		for (int32 Run = 0; Run < InRuns; ++Run)
		{
			const double Start = FPlatformTime::Seconds();
			InBody(Run);
			Values.Add((FPlatformTime::Seconds() - Start) * 1000.0);
		}
		Rows.Add({ InOperation, InCase, Median(Values), InRuns, InNote });
	};
	// Times InBody only; InPrepare (edits, waits) runs untimed before each run.
	auto MeasurePrepared = [&Rows, &Median](const FString& InOperation, const FString& InCase, int32 InRuns, TFunctionRef<void(int32)> InPrepare, TFunctionRef<void()> InBody)
	{
		TArray<double> Values;
		for (int32 Run = 0; Run < InRuns; ++Run)
		{
			InPrepare(Run);
			const double Start = FPlatformTime::Seconds();
			InBody();
			Values.Add((FPlatformTime::Seconds() - Start) * 1000.0);
		}
		Rows.Add({ InOperation, InCase, Median(Values), InRuns, FString() });
	};

	FText Error;
	// Face triangle near the centre: cell (20, 20) -> index (20 * 40 + 20) * 2.
	const int32 FaceTriangle = (20 * 40 + 20) * 2;
	Measure(TEXT("MakeAnchorFromHit"), TEXT("continued, hover samples moving 1 triangle"), 200, [&](int32 InRun)
	{
		FCharacterTattooBuilderSurfaceAnchor Anchor;
		Tool->MakeAnchorFromHit(MakeViewportHit(FaceSurface, FaceTriangle + (InRun % 20) * 2, ViewportCentre), true, Anchor, Error);
	});
	Measure(TEXT("MakeAnchorFromHit"), TEXT("identical query (cached frame)"), 200, [&](int32)
	{
		FCharacterTattooBuilderSurfaceAnchor Anchor;
		Tool->MakeAnchorFromHit(MakeViewportHit(FaceSurface, FaceTriangle, ViewportCentre), true, Anchor, Error);
	});

	FCharacterTattooBuilderSurfaceAnchor Anchor;
	Tool->MakeAnchorFromHit(MakeViewportHit(FaceSurface, FaceTriangle, ViewportCentre), false, Anchor, Error);
	const FCharacterTattooBuilderLayer Hover = MakeStampLayer(Anchor, FVector2D(12.0, 12.0), Art.Get());
	UCharacterEditTattooBuilderTool::FStampPreviewMesh Mesh;
	Measure(TEXT("GetStampPreviewMesh"), TEXT("cold: request to ready mesh (projection + mesh)"), 5, [&](int32 InRun)
	{
		FCharacterTattooBuilderLayer Layer = Hover;
		Layer.Stamp.RotationDegrees = float(InRun * 7);
		Tool->GetStampPreviewMesh(TEXT("Bench"), Layer, Mesh);
		Tool->WaitForIdle(10.f);
		Tool->GetStampPreviewMesh(TEXT("Bench"), Layer, Mesh);
	});
	const int32 GhostTriangles = Mesh.Positions.Num() / 3;
	Measure(TEXT("GetStampPreviewMesh"), TEXT("warm: newest ready mesh (per frame)"), 200, [&](int32)
	{
		FCharacterTattooBuilderLayer Layer = Hover;
		Layer.Stamp.RotationDegrees = 28.f;
		Tool->GetStampPreviewMesh(TEXT("Bench"), Layer, Mesh);
	}, FString::Printf(TEXT("%d ghost triangles"), GhostTriangles));

	const FGuid Stamp = Tool->AddStamp(Art.Get(), Anchor, FVector2D(12.0, 12.0), 0.f, 0.f, Error);
	Tool->WaitForIdle(10.f);
	TArray<FCharacterTattooBuilderStampFootprint> Footprints;
	MeasurePrepared(TEXT("GetStampFootprints"), TEXT("Face (Native), cold: build from the cached patch"), 5, [&](int32 InRun)
	{
		Tool->SetStampTransform(Stamp, FVector2D(12.0, 12.0), float(InRun + 1), 3.6f, Error);
		Tool->WaitForIdle(10.f);
	}, [&]() { Tool->GetStampFootprints(FaceSurface, Footprints); });
	const int32 FaceFootprintTriangles = Footprints.Num() ? Footprints[0].CanvasUVs.Num() / 3 : 0;
	Measure(TEXT("GetStampFootprints"), TEXT("Face (Native), warm: cache hit (per paint)"), 200, [&](int32) { Tool->GetStampFootprints(FaceSurface, Footprints); },
		FString::Printf(TEXT("%d footprint triangles"), FaceFootprintTriangles));

	FCharacterTattooBuilderSurfaceAnchor BodyAnchor;
	Tool->MakeAnchorFromHit(MakeViewportHit(BodySurface, FaceTriangle, ViewportCentre), false, BodyAnchor, Error);
	const FGuid BodyStamp = Tool->AddStamp(Art.Get(), BodyAnchor, FVector2D(12.0, 12.0), 0.f, 0.f, Error);
	Tool->WaitForIdle(10.f);
	MeasurePrepared(TEXT("GetStampFootprints"), TEXT("Body (Transfer inverse), cold: build from the cached patch"), 5, [&](int32 InRun)
	{
		Tool->SetStampTransform(BodyStamp, FVector2D(12.0, 12.0), float(InRun + 1), 3.6f, Error);
		Tool->WaitForIdle(10.f);
	}, [&]() { Tool->GetStampFootprints(BodySurface, Footprints); });
	const int32 BodyFootprintTriangles = Footprints.Num() ? Footprints[0].CanvasUVs.Num() / 3 : 0;
	Rows.Last().Note = FString::Printf(TEXT("%d footprint triangles"), BodyFootprintTriangles);
	Measure(TEXT("ScaleLayer"), TEXT("stamp, one commit (W)"), 20, [&](int32 InRun) { Tool->ScaleLayer(Stamp, InRun % 2 == 0 ? 1.1f : 1.f / 1.1f, Error); });
	Measure(TEXT("RotateLayer"), TEXT("stamp, one commit (A)"), 20, [&](int32 InRun) { Tool->RotateLayer(Stamp, InRun % 2 == 0 ? 5.f : -5.f, Error); });
	const bool bPickerHits = Tool->TraceSkin(FVector(0.5, 0.5, 10.0), FVector(0, 0, -1)).bHit;
	TestTrue(TEXT("TraceSkin hits the skin before it is measured"), bPickerHits);
	Measure(TEXT("TraceSkin"), TEXT("reference pose, blocking PickNow + authoring UV + layer"), 200, [&](int32 InRun) { Tool->TraceSkin(FVector(-10.0 + InRun * 0.1, 0.5, 10.0), FVector(0, 0, -1)); },
		FString::Printf(TEXT("%s picker%s"), Tool->GetPicker() ? *UEnum::GetValueAsString(Tool->GetPicker()->GetBackend()) : TEXT("no"), bPickerHits ? TEXT("") : TEXT(" (MISSED: miss path only)")));
	Tool->Shutdown();

	FString Csv = TEXT("operation,case,backend,median_ms,runs,note\n");
	FString Md = TEXT("# S4-T viewport model: game-thread cost per operation (CPU; no GPU variant for these model operations)\n\n| Operation | Case | Median ms | Runs | Note |\n|---|---|---|---|---|\n");
	for (const FRow& Row : Rows)
	{
		Csv += FString::Printf(TEXT("%s,\"%s\",CPU,%.4f,%d,\"%s\"\n"), *Row.Operation, *Row.Case, Row.Ms, Row.Runs, *Row.Note);
		Md += FString::Printf(TEXT("| %s | %s | %.4f | %d | %s |\n"), *Row.Operation, *Row.Case, Row.Ms, Row.Runs, *Row.Note);
		TestTrue(*FString::Printf(TEXT("%s (%s) measured"), *Row.Operation, *Row.Case), Row.Ms >= 0.0);
	}
	FString Dir;
	if (!FParse::Value(FCommandLine::Get(), TEXT("-TSBaselineDir="), Dir) || Dir.IsEmpty())
	{
		Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TattooBuilder"));
	}
	IFileManager::Get().MakeDirectory(*Dir, true);
	const bool bCsvSaved = FFileHelper::SaveStringToFile(Csv, *FPaths::Combine(Dir, TEXT("viewport_model.csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	const bool bMdSaved = FFileHelper::SaveStringToFile(Md, *FPaths::Combine(Dir, TEXT("viewport_model.md")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	const bool bCsvSavePassed = TestTrue(TEXT("The viewport benchmark CSV was written"), bCsvSaved);
	const bool bMdSavePassed = TestTrue(TEXT("The viewport benchmark Markdown was written"), bMdSaved);
	if (!bCsvSavePassed || !bMdSavePassed)
	{
		return false;
	}
	AddInfo(FString::Printf(TEXT("Viewport model benchmark written to %s (viewport_model.csv, viewport_model.md)."), *Dir));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

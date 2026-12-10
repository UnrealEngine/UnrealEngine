// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "CharacterTattooBuilderProjectionTestUtils.h"
#include "CharacterTattooBuilderTestGates.h"
#include "CharacterTattooBuilderTestUtils.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderToolTestHooks.h"
#include "Tools/TattooBuilder/Compositor/ICharacterTattooBuilderCompositor.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Editor/TransBuffer.h"
#endif

/**
 * Tool stamp API: Tool.Stamps, Tool.StampUndo, Tool.Anchors, Tool.LiveGeometry, Tool.StampCache, Tool.StampCacheOverflow, and the tool's reentrancy and batching
 * guarantees (WaitForIdle from an outputs handler, a batch left open across frames, committing setters keep other layers' previews).
 */
namespace UE::CharacterEditTools::Tattoo::Tests::StampToolTests
{
	const FName MMed = TEXT("m_med");
	const FName FMed = TEXT("f_med");

	FCharacterTattooBuilderUVPlacement Placement(FName InSurface, const FVector2D& InCenter, const FVector2D& InSize)
	{
		FCharacterTattooBuilderUVPlacement Result;
		Result.Surface = InSurface;
		Result.Center = InCenter;
		Result.Size = InSize;
		return Result;
	}

	/** Shifts a grid's positions and refreshes its derived geometry. */
	void Offset(TNotNull<UCharacterTattooBuilderSurfaceData*> InOutData, const FVector3f& InOffset)
	{
		for (FVector3f& Position : InOutData->Positions)
		{
			Position += InOffset;
		}
		FinalizeTestGeometry(InOutData);
	}

	/** Adds the transfer quads of MakeQuadSurfaceData to a geometry grid (a Transfer body with skin geometry). */
	void AddTransfer(TNotNull<UCharacterTattooBuilderSurfaceData*> InOutData)
	{
		const UCharacterTattooBuilderSurfaceData* Quads = MakeQuadSurfaceData({}, InOutData->Revision);
		InOutData->TransferSourceUVs = Quads->TransferSourceUVs;
		InOutData->TransferTargetUVs = Quads->TransferTargetUVs;
		InOutData->AuthoringTriangleUVs = Quads->AuthoringTriangleUVs;
		InOutData->LayoutRevision = InOutData->MappingRevision = InOutData->Revision;
	}

	/**
	 * Face (Native): a 4 x 4 grid of 5 cm cells, x -10..10. Body m_med (Transfer): the same grid at x -30..-10 with the transfer quads, so
	 * the two meet at x = -10 (the neck seam). Body f_med: a 2 x 2 grid of 10 cm cells (another topology). Seam { Body, Face }.
	 */
	struct FStampFixture
	{
		TStrongObjectPtr<UTexture2D> Art;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Face;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Body;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> OtherBody;
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config;

		FStampFixture()
		{
			Art.Reset(MakeSolidTexture(FColor::Red, 8));
			Face.Reset(MakeGridSurfaceData(4, 4, 5.f, true, TEXT("face-grid")));
			Body.Reset(MakeGridSurfaceData(4, 4, 5.f, true, TEXT("body-grid")));
			Offset(Body.Get(), FVector3f(-20.f, 0.f, 0.f));
			AddTransfer(Body.Get());
			OtherBody.Reset(MakeGridSurfaceData(2, 2, 10.f, false, TEXT("other-body")));
			Offset(OtherBody.Get(), FVector3f(-20.f, 0.f, 0.f));
			AddTransfer(OtherBody.Get());
			Config.Reset(MakeTestConfigWithBodies({ { MMed, Body.Get() }, { FMed, OtherBody.Get() } }, Art.Get(), Face.Get()));
			for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
			{
				ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
			}
		}

		TStrongObjectPtr<UCharacterEditTattooBuilderTool> MakeTool(FName InBody = MMed) const
		{
			TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>());
			FCharacterTattooBuilderToolInitParams Params;
			Params.Config = Config.Get();
			Params.BodyId = InBody;
			Params.ToolName = TEXT("TattooBuilder");
			Tool->Initialize(Params);
			return Tool;
		}
	};

	/** Face triangle 16 corner 0 is (-10, 0, 0): on the neck seam. */
	constexpr int32 SeamTriangle = 16;
	/** Face triangle 18 is near the face centre (cell 1, 2). */
	constexpr int32 FaceCentreTriangle = 18;

#if WITH_EDITOR
	/** A private transaction buffer for the test (as Tool.UndoRedo). */
	class FScopedStampTransactionBuffer
	{
	public:
		FScopedStampTransactionBuffer()
		{
			if (GEditor == nullptr || GEditor->Trans.Get() == nullptr || GEditor->Trans->IsActive() || GIsTransacting)
			{
				return;
			}
			OriginalBuffer.Reset(GEditor->Trans.Get());
			TestBuffer.Reset(NewObject<UTransBuffer>(GetTransientPackage()));
			TestBuffer->SetFlags(RF_Transient);
			TestBuffer->Initialize(16 * 1024 * 1024);
			GEditor->Trans = TestBuffer.Get();
			bInstalled = true;
		}

		~FScopedStampTransactionBuffer()
		{
			if (bInstalled && GEditor != nullptr)
			{
				GEditor->Trans = OriginalBuffer.Get();
			}
		}

		bool IsValid() const
		{
			return bInstalled;
		}

		int32 GetQueueLength() const
		{
			return TestBuffer ? TestBuffer->GetQueueLength() : 0;
		}

	private:
		TStrongObjectPtr<UTransactor> OriginalBuffer;
		TStrongObjectPtr<UTransBuffer> TestBuffer;
		bool bInstalled = false;
	};
#endif

	/** Records what the tool submits and projects. */
	struct FRecorder
	{
		UE::CharacterEditTools::Tattoo::ToolTestHooks::FObserver Observer;
		int32 Projections = 0;
		TArray<FName> LastSurfaces;
		TMap<FName, int32> LastStamps;
		TMap<FName, bool> LastMasked;
		int32 Submits = 0;

		FRecorder()
		{
			Observer.OnProjectionLaunched = [this](TNotNull<const UCharacterEditTattooBuilderTool*>, const FGuid&) { ++Projections; };
			Observer.OnSubmit = [this](TNotNull<const UCharacterEditTattooBuilderTool*>, const FCharacterTattooBuilderCompositeRequest& InRequest)
			{
				++Submits;
				LastSurfaces.Reset();
				LastStamps.Reset();
				LastMasked.Reset();
				for (const FCharacterTattooBuilderSurfaceRequest& Surface : InRequest.Surfaces)
				{
					LastSurfaces.Add(Surface.Surface);
					LastStamps.Add(Surface.Surface, Surface.Stamps.Num());
					LastMasked.Add(Surface.Surface, Surface.SkinMask.IsValid());
				}
				LastSurfaces.Sort(FNameLexicalLess());
			};
		}

		void Reset()
		{
			LastSurfaces.Reset();
			LastStamps.Reset();
			Submits = 0;
		}
	};

	/** Counts recursive FlushRenderingCommands warnings in the log. */
	struct FRecursionWatcher : public FOutputDevice
	{
		std::atomic<int32> Count = 0;
		virtual void Serialize(const TCHAR* InMessage, ELogVerbosity::Type InVerbosity, const FName& InCategory) override
		{
			if (FCString::Strstr(InMessage, TEXT("FlushRenderingCommands called recursively")))
			{
				++Count;
			}
		}
		virtual bool CanBeUsedOnAnyThread() const override
		{
			return true;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolStampsTest, "CharacterCreationTools.TattooBuilder.Tool.Stamps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderToolStampsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::StampToolTests;

	FStampFixture Fixture;
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = Fixture.MakeTool();
	int32 Commits = 0;
	Tool->OnCommitted.AddLambda([&Commits](FConstStructView) { ++Commits; });
	FText Error;
	FText Reason;
	TestTrue(FString::Printf(TEXT("Supported, seam matched (%s)"), *Reason.ToString()), Tool->IsSupported(Reason) && Reason.IsEmpty());

	// AddStamp: config defaults, depth rule, name, selection, active surface, one commit.
	FCharacterTattooBuilderSurfaceAnchor Anchor;
	if (!TestTrue(FString::Printf(TEXT("MakeAnchorFromSurfacePoint (%s)"), *Error.ToString()), Tool->MakeAnchorFromSurfacePoint(FaceSurface, SeamTriangle, FVector(1.0, 0.0, 0.0), Anchor, Error)))
	{
		return false;
	}
	Tool->SetActiveSurface(BodySurface, Error);
	const FGuid Uv = Tool->AddUVLayer(Fixture.Art.Get(), Placement(BodySurface, FVector2D(0.3, 0.5), FVector2D(0.1, 0.1)), false, Error);
	const int32 CommitsBefore = Commits;
	const FGuid Neck = Tool->AddStamp(Fixture.Art.Get(), Anchor, FVector2D(8.0, 10.0), 15.f, 0.f, Error);
	if (!TestTrue(FString::Printf(TEXT("AddStamp (%s)"), *Error.ToString()), Neck.IsValid()))
	{
		return false;
	}
	FCharacterTattooBuilderLayer Layer;
	Tool->GetLayer(Neck, Layer);
	TestEqual(TEXT("Stamps go on top"), Tool->GetLayerIndex(Neck), 1);
	TestTrue(TEXT("A stamp layer"), Layer.Kind == ECharacterTattooBuilderLayerKind::Stamp);
	TestEqual(TEXT("Depth rule clamp(max(w, h) * DepthRatio)"), Layer.Stamp.DepthCm, 3.f, 1e-6f);
	TestEqual(TEXT("Min facing from the config"), Layer.Stamp.MinFacing, Fixture.Config->Limits.DefaultMinFacing);
	TestTrue(TEXT("Scope Skin"), Layer.Stamp.Scope == ECharacterTattooBuilderStampScope::Skin);
	TestEqual(TEXT("Rotation kept"), Layer.Stamp.RotationDegrees, 15.f);
	TestTrue(TEXT("Anchor kept exactly"), Layer.Stamp.Anchor == Anchor);
	TestEqual(TEXT("Name is the artwork asset name"), Layer.Name, Fixture.Art->GetName());
	TestEqual(TEXT("The stamp is selected"), Tool->GetSelectedLayer(), Neck);
	TestEqual(TEXT("The active surface follows the anchor"), Tool->GetActiveSurface(), FaceSurface);
	TestEqual(TEXT("One commit"), Commits, CommitsBefore + 1);
	TestTrue(TEXT("The UV layer is untouched"), Tool->GetLayers()[0].Id == Uv);
	const FGuid Explicit = Tool->AddStamp(Fixture.Art.Get(), Anchor, FVector2D(4.0, 4.0), 0.f, 2.5f, Error);
	TestTrue(TEXT("Explicit depth is kept"), Tool->GetLayer(Explicit, Layer) && Layer.Stamp.DepthCm == 2.5f);
	TestTrue(TEXT("Repeated adds get unique ids"), Explicit.IsValid() && Explicit != Neck);

	// Refusals.
	const FCharacterTattooBuilderState Before = Tool->GetState();
	auto ExpectRefused = [this, &Tool, &Before](const TCHAR* InWhat, bool bInSucceeded, const FText& InError, const TCHAR* InExpected)
	{
		TestFalse(InWhat, bInSucceeded);
		TestTrue(FString::Printf(TEXT("%s: error '%s' mentions '%s'"), InWhat, *InError.ToString(), InExpected), InError.ToString().Contains(InExpected));
		TestTrue(FString::Printf(TEXT("%s: state unchanged"), InWhat), Tool->GetState() == Before);
		TestEqual(FString::Printf(TEXT("%s: GetLastError"), InWhat), Tool->GetLastError().ToString(), InError.ToString());
	};
	ExpectRefused(TEXT("Null artwork"), Tool->AddStamp(nullptr, Anchor, FVector2D(5.0, 5.0), 0.f, 0.f, Error).IsValid(), Error, TEXT("needs an artwork"));
	ExpectRefused(TEXT("Size above the limit"), Tool->AddStamp(Fixture.Art.Get(), Anchor, FVector2D(80.0, 5.0), 0.f, 0.f, Error).IsValid(), Error, TEXT("outside the config limits"));
	FCharacterTattooBuilderSurfaceAnchor Stale = Anchor;
	Stale.SurfaceRevision = TEXT("another-topology");
	ExpectRefused(TEXT("Unresolved anchor"), Tool->AddStamp(Fixture.Art.Get(), Stale, FVector2D(5.0, 5.0), 0.f, 0.f, Error).IsValid(), Error, TEXT("different or changed"));
	ExpectRefused(TEXT("Transform of a UV layer"), Tool->SetStampTransform(Uv, FVector2D(5.0, 5.0), 0.f, 2.f, Error), Error, TEXT("not a stamp"));
	ExpectRefused(TEXT("Depth above the limit"), Tool->SetStampTransform(Neck, FVector2D(5.0, 5.0), 0.f, 40.f, Error), Error, TEXT("outside the config limits"));
	ExpectRefused(TEXT("Anchor of a UV layer"), Tool->SetStampAnchor(Uv, Anchor, Error), Error, TEXT("not a stamp"));
	ExpectRefused(TEXT("Unresolved move"), Tool->SetStampAnchor(Neck, Stale, Error), Error, TEXT("different or changed"));
	Fixture.Config->Limits.MaxLayers = 3;
	ExpectRefused(TEXT("MaxLayers"), Tool->AddStamp(Fixture.Art.Get(), Anchor, FVector2D(5.0, 5.0), 0.f, 0.f, Error).IsValid(), Error, TEXT("maximum of 3"));
	Fixture.Config->Limits.MaxLayers = 64;

	// SetStampTransform keeps the anchor; SetStampAnchor keeps size, rotation and id (prototype draft_transform / cross-region move).
	TestTrue(TEXT("SetStampTransform"), Tool->SetStampTransform(Neck, FVector2D(6.0, 9.0), -20.f, 2.f, Error));
	Tool->GetLayer(Neck, Layer);
	TestTrue(TEXT("Transform applied, anchor unchanged"), Layer.Stamp.SizeCm == FVector2D(6.0, 9.0) && Layer.Stamp.RotationDegrees == -20.f && Layer.Stamp.DepthCm == 2.f && Layer.Stamp.Anchor == Anchor);
	FCharacterTattooBuilderSurfaceAnchor BodyAnchor;
	TestTrue(TEXT("Body anchor"), Tool->MakeAnchorFromSurfacePoint(BodySurface, 5, FVector(1.0 / 3.0), BodyAnchor, Error));
	TestTrue(TEXT("Select the neck stamp"), Tool->SetSelectedLayer(Neck, Error));
	TestTrue(TEXT("SetStampAnchor"), Tool->SetStampAnchor(Neck, BodyAnchor, Error));
	Tool->GetLayer(Neck, Layer);
	TestTrue(TEXT("Moved: same id, size and rotation"), Layer.Stamp.Anchor == BodyAnchor && Layer.Stamp.SizeCm == FVector2D(6.0, 9.0) && Layer.Stamp.RotationDegrees == -20.f);
	TestEqual(TEXT("The active surface follows the moved stamp"), Tool->GetActiveSurface(), BodySurface);
	TestTrue(TEXT("Back on the seam"), Tool->SetStampAnchor(Neck, Anchor, Error));

	// DuplicateLayer keeps the anchor (mixed_recipe.duplicated): no offset, new id.
	const FGuid Copy = Tool->DuplicateLayer(Neck, Error);
	FCharacterTattooBuilderLayer CopyLayer;
	TestTrue(TEXT("Duplicate stamp keeps the anchor"), Copy.IsValid() && Copy != Neck && Tool->GetLayer(Copy, CopyLayer) && CopyLayer.Stamp.Anchor == Anchor);

	// PreviewLayer on a stamp is live (no commit), CancelPreview restores.
	FCharacterTattooBuilderLayer Live = Layer;
	Tool->GetLayer(Neck, Live);
	Live.Stamp.SizeCm = FVector2D(7.0, 7.0);
	const int32 CommitsBeforePreview = Commits;
	TestTrue(FString::Printf(TEXT("PreviewLayer on a stamp (%s)"), *Error.ToString()), Tool->PreviewLayer(Live, Error));
	TestTrue(TEXT("The preview is live only"), Tool->HasUncommittedChanges() && Commits == CommitsBeforePreview);
	Tool->CancelPreview();
	TestFalse(TEXT("CancelPreview"), Tool->HasUncommittedChanges());

	// Composites, assembly check, state round trip.
	TestTrue(TEXT("WaitForIdle"), Tool->WaitForIdle(10.f));
	TestTrue(TEXT("No issues"), Tool->GetLayerIssues().IsEmpty());
	TestTrue(FString::Printf(TEXT("Stamps no longer fail the assembly check (%s)"), *Reason.ToString()), Tool->ValidateForAssembly(Reason));
	for (const FCharacterTattooBuilderSurfaceOutput& Output : Tool->GetOutputs())
	{
		TestTrue(FString::Printf(TEXT("%s has content (the neck stamp reaches it)"), *Output.Surface.ToString()), Output.bHasContent);
	}
	const FCharacterTattooBuilderState Exported = Tool->GetState();
	TestTrue(TEXT("Clear"), Tool->SetState(FCharacterTattooBuilderState(), Error));
	const bool bRestored = Tool->SetState(Exported, Error);
	TestTrue(FString::Printf(TEXT("SetState (%s)"), *Error.ToString()), bRestored);
	TestTrue(TEXT("The state round-trips the stamps and anchors"), Tool->GetState().Layers.Num() == Exported.Layers.Num()
		&& Tool->GetState().Layers[1].Stamp == Exported.Layers[1].Stamp);

	// Another body's topology leaves the Body-anchored stamp unresolved: kept, flagged, not rendered, re-anchorable.
	const FGuid OnBody = Tool->AddStamp(Fixture.Art.Get(), BodyAnchor, FVector2D(4.0, 4.0), 0.f, 0.f, Error);
	TestTrue(TEXT("Body stamp"), OnBody.IsValid());
	TestTrue(TEXT("Other body"), Tool->SetBody(FMed, Error));
	const FCharacterTattooBuilderLayerIssue Issue = Tool->GetLayerIssue(OnBody);
	TestTrue(TEXT("The body stamp is unresolved on another topology"), Issue.Issue == ECharacterTattooBuilderLayerIssueReason::UnresolvedAnchor && Issue.Surface == BodySurface);
	TestTrue(FString::Printf(TEXT("Issue message names the layer (%s)"), *Issue.Message.ToString()), Issue.Message.ToString().Contains(TEXT("is not rendered")));
	TestTrue(TEXT("The face stamp still resolves (face data is the same)"), Tool->GetLayerIssue(Neck).Issue == ECharacterTattooBuilderLayerIssueReason::None);
	TestTrue(TEXT("The layer is kept"), Tool->GetLayerIndex(OnBody) != INDEX_NONE);
	TestFalse(TEXT("The assembly check fails on the unresolved stamp"), Tool->ValidateForAssembly(Reason));
	TestTrue(TEXT("WaitForIdle with an unresolved stamp"), Tool->WaitForIdle(10.f));
	FCharacterTattooBuilderSurfaceAnchor OtherAnchor;
	TestTrue(TEXT("Anchor on the other body"), Tool->MakeAnchorFromSurfacePoint(BodySurface, 1, FVector(1.0 / 3.0), OtherAnchor, Error));
	TestTrue(TEXT("Re-anchor"), Tool->SetStampAnchor(OnBody, OtherAnchor, Error));
	TestTrue(TEXT("Re-anchored stamp resolves"), Tool->GetLayerIssue(OnBody).Issue == ECharacterTattooBuilderLayerIssueReason::None);

	// A failed projection is an issue (kept, not rendered, assembly fails).
	{
		FStampFixture Small;
		Small.Config->Limits.MaxStampTriangles = 1;
		// The triangle budget limits the CPU patch (exact projection, the CPU reference); the GPU projector-depth mode builds no patch.
		Small.Config->Quality.StampProjection = TEXT("CPU");
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Budget = Small.MakeTool();
		FCharacterTattooBuilderSurfaceAnchor FaceAnchor;
		Budget->MakeAnchorFromSurfacePoint(FaceSurface, FaceCentreTriangle, FVector(1.0 / 3.0), FaceAnchor, Error);
		const FGuid Big = Budget->AddStamp(Small.Art.Get(), FaceAnchor, FVector2D(12.0, 12.0), 0.f, 0.f, Error);
		TestTrue(TEXT("WaitForIdle after a failing projection"), Budget->WaitForIdle(10.f));
		const FCharacterTattooBuilderLayerIssue Failed = Budget->GetLayerIssue(Big);
		TestTrue(FString::Printf(TEXT("ProjectionFailed issue (%s)"), *Failed.Message.ToString()), Failed.Issue == ECharacterTattooBuilderLayerIssueReason::ProjectionFailed
			&& Failed.Message.ToString().Contains(TEXT("budget")));
		TestFalse(TEXT("Assembly fails on a failed projection"), Budget->ValidateForAssembly(Reason));
		Budget->Shutdown();
	}

	Tool->Shutdown();
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolStampUndoTest, "CharacterCreationTools.TattooBuilder.Tool.StampUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderToolStampUndoTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::StampToolTests;

	FScopedStampTransactionBuffer Buffer;
	if (!Buffer.IsValid())
	{
		AddWarning(TEXT("Skipped: no editor transaction buffer, or a transaction is already active."));
		return true;
	}
	FStampFixture Fixture;
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = Fixture.MakeTool();
	FText Error;
	FCharacterTattooBuilderSurfaceAnchor Anchor;
	FCharacterTattooBuilderSurfaceAnchor Moved;
	Tool->MakeAnchorFromSurfacePoint(FaceSurface, SeamTriangle, FVector(1.0, 0.0, 0.0), Anchor, Error);
	Tool->MakeAnchorFromSurfacePoint(FaceSurface, FaceCentreTriangle, FVector(1.0 / 3.0), Moved, Error);

	const int32 Queue0 = Buffer.GetQueueLength();
	const FGuid Stamp = Tool->AddStamp(Fixture.Art.Get(), Anchor, FVector2D(8.0, 8.0), 0.f, 0.f, Error);
	TestEqual(TEXT("AddStamp is one entry"), Buffer.GetQueueLength(), Queue0 + 1);
	TestTrue(TEXT("SetStampTransform"), Tool->SetStampTransform(Stamp, FVector2D(5.0, 5.0), 30.f, 2.f, Error));
	TestTrue(TEXT("SetStampAnchor"), Tool->SetStampAnchor(Stamp, Moved, Error));
	TestEqual(TEXT("Three entries"), Buffer.GetQueueLength(), Queue0 + 3);

	FCharacterTattooBuilderLayer Layer;
	TestTrue(TEXT("Undo move"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo restores the anchor"), Tool->GetLayer(Stamp, Layer) && Layer.Stamp.Anchor == Anchor && Layer.Stamp.RotationDegrees == 30.f);
	TestTrue(TEXT("Undo transform"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo restores the transform"), Tool->GetLayer(Stamp, Layer) && Layer.Stamp.SizeCm == FVector2D(8.0, 8.0) && Layer.Stamp.RotationDegrees == 0.f);
	TestTrue(TEXT("Undo add"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo removes the stamp"), Tool->GetLayerIndex(Stamp), INDEX_NONE);
	TestTrue(TEXT("Redo add"), GEditor->RedoTransaction());
	TestTrue(TEXT("Redo brings the stamp back with its anchor"), Tool->GetLayer(Stamp, Layer) && Layer.Stamp.Anchor == Anchor);
	TestTrue(TEXT("WaitForIdle after undo/redo"), Tool->WaitForIdle(10.f));
	TestTrue(TEXT("No issues after redo"), Tool->GetLayerIssues().IsEmpty());
	Tool->Shutdown();
	return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolAnchorsTest, "CharacterCreationTools.TattooBuilder.Tool.Anchors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderToolAnchorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::StampToolTests;

	FStampFixture Fixture;
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = Fixture.MakeTool();
	FText Error;

	// Upright rule on horizontal skin (normal +Z = pole): the projected (1, 0, 0) hint, handedness -1.
	FCharacterTattooBuilderSurfaceAnchor Flat;
	TestTrue(TEXT("Anchor on flat skin"), Tool->MakeAnchorFromSurfacePoint(FaceSurface, 3, FVector(0.2, 0.3, 0.5), Flat, Error));
	TestTrue(TEXT("Pole fallback right = +X"), Flat.Right.Equals(FVector(1, 0, 0), 1e-9));
	TestTrue(TEXT("Normal = interpolated unit normals"), Flat.Normal.Equals(FVector(0, 0, 1), 1e-9));
	TestEqual(TEXT("Handedness -1"), Flat.Right.Cross(Flat.Up).Dot(Flat.Normal), -1.0, 1e-9);
	TestEqual(TEXT("Anchors key on the topology revision (Q2-A)"), Flat.SurfaceRevision, Fixture.Face->TopologyRevision);
	TestTrue(TEXT("Barycentric kept"), Flat.Barycentric == FVector(0.2, 0.3, 0.5) && Flat.Triangle == 3);

	// Upright rule on vertical skin: right = cross(normal, +Z), up = +Z.
	{
		using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
		const FSnapshotFixture Wall({ { TEXT("Wall"), MakeCornerData({ { 0, -10, -10 }, { 0, 10, -10 }, { 0, 10, 10 } }, { { 1, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 } },
			{ { 0, 0 }, { 1, 0 }, { 1, 1 } }) } });
		FCharacterTattooBuilderSurfaceAnchor Upright;
		TestTrue(TEXT("Anchor on a wall"), UE::CharacterEditTools::Tattoo::Anchors::MakeFromSurfacePoint(*Wall.Snapshot, TEXT("Wall"), 0, FVector(1.0 / 3.0), Upright, Error));
		TestTrue(TEXT("Right is horizontal = cross(normal, +Z)"), Upright.Right.Equals(FVector(0, -1, 0), 1e-9));
		TestTrue(TEXT("Up is +Z"), Upright.Up.Equals(FVector(0, 0, 1), 1e-9));
		TestEqual(TEXT("Wall handedness -1"), Upright.Right.Cross(Upright.Up).Dot(Upright.Normal), -1.0, 1e-9);
	}

	// Refusals.
	FCharacterTattooBuilderSurfaceAnchor Unused;
	TestFalse(TEXT("Triangle out of range"), Tool->MakeAnchorFromSurfacePoint(FaceSurface, 999, FVector(1.0 / 3.0), Unused, Error));
	TestFalse(TEXT("Bad barycentric"), Tool->MakeAnchorFromSurfacePoint(FaceSurface, 0, FVector(0.8, 0.8, 0.8), Unused, Error));
	TestFalse(TEXT("Unknown surface"), Tool->MakeAnchorFromSurfacePoint(TEXT("Chest"), 0, FVector(1.0 / 3.0), Unused, Error));

	// MakeAnchorFromUV, Native: the unique UV0 triangle.
	FCharacterTattooBuilderSurfaceAnchor FromUV;
	TestTrue(FString::Printf(TEXT("Face anchor from UV0 (%s)"), *Error.ToString()), Tool->MakeAnchorFromUV(FaceSurface, FVector2D(0.1, 0.1), FromUV, Error));
	TestTrue(TEXT("Face UV anchor is on the face"), FromUV.Surface == FaceSurface && FromUV.SurfaceRevision == Fixture.Face->TopologyRevision);
	{
		// The barycentric reproduces the UV.
		const UCharacterTattooBuilderSurfaceData& Data = *Fixture.Face;
		FVector2D UV = FVector2D::ZeroVector;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			UV += FVector2D(Data.UV0s[Data.Indices[FromUV.Triangle * 3 + Corner]]) * FromUV.Barycentric[Corner];
		}
		TestTrue(TEXT("The anchor's barycentric maps back to the UV"), UV.Equals(FVector2D(0.1, 0.1), 1e-6));
	}
	TestFalse(TEXT("A UV off the skin"), Tool->MakeAnchorFromUV(FaceSurface, FVector2D(0.97, 0.97), Unused, Error));
	TestTrue(FString::Printf(TEXT("Off-skin error (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("not on the skin")));

	// MakeAnchorFromUV, Transfer: TattooUV -> the body's UV0 through the transfer triangles -> body triangle.
	FCharacterTattooBuilderSurfaceAnchor FromTattooUV;
	TestTrue(FString::Printf(TEXT("Body anchor from TattooUV (%s)"), *Error.ToString()), Tool->MakeAnchorFromUV(BodySurface, FVector2D(0.3, 0.5), FromTattooUV, Error));
	TestTrue(TEXT("Body UV anchor is on the body"), FromTattooUV.Surface == BodySurface && FromTattooUV.SurfaceRevision == Fixture.Body->TopologyRevision);
	TestFalse(TEXT("A TattooUV outside the layout"), Tool->MakeAnchorFromUV(BodySurface, FVector2D(0.95, 0.05), Unused, Error));
	Fixture.Body->AmbiguousTargetRegions.Add(FBox2f(FVector2f(0.6f, 0.6f), FVector2f(0.7f, 0.7f)));
	TestFalse(TEXT("An ambiguous TattooUV region is an error"), Tool->MakeAnchorFromUV(BodySurface, FVector2D(0.65, 0.65), Unused, Error));
	TestTrue(FString::Printf(TEXT("Ambiguous error (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("ambiguous")));
	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolConvertLayerTest, "CharacterCreationTools.TattooBuilder.Tool.ConvertLayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderToolConvertLayerTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::StampToolTests;

	FStampFixture Fixture;
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = Fixture.MakeTool();
	FText Error;

	// Face grid: 5 cm cells, UV 0.225 per cell = 22.2 cm per UV unit, isotropic; the UV seam is at u 0.45..0.5.
	constexpr double CmPerUV = 5.0 / 0.225;
	FCharacterTattooBuilderUVPlacement UVPlacement = Placement(FaceSurface, FVector2D(0.25, 0.4), FVector2D(0.1, 0.05));
	UVPlacement.RotationDegrees = 30.f;
	const FGuid Id = Tool->AddUVLayer(Fixture.Art.Get(), UVPlacement, false, Error);
	if (!TestTrue(FString::Printf(TEXT("AddUVLayer (%s)"), *Error.ToString()), Id.IsValid()))
	{
		return false;
	}
	FCharacterTattooBuilderLayer Original;
	Tool->GetLayer(Id, Original);

	TestTrue(TEXT("Same kind is a no-op"), Tool->ConvertLayer(Id, ECharacterTattooBuilderLayerKind::UV, Error));

	// UV -> stamp: anchored at the centre, the skin size of the UV rectangle.
	if (!TestTrue(FString::Printf(TEXT("UV -> stamp (%s)"), *Error.ToString()), Tool->ConvertLayer(Id, ECharacterTattooBuilderLayerKind::Stamp, Error)))
	{
		return false;
	}
	FCharacterTattooBuilderLayer Stamp;
	Tool->GetLayer(Id, Stamp);
	TestTrue(TEXT("Now a stamp"), Stamp.Kind == ECharacterTattooBuilderLayerKind::Stamp);
	TestEqual(TEXT("Stack position kept"), Tool->GetLayerIndex(Id), 0);
	TestTrue(TEXT("Name, artwork, opacity kept"), Stamp.Name == Original.Name && Stamp.Artwork == Original.Artwork && Stamp.Opacity == Original.Opacity);
	TestTrue(TEXT("Anchored on the face"), Stamp.Stamp.Anchor.Surface == FaceSurface);
	TestTrue(FString::Printf(TEXT("Skin size of the UV rectangle (%s)"), *Stamp.Stamp.SizeCm.ToString()),
		Stamp.Stamp.SizeCm.Equals(FVector2D(0.1, 0.05) * CmPerUV, 1e-2));
	TestTrue(TEXT("Depth from the rule"), Stamp.Stamp.DepthCm >= Fixture.Config->Limits.DepthClampCm.X && Stamp.Stamp.DepthCm <= Fixture.Config->Limits.DepthClampCm.Y);
	TestEqual(TEXT("Min facing from the config"), Stamp.Stamp.MinFacing, Fixture.Config->Limits.DefaultMinFacing);

	// Stamp -> UV: back to the same rectangle.
	if (!TestTrue(FString::Printf(TEXT("Stamp -> UV (%s)"), *Error.ToString()), Tool->ConvertLayer(Id, ECharacterTattooBuilderLayerKind::UV, Error)))
	{
		return false;
	}
	FCharacterTattooBuilderLayer RoundTrip;
	Tool->GetLayer(Id, RoundTrip);
	TestTrue(TEXT("UV again"), RoundTrip.Kind == ECharacterTattooBuilderLayerKind::UV && RoundTrip.UV.Surface == FaceSurface);
	TestTrue(FString::Printf(TEXT("Centre round-trips (%s)"), *RoundTrip.UV.Center.ToString()), RoundTrip.UV.Center.Equals(Original.UV.Center, 1e-4));
	TestTrue(FString::Printf(TEXT("Size round-trips (%s)"), *RoundTrip.UV.Size.ToString()), RoundTrip.UV.Size.Equals(Original.UV.Size, 1e-4));
	const double DeltaDegrees = FMath::UnwindDegrees(double(RoundTrip.UV.RotationDegrees) - double(Original.UV.RotationDegrees));
	TestTrue(FString::Printf(TEXT("Rotation round-trips (%f)"), RoundTrip.UV.RotationDegrees), FMath::Abs(DeltaDegrees) < 1e-2);

	// SetLayer still refuses a kind change; an off-skin centre can't become a stamp.
	FCharacterTattooBuilderLayer Flipped = RoundTrip;
	Flipped.Kind = ECharacterTattooBuilderLayerKind::Stamp;
	TestFalse(TEXT("SetLayer refuses a kind change"), Tool->SetLayer(Flipped, Error));
	FCharacterTattooBuilderUVPlacement OffSkin = Placement(FaceSurface, FVector2D(0.97, 0.97), FVector2D(0.02, 0.02));
	const FGuid OffId = Tool->AddUVLayer(Fixture.Art.Get(), OffSkin, false, Error);
	TestFalse(TEXT("Off-skin UV layer can't become a stamp"), OffId.IsValid() && Tool->ConvertLayer(OffId, ECharacterTattooBuilderLayerKind::Stamp, Error));
	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolLiveGeometryTest, "CharacterCreationTools.TattooBuilder.Tool.LiveGeometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderToolLiveGeometryTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::StampToolTests;

	FStampFixture Fixture;
	FRecorder Recorder;
	bool bCaptureMatches = true;
	Recorder.Observer.CaptureLiveGeometry = [&bCaptureMatches](TNotNull<const USkeletalMesh*>, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, TArray<FVector3f>& OutPositions,
		TArray<FVector3f>& OutNormals, FText& OutError)
	{
		if (!bCaptureMatches)
		{
			OutError = FText::FromString(TEXT("the mesh's LOD0 section has another vertex count"));
			return false;
		}
		// A "sculpted" face: every vertex 0.5 cm forward.
		OutPositions = InData->Positions;
		for (FVector3f& Position : OutPositions)
		{
			Position.Z += 0.5f;
		}
		OutNormals = InData->Normals;
		return true;
	};
	UE::CharacterEditTools::Tattoo::ToolTestHooks::FScopedObserver Scope(Recorder.Observer);

	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = Fixture.MakeTool();
	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient));
	FText Error;
	FCharacterTattooBuilderSurfaceAnchor Anchor;
	Tool->MakeAnchorFromSurfacePoint(FaceSurface, FaceCentreTriangle, FVector(1.0 / 3.0), Anchor, Error);
	const FGuid Stamp = Tool->AddStamp(Fixture.Art.Get(), Anchor, FVector2D(4.0, 4.0), 0.f, 0.f, Error);
	TestTrue(TEXT("WaitForIdle (reference)"), Tool->WaitForIdle(10.f));
	TestEqual(TEXT("One projection on the reference geometry"), Recorder.Projections, 1);

	// Matching topology: live positions are used, the anchor still resolves (topology revision), the stamp re-projects.
	TestTrue(TEXT("SetSurfaceMesh (matching)"), Tool->SetSurfaceMesh(FaceSurface, Mesh.Get(), Error));
	TestTrue(FString::Printf(TEXT("No warning for a matching mesh (%s)"), *Error.ToString()), Error.IsEmpty());
	TestTrue(TEXT("The stamp still resolves on the sculpted face"), Tool->GetLayerIssue(Stamp).Issue == ECharacterTattooBuilderLayerIssueReason::None);
	TestTrue(TEXT("WaitForIdle (live)"), Tool->WaitForIdle(10.f));
	TestEqual(TEXT("Live geometry re-projects the stamp"), Recorder.Projections, 2);
	FText Reason;
	Tool->IsSupported(Reason);
	TestFalse(TEXT("No fallback reason"), Reason.ToString().Contains(TEXT("reference skin")));

	// Mismatch: reference positions, a warning in OutError and IsSupported's reason.
	bCaptureMatches = false;
	TestTrue(TEXT("SetSurfaceMesh (mismatch) still succeeds"), Tool->SetSurfaceMesh(FaceSurface, Mesh.Get(), Error));
	TestTrue(FString::Printf(TEXT("Fallback warning (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("reference skin")));
	Tool->IsSupported(Reason);
	TestTrue(FString::Printf(TEXT("IsSupported mentions the fallback (%s)"), *Reason.ToString()), Reason.ToString().Contains(TEXT("reference skin")));
	TestTrue(TEXT("WaitForIdle (fallback)"), Tool->WaitForIdle(10.f));
	TestTrue(TEXT("The stamp renders on the reference geometry"), Tool->GetLayerIssue(Stamp).Issue == ECharacterTattooBuilderLayerIssueReason::None);

	// Null detaches.
	TestTrue(TEXT("SetSurfaceMesh(null)"), Tool->SetSurfaceMesh(FaceSurface, nullptr, Error) && Error.IsEmpty());
	TestFalse(TEXT("Unknown surface"), Tool->SetSurfaceMesh(TEXT("Chest"), Mesh.Get(), Error));
	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolStampCacheTest, "CharacterCreationTools.TattooBuilder.Tool.StampCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderToolStampCacheTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::StampToolTests;

	FStampFixture Fixture;
	FRecorder Recorder;
	UE::CharacterEditTools::Tattoo::ToolTestHooks::FScopedObserver Scope(Recorder.Observer);
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = Fixture.MakeTool();
	TestTrue(TEXT("Initial WaitForIdle"), Tool->WaitForIdle(10.f));
	FText Error;
	const TArray<FName> Both = { BodySurface, FaceSurface };
	const TArray<FName> FaceOnly = { FaceSurface };

	// test_skin_routing.one_projection_routes_one_stamp_into_both_ordered_outputs.
	FCharacterTattooBuilderSurfaceAnchor Anchor;
	Tool->MakeAnchorFromSurfacePoint(FaceSurface, SeamTriangle, FVector(1.0, 0.0, 0.0), Anchor, Error);
	const double StartSeconds = FPlatformTime::Seconds();
	const FGuid Stamp = Tool->AddStamp(Fixture.Art.Get(), Anchor, FVector2D(8.0, 8.0), 0.f, 0.f, Error);
	const double AddMs = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
	TestTrue(TEXT("The projection runs off the game thread (busy until it lands)"), Tool->IsBusy());
	TestTrue(TEXT("WaitForIdle"), Tool->WaitForIdle(10.f));
	TestEqual(TEXT("One projection"), Recorder.Projections, 1);
	TestEqual(TEXT("Both surfaces composited"), Recorder.LastSurfaces, Both);
	TestTrue(TEXT("One stamp contribution per surface"), Recorder.LastStamps.FindRef(BodySurface) == 1 && Recorder.LastStamps.FindRef(FaceSurface) == 1);
	TestTrue(TEXT("Skin masks are sent for surfaces with geometry"), Recorder.LastMasked.FindRef(BodySurface) && Recorder.LastMasked.FindRef(FaceSurface));
	AddInfo(FString::Printf(TEXT("AddStamp game-thread cost %.2f ms (projection async)"), AddMs));

	// test_skin_routing.opacity_reuses_geometry_and_dirties_affected_regions.
	TestTrue(TEXT("Opacity"), Tool->SetLayerOpacity(Stamp, 0.5f, Error) && Tool->WaitForIdle(10.f));
	TestEqual(TEXT("Opacity reuses the projection"), Recorder.Projections, 1);
	TestEqual(TEXT("Opacity dirties both surfaces"), Recorder.LastSurfaces, Both);

	// name_ratio_and_identical_snapshot_schedule_no_output.
	TestTrue(TEXT("Rename"), Tool->RenameLayer(Stamp, TEXT("Neck"), Error) && Tool->SetAspectLocked(Stamp, false, Error) && Tool->WaitForIdle(10.f));
	TestEqual(TEXT("Name and ratio lock recomposite nothing"), Recorder.LastSurfaces, TArray<FName>());
	Tool->RequestUpdate();
	TestTrue(TEXT("Identical state"), Tool->WaitForIdle(10.f));
	TestEqual(TEXT("An identical state recomposites nothing"), Recorder.LastSurfaces, TArray<FName>());

	// face_uv_needs_no_projection / uv_edit_only_dirties_its_region.
	const FGuid FaceUV = Tool->AddUVLayer(Fixture.Art.Get(), Placement(FaceSurface, FVector2D(0.7, 0.7), FVector2D(0.1, 0.1)), false, Error);
	TestTrue(TEXT("Face UV"), FaceUV.IsValid() && Tool->WaitForIdle(10.f));
	TestEqual(TEXT("A Face UV layer needs no projection"), Recorder.Projections, 1);
	TestEqual(TEXT("A Face UV edit dirties the face only"), Recorder.LastSurfaces, FaceOnly);

	// reordering_only_recomposes_regions_whose_order_changed: the face UV goes below the stamp (face order changes, body's doesn't).
	TestTrue(TEXT("Reorder"), Tool->MoveLayer(FaceUV, 0, Error) && Tool->WaitForIdle(10.f));
	TestEqual(TEXT("Reordering recomposites only the surface whose order changed"), Recorder.LastSurfaces, FaceOnly);

	// delete_hide_and_zero_opacity_clear_old_coverage + hidden stamps never enter or poison the cache.
	TestTrue(TEXT("Hide"), Tool->SetLayerVisible(Stamp, false, Error) && Tool->WaitForIdle(10.f));
	TestEqual(TEXT("Hiding clears both surfaces"), Recorder.LastSurfaces, Both);
	TestTrue(TEXT("Hidden stamps contribute nothing"), Recorder.LastStamps.FindRef(BodySurface) == 0 && Recorder.LastStamps.FindRef(FaceSurface) == 0);
	TestTrue(TEXT("Show"), Tool->SetLayerVisible(Stamp, true, Error) && Tool->WaitForIdle(10.f));
	TestEqual(TEXT("Showing again reuses the projection"), Recorder.Projections, 1);

	// move_wholly_to_face_clears_old_body_pixels.
	FCharacterTattooBuilderSurfaceAnchor Centre;
	Tool->MakeAnchorFromSurfacePoint(FaceSurface, FaceCentreTriangle, FVector(1.0 / 3.0), Centre, Error);
	TestTrue(TEXT("Move to the face centre"), Tool->SetStampAnchor(Stamp, Centre, Error) && Tool->SetStampTransform(Stamp, FVector2D(2.0, 2.0), 0.f, 1.f, Error));
	TestTrue(TEXT("WaitForIdle after the move"), Tool->WaitForIdle(10.f));
	TestEqual(TEXT("The moved stamp is projected once"), Recorder.Projections, 2);
	TestTrue(TEXT("The body lost the stamp"), Recorder.LastStamps.FindRef(BodySurface) == 0 || !Recorder.LastSurfaces.Contains(BodySurface));

	// Latest wins: two quick edits of one stamp, only the last projection lands.
	TestTrue(TEXT("Edit 1"), Tool->SetStampTransform(Stamp, FVector2D(3.0, 3.0), 0.f, 1.f, Error));
	Tool->RequestUpdate();
	TestTrue(TEXT("Edit 2"), Tool->SetStampTransform(Stamp, FVector2D(3.5, 3.5), 0.f, 1.f, Error));
	Tool->RequestUpdate();
	TestTrue(TEXT("WaitForIdle after quick edits"), Tool->WaitForIdle(10.f));
	TestFalse(TEXT("Idle"), Tool->IsBusy());
	TestTrue(TEXT("The last edit renders"), Recorder.LastStamps.FindRef(FaceSurface) == 1);

	// A new snapshot (body change) re-projects; the projection cache is per snapshot.
	const int32 ProjectionsBeforeBody = Recorder.Projections;
	TestTrue(TEXT("Other body"), Tool->SetBody(FMed, Error) && Tool->WaitForIdle(10.f));
	TestEqual(TEXT("A new snapshot re-projects the face stamp"), Recorder.Projections, ProjectionsBeforeBody + 1);
	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolStampCacheOverflowTest, "CharacterCreationTools.TattooBuilder.Tool.StampCacheOverflow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderToolStampCacheOverflowTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::StampToolTests;

	// More contributing stamps than the projection cache holds: the stack's projections stay pinned, so every stamp composites
	// and nothing re-projects (the bounded cache alone used to evict them and re-project forever).
	FStampFixture Fixture;
	Fixture.Config->Quality.ProjectionCacheEntries = 1;
	FRecorder Recorder;
	UE::CharacterEditTools::Tattoo::ToolTestHooks::FScopedObserver Scope(Recorder.Observer);
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = Fixture.MakeTool();
	TestTrue(TEXT("Initial WaitForIdle"), Tool->WaitForIdle(10.f));
	FText Error;
	FCharacterTattooBuilderSurfaceAnchor Centre;
	Tool->MakeAnchorFromSurfacePoint(FaceSurface, FaceCentreTriangle, FVector(1.0 / 3.0), Centre, Error);

	constexpr int32 NumStamps = 3;
	TArray<FGuid> Stamps;
	for (int32 Index = 0; Index < NumStamps; ++Index)
	{
		Stamps.Add(Tool->AddStamp(Fixture.Art.Get(), Centre, FVector2D(2.0 + Index, 2.0 + Index), 0.f, 0.f, Error));
		TestTrue(FString::Printf(TEXT("Stamp %d added (%s)"), Index, *Error.ToString()), Stamps.Last().IsValid());
	}
	TestTrue(TEXT("WaitForIdle settles with more stamps than cache entries"), Tool->WaitForIdle(10.f));
	TestFalse(TEXT("Idle"), Tool->IsBusy());
	TestEqual(TEXT("One projection per stamp"), Recorder.Projections, NumStamps);
	TestEqual(TEXT("Every stamp composites on the face"), Recorder.LastStamps.FindRef(FaceSurface), NumStamps);

	TestTrue(TEXT("Opacity"), Tool->SetLayerOpacity(Stamps[0], 0.5f, Error) && Tool->WaitForIdle(10.f));
	TestEqual(TEXT("An edit that keeps the geometry re-projects nothing"), Recorder.Projections, NumStamps);
	TestEqual(TEXT("Every stamp still composites"), Recorder.LastStamps.FindRef(FaceSurface), NumStamps);
	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolReentrancyTest, "CharacterCreationTools.TattooBuilder.Tool.WaitForIdleReentrant",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderToolReentrancyTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::StampToolTests;

	// None of it flushes recursively (a completion pumped inside the tool's flush used to call WaitForIdle from there).
	FRecursionWatcher Watcher;
	GLog->AddOutputDevice(&Watcher);
	ON_SCOPE_EXIT
	{
		GLog->RemoveOutputDevice(&Watcher);
	};

	// WaitForIdle / GenerateOutputs from an OnOutputsUpdated handler, and from a game-thread task, without pumping the task graph.
	FStampFixture Fixture;
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = Fixture.MakeTool();
	FText Error;
	int32 Nested = 0;
	bool bInHandler = false;
	Tool->OnOutputsUpdatedNative.AddLambda([&](int64)
	{
		if (bInHandler)
		{
			return;
		}
		TGuardValue<bool> Guard(bInHandler, true);
		++Nested;
		Tool->WaitForIdle(2.f);
		TArray<FCharacterTattooBuilderSurfaceOutput> Generated;
		FText GenerateError;
		Tool->GenerateOutputs(64, GetTransientPackage(), Generated, GenerateError);
	});
	TestTrue(TEXT("UV layer"), Tool->AddUVLayer(Fixture.Art.Get(), Placement(FaceSurface, FVector2D(0.5, 0.5), FVector2D(0.2, 0.2)), false, Error).IsValid());
	TestTrue(TEXT("WaitForIdle"), Tool->WaitForIdle(10.f));
	TestTrue(TEXT("The handler ran WaitForIdle and GenerateOutputs"), Nested > 0);

	// Pumping the game thread from WaitForIdle would hit the task graph's recursion verify inside a game-thread task.
	if (FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread))
	{
		AddInfo(TEXT("The test already runs inside game-thread task processing; the task case is skipped."));
	}
	else
	{
		bool bTaskRan = false;
		AsyncTask(ENamedThreads::GameThread, [&]()
		{
			Tool->SetLayerOpacity(Tool->GetLayers()[0].Id, 0.5f, Error);
			Tool->WaitForIdle(5.f);
			bTaskRan = true;
		});
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		TestTrue(TEXT("WaitForIdle inside a game-thread task completes"), bTaskRan && !Tool->IsBusy());
	}
	Tool->Shutdown();
	TestEqual(TEXT("No recursive FlushRenderingCommands (review M14)"), Watcher.Count.load(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolBatchFrameTest, "CharacterCreationTools.TattooBuilder.Tool.BatchAcrossFrames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderToolBatchFrameTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::StampToolTests;

	// A batch left open past its frame is committed by Tick with a script error.
	FStampFixture Fixture;
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = Fixture.MakeTool();
	FText Error;
	const FGuid Layer = Tool->AddUVLayer(Fixture.Art.Get(), Placement(FaceSurface, FVector2D(0.5, 0.5), FVector2D(0.2, 0.2)), false, Error);
	int32 Commits = 0;
	Tool->OnCommitted.AddLambda([&Commits](FConstStructView) { ++Commits; });
	Tool->BeginEdit(FText::FromString(TEXT("Script batch")));
	Tool->SetLayerOpacity(Layer, 0.3f, Error);
	TestTrue(TEXT("Ticking while a batch is open"), Tool->IsTickable());
	Tool->Tick(0.f);
	TestEqual(TEXT("A batch within its frame stays open"), Commits, 0);

	AddExpectedError(TEXT("was not closed by EndEdit"), EAutomationExpectedErrorFlags::Contains, 0);
	++GFrameCounter;
	Tool->Tick(0.f);
	TestEqual(TEXT("The stale batch is committed once"), Commits, 1);
	TestTrue(TEXT("The committed state has the batch edit"), Tool->GetState().Layers[0].Opacity == 0.3f && !Tool->HasUncommittedChanges());
	Tool->BeginEdit(FText::GetEmpty());
	Tool->EndEdit();
	TestEqual(TEXT("Batches work again"), Commits, 1);
	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolPreviewIsolationTest, "CharacterCreationTools.TattooBuilder.Tool.PreviewIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderToolPreviewIsolationTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::StampToolTests;

	// A committing setter on one layer does not commit another layer's live preview.
	FStampFixture Fixture;
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = Fixture.MakeTool();
	FText Error;
	const FGuid A = Tool->AddUVLayer(Fixture.Art.Get(), Placement(FaceSurface, FVector2D(0.3, 0.3), FVector2D(0.2, 0.2)), false, Error);
	const FGuid B = Tool->AddUVLayer(Fixture.Art.Get(), Placement(FaceSurface, FVector2D(0.6, 0.6), FVector2D(0.2, 0.2)), false, Error);
	FCharacterTattooBuilderLayer Dragged;
	Tool->GetLayer(A, Dragged);
	const FCharacterTattooBuilderLayer Original = Dragged;
	Dragged.UV.Center = FVector2D(0.4, 0.3);
	TestTrue(TEXT("Preview A"), Tool->PreviewLayer(Dragged, Error));
	TestTrue(TEXT("Commit an edit of B"), Tool->SetLayerOpacity(B, 0.5f, Error));
	FCharacterTattooBuilderLayer Committed;
	TestTrue(TEXT("B's edit is committed"), Tool->GetState().FindLayer(B) && Tool->GetState().FindLayer(B)->Opacity == 0.5f);
	TestTrue(TEXT("A's preview is not committed"), *Tool->GetState().FindLayer(A) == Original);
	TestTrue(TEXT("A's preview is still live"), Tool->GetLayer(A, Committed) && Committed == Dragged && Tool->HasUncommittedChanges());
	Tool->CancelPreview();
	TestTrue(TEXT("CancelPreview restores A and keeps B"), Tool->GetLayer(A, Committed) && Committed == Original && Tool->GetLayers()[1].Opacity == 0.5f);
	Tool->Shutdown();
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolStampInputsStayCachedTest, "CharacterCreationTools.TattooBuilder.Tool.StampInputsStayCached",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

/**
 * GPU-mode stamp inputs stay the same objects across updates, so the GPU compositor uploads them once: UV-layer previews next to a
 * GPU stamp upload nothing (stamp surface geometry and connected-triangle list pinned), a stamp move uploads at most its new
 * projection (occluders + triangle list), and a new projection with the same occluder triangles shares the uploaded occluders.
 */
bool FCharacterTattooBuilderToolStampInputsStayCachedTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::StampToolTests;

	if (!IsTattooGPURequired())
	{
		return SkipOrFailWithoutTattooGPU(*this, TEXT("Tool.StampInputsStayCached"));
	}
	FStampFixture Fixture;
	Fixture.Config->Quality.StampProjection = TEXT("GPU");
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = Fixture.MakeTool();
	FText Error;
	if (!TestTrue(FString::Printf(TEXT("GPU compositor (%s)"), *Error.ToString()), Tool->SetCompositorBackend(ECharacterTattooBuilderBackend::GPU, Error)))
	{
		return false;
	}
	// Body cells 0-1 of each row (x -30..-20, triangles 2 per cell, row-major): a 4 cm stamp there stays on Body, away from the neck seam
	// at x = -10, so each projection has one triangle list.
	const int32 AnchorTriangles[] = { 3, 8, 10, 16, 18, 2 };
	FCharacterTattooBuilderSurfaceAnchor Anchor;
	if (!TestTrue(FString::Printf(TEXT("Body anchor (%s)"), *Error.ToString()), Tool->MakeAnchorFromSurfacePoint(BodySurface, AnchorTriangles[0], FVector(1.0 / 3.0), Anchor, Error)))
	{
		return false;
	}
	const FGuid Stamp = Tool->AddStamp(Fixture.Art.Get(), Anchor, FVector2D(4.0, 4.0), 0.f, 0.f, Error);
	Tool->SetActiveSurface(BodySurface, Error);
	const FGuid Uv = Tool->AddUVLayer(Fixture.Art.Get(), Placement(BodySurface, FVector2D(0.3, 0.5), FVector2D(0.1, 0.1)), false, Error);
	if (!TestTrue(TEXT("A GPU stamp and a UV layer on Body"), Stamp.IsValid() && Uv.IsValid()) || !TestTrue(TEXT("Settled"), Tool->WaitForIdle(30.f)))
	{
		return false;
	}
	const FCharacterTattooBuilderResourceCounters Settled = Tool->GetResourceCounters();
	TestTrue(FString::Printf(TEXT("The first update uploaded the stamp inputs (%llu buffers)"), Settled.BufferUploads), Settled.BufferUploads >= 3);

	// 30 UV-layer previews: the stamp's projection, geometry and triangle list do not change, so nothing is uploaded.
	FCharacterTattooBuilderLayer UvLayer;
	Tool->GetLayer(Uv, UvLayer);
	for (int32 Move = 0; Move < 30; ++Move)
	{
		UvLayer.UV.Center.X += 0.002;
		Tool->PreviewLayer(UvLayer, Error);
		Tool->WaitForIdle(30.f);
	}
	const FCharacterTattooBuilderResourceCounters AfterUv = Tool->GetResourceCounters();
	TestEqual(TEXT("30 UV-layer previews next to a GPU stamp upload no buffer"), AfterUv.BufferUploads - Settled.BufferUploads, uint64(0));

	// 5 stamp moves: a new projection each, so at most its occluders and triangle list (the surface geometry stays pinned).
	FCharacterTattooBuilderLayer StampLayer;
	Tool->GetLayer(Stamp, StampLayer);
	uint64 Previous = AfterUv.BufferUploads;
	for (int32 Move = 0; Move < 5; ++Move)
	{
		FCharacterTattooBuilderSurfaceAnchor Next;
		if (!Tool->MakeAnchorFromSurfacePoint(BodySurface, AnchorTriangles[Move + 1], FVector(1.0 / 3.0), Next, Error))
		{
			AddError(FString::Printf(TEXT("Anchor %d: %s"), Move, *Error.ToString()));
			break;
		}
		StampLayer.Stamp.Anchor = Next;
		Tool->PreviewLayer(StampLayer, Error);
		Tool->WaitForIdle(30.f);
		const uint64 Now = Tool->GetResourceCounters().BufferUploads;
		TestTrue(FString::Printf(TEXT("Stamp move %d uploads <= 2 buffers (%llu)"), Move, Now - Previous), Now - Previous <= 2);
		Previous = Now;
	}

	// A new projection with the same occluder triangles (a deeper box on the flat grid clips the same faces) shares the occluders.
	const FCharacterTattooBuilderResourceCounters BeforeDepth = Tool->GetResourceCounters();
	StampLayer.Stamp.DepthCm = FMath::Clamp(StampLayer.Stamp.DepthCm + 0.5f, Fixture.Config->Limits.StampDepthRangeCm.X, Fixture.Config->Limits.StampDepthRangeCm.Y);
	Tool->PreviewLayer(StampLayer, Error);
	Tool->WaitForIdle(30.f);
	const FCharacterTattooBuilderResourceCounters AfterDepth = Tool->GetResourceCounters();
	TestEqual(TEXT("A new projection with the same occluder triangles shares the occluders"), AfterDepth.OccludersShared - BeforeDepth.OccludersShared, uint64(1));
	TestTrue(FString::Printf(TEXT("... and uploads only its triangle list (%llu buffers)"), AfterDepth.BufferUploads - BeforeDepth.BufferUploads),
		AfterDepth.BufferUploads - BeforeDepth.BufferUploads <= 1);
	Tool->Shutdown();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderTestUtils.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderLayerIssues.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Editor/TransBuffer.h"
#endif

/**
 * Ambiguous-overlap guard (prototype reference.validate_recipe): a visible, non-zero-opacity UV layer of a Transfer
 * surface whose rotated-rect AABB touches an ambiguous region of the current body's surface data is kept, flagged, left out of that
 * surface's composite and refused by ValidateForAssembly. Edits are never refused for it.
 */
namespace UE::CharacterEditTools::Tattoo::Tests::LayerIssuesTests
{
	/** The prototype message (reference.validate_recipe); the native text prefixes the layer. */
	const TCHAR* const PrototypeMessage = TEXT("Tattoo footprint touches an ambiguous foot UV overlap; move or resize the layer.");

	FCharacterTattooBuilderUVPlacement Placement(const FVector2D& InCenter, const FVector2D& InSize, float InRotation = 0.f)
	{
		FCharacterTattooBuilderUVPlacement Result;
		Result.Surface = BodySurface;
		Result.Center = InCenter;
		Result.Size = InSize;
		Result.RotationDegrees = InRotation;
		return Result;
	}

	const FCharacterTattooBuilderSurfaceOutput* FindOutput(const TArray<FCharacterTattooBuilderSurfaceOutput>& InOutputs, FName InSurface)
	{
		return InOutputs.FindByPredicate([InSurface](const FCharacterTattooBuilderSurfaceOutput& InCandidate) { return InCandidate.Surface == InSurface; });
	}

#if WITH_EDITOR
	/** A private transaction buffer, so the undo in the test can't touch the editor's history. */
	class FScopedTestTransactionBuffer
	{
	public:
		FScopedTestTransactionBuffer()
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

		~FScopedTestTransactionBuffer()
		{
			if (bInstalled && GEditor != nullptr)
			{
				GEditor->Trans = OriginalBuffer.Get();
			}
		}

		bool IsValid() const { return bInstalled; }

	private:
		TStrongObjectPtr<UTransactor> OriginalBuffer;
		TStrongObjectPtr<UTransBuffer> TestBuffer;
		bool bInstalled = false;
	};
#endif
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderLayerIssuesTouchesRegionTest, "CharacterCreationTools.TattooBuilder.LayerIssues.TouchesRegion",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderLayerIssuesTouchesRegionTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo;
	using namespace UE::CharacterEditTools::Tattoo::Tests::LayerIssuesTests;

	// Binary-exact values, so the inclusive comparison is tested exactly. A 0.25 x 0.125 layer at (0.5, 0.5): u in [0.375, 0.625],
	// v in [0.4375, 0.5625].
	const FCharacterTattooBuilderUVPlacement Layer = Placement(FVector2D(0.5, 0.5), FVector2D(0.25, 0.125));
	TestTrue(TEXT("Region touching the right edge (u = 0.625) is touched"), TouchesRegion(Layer, FBox2f(FVector2f(0.625f, 0.0f), FVector2f(0.75f, 1.0f))));
	TestFalse(TEXT("Region just right of the edge is not"), TouchesRegion(Layer, FBox2f(FVector2f(0.6251f, 0.0f), FVector2f(0.75f, 1.0f))));
	TestTrue(TEXT("Region touching the left edge (u = 0.375) is touched"), TouchesRegion(Layer, FBox2f(FVector2f(0.25f, 0.0f), FVector2f(0.375f, 1.0f))));
	TestTrue(TEXT("Region touching the bottom edge (v = 0.5625) is touched"), TouchesRegion(Layer, FBox2f(FVector2f(0.0f, 0.5625f), FVector2f(1.0f, 0.75f))));
	TestFalse(TEXT("Region just below is not"), TouchesRegion(Layer, FBox2f(FVector2f(0.0f, 0.5626f), FVector2f(1.0f, 0.75f))));
	TestTrue(TEXT("A region inside the layer is touched"), TouchesRegion(Layer, FBox2f(FVector2f(0.49f, 0.49f), FVector2f(0.51f, 0.51f))));
	TestTrue(TEXT("A region containing the layer is touched"), TouchesRegion(Layer, FBox2f(FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f))));

	// Rotation 90: the extents swap (u in [0.4375, 0.5625], v in [0.375, 0.625]).
	const FCharacterTattooBuilderUVPlacement Rotated = Placement(FVector2D(0.5, 0.5), FVector2D(0.25, 0.125), 90.f);
	TestFalse(TEXT("Rotated 90: u = 0.58 is outside"), TouchesRegion(Rotated, FBox2f(FVector2f(0.58f, 0.0f), FVector2f(0.75f, 1.0f))));
	TestTrue(TEXT("Rotated 90: v = 0.62 is inside"), TouchesRegion(Rotated, FBox2f(FVector2f(0.0f, 0.62f), FVector2f(1.0f, 0.75f))));

	// Rotation 45: rx = ry = (cos45 * 0.25 + sin45 * 0.125) / 2 = 0.132583 (the AABB of the rotated rect, as the prototype tests).
	const FCharacterTattooBuilderUVPlacement Diagonal = Placement(FVector2D(0.5, 0.5), FVector2D(0.25, 0.125), 45.f);
	TestTrue(TEXT("Rotated 45: u = 0.632 is inside the AABB"), TouchesRegion(Diagonal, FBox2f(FVector2f(0.632f, 0.0f), FVector2f(0.75f, 1.0f))));
	TestFalse(TEXT("Rotated 45: u = 0.633 is outside the AABB"), TouchesRegion(Diagonal, FBox2f(FVector2f(0.633f, 0.0f), FVector2f(0.75f, 1.0f))));
	TestTrue(TEXT("Rotated -45 is symmetric"), TouchesRegion(Placement(FVector2D(0.5, 0.5), FVector2D(0.25, 0.125), -45.f), FBox2f(FVector2f(0.632f, 0.0f), FVector2f(0.75f, 1.0f))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderLayerIssuesAmbiguousOverlapTest, "CharacterCreationTools.TattooBuilder.LayerIssues.AmbiguousOverlap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderLayerIssuesAmbiguousOverlapTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo;
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::LayerIssuesTests;

	// Two bodies on the synthetic quad transfer: f_med has an ambiguous region (authoring UV) at the bottom of the right quad
	// (the "feet"), m_med has none.
	const FBox2f Region(FVector2f(0.625f, 0.75f), FVector2f(0.8125f, 0.875f));
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Ambiguous(MakeQuadSurfaceData({ Region }, TEXT("quads-f_med"), TEXT("f_med")));
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Clean(MakeQuadSurfaceData({}, TEXT("quads-m_med"), TEXT("m_med")));
	TStrongObjectPtr<UTexture2D> Red(MakeSolidTexture(FColor::Red));
	TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeTestConfigWithBodies({ { TEXT("f_med"), Ambiguous.Get() }, { TEXT("m_med"), Clean.Get() } }));
	for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
	{
		ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
	}
	Config->Quality.CompositorBackend = ECharacterTattooBuilderBackend::CPU;

	// Safe: v in [0.4, 0.6]. Feet: v in [0.68, 0.88] touches the region. Face layer: never flagged (Native).
	const FCharacterTattooBuilderLayer Safe = MakeLayer(BodySurface, FVector2D(0.7, 0.5), FVector2D(0.2, 0.2), 0.f, Red.Get(), 1.f, true, TEXT("Safe"));
	const FCharacterTattooBuilderLayer Feet = MakeLayer(BodySurface, FVector2D(0.7, 0.78), FVector2D(0.2, 0.2), 0.f, Red.Get(), 1.f, true, TEXT("Feet"));
	const FCharacterTattooBuilderLayer Face = MakeLayer(FaceSurface, FVector2D(0.7, 0.78), FVector2D(0.2, 0.2), 0.f, Red.Get(), 1.f, true, TEXT("Cheek"));

	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>());
	FCharacterTattooBuilderToolInitParams Params;
	Params.Config = Config.Get();
	Params.InitialState.Layers = { Safe, Feet, Face };
	Params.BodyId = TEXT("f_med");
	Params.ToolName = TEXT("TattooBuilder");
	Tool->Initialize(Params);
	Tool->RestoreState(Params.InitialState);
	FText Error;
	if (!TestEqual(TEXT("Initial layers"), Tool->GetLayers().Num(), 3))
	{
		return false;
	}

	auto IssueOf = [&Tool](const FGuid& InId) { return Tool->GetLayerIssue(InId).Issue; };

	// Flagged on f_med, with the prototype text naming the layer; the others render.
	{
		const TArray<FCharacterTattooBuilderLayerIssue> Issues = Tool->GetLayerIssues();
		if (TestEqual(TEXT("One layer has an issue"), Issues.Num(), 1))
		{
			TestEqual(TEXT("The feet layer is flagged"), Issues[0].LayerId, Feet.Id);
			TestEqual(TEXT("Issue kind"), Issues[0].Issue, ECharacterTattooBuilderLayerIssueReason::AmbiguousOverlap);
			TestEqual(TEXT("Issue surface is the layer's surface"), Issues[0].Surface, BodySurface);
			TestTrue(FString::Printf(TEXT("Prototype message (%s)"), *Issues[0].Message.ToString()), Issues[0].Message.ToString().Contains(PrototypeMessage));
			TestTrue(TEXT("The message names the layer"), Issues[0].Message.ToString().Contains(TEXT("Feet")));
		}
		TestEqual(TEXT("The safe layer renders"), IssueOf(Safe.Id), ECharacterTattooBuilderLayerIssueReason::None);
		TestEqual(TEXT("A Native surface layer is never flagged"), IssueOf(Face.Id), ECharacterTattooBuilderLayerIssueReason::None);
	}

	// ValidateForAssembly refuses with the same text.
	FText Reason;
	TestFalse(TEXT("ValidateForAssembly fails on a flagged layer"), Tool->ValidateForAssembly(Reason));
	TestTrue(FString::Printf(TEXT("ValidateForAssembly reason (%s)"), *Reason.ToString()), Reason.ToString().Contains(PrototypeMessage));

	// Left out of the composite: with the safe layer hidden, Body has no content (the flagged layer isn't sent). GenerateOutputs
	// renders into new render targets, so this part needs a renderer: -nullrhi runs skip it with a message.
	if (FApp::CanEverRender())
	{
		TestTrue(TEXT("Hide the safe layer"), Tool->SetLayerVisible(Safe.Id, false, Error));
		{
			TArray<FCharacterTattooBuilderSurfaceOutput> Generated;
			const bool bGenerated = Tool->GenerateOutputs(64, GetTransientPackage(), Generated, Error);
			TestTrue(FString::Printf(TEXT("GenerateOutputs (%s)"), *Error.ToString()), bGenerated);
			const FCharacterTattooBuilderSurfaceOutput* Body = FindOutput(Generated, BodySurface);
			TestTrue(TEXT("Body has no content: the flagged layer is skipped on this body"), Body && !Body->bHasContent);
			const FCharacterTattooBuilderSurfaceOutput* FaceOutput = FindOutput(Generated, FaceSurface);
			TestTrue(TEXT("Face still renders"), FaceOutput && FaceOutput->bHasContent);
		}
		TestTrue(TEXT("Show the safe layer"), Tool->SetLayerVisible(Safe.Id, true, Error));
		{
			TArray<FCharacterTattooBuilderSurfaceOutput> Generated;
			const bool bGenerated = Tool->GenerateOutputs(64, GetTransientPackage(), Generated, Error);
			TestTrue(FString::Printf(TEXT("GenerateOutputs with the safe layer (%s)"), *Error.ToString()), bGenerated);
			const FCharacterTattooBuilderSurfaceOutput* Body = FindOutput(Generated, BodySurface);
			TestTrue(TEXT("Body renders the other layer"), Body && Body->bHasContent);
		}
	}
	else
	{
		AddWarning(TEXT("Skipped the GenerateOutputs part (composite exclusion of the flagged layer): no renderer (-nullrhi). Run it on a GPU RHI."));
	}

	// Hidden and opacity-0 layers are ignored.
	TestTrue(TEXT("Hide the feet layer"), Tool->SetLayerVisible(Feet.Id, false, Error));
	TestEqual(TEXT("A hidden layer has no issue"), IssueOf(Feet.Id), ECharacterTattooBuilderLayerIssueReason::None);
	TestTrue(TEXT("ValidateForAssembly passes with the layer hidden"), Tool->ValidateForAssembly(Reason));
	TestTrue(TEXT("Show the feet layer"), Tool->SetLayerVisible(Feet.Id, true, Error));
	TestEqual(TEXT("Shown again: flagged"), IssueOf(Feet.Id), ECharacterTattooBuilderLayerIssueReason::AmbiguousOverlap);
	TestTrue(TEXT("Opacity 0"), Tool->SetLayerOpacity(Feet.Id, 0.f, Error));
	TestEqual(TEXT("An opacity-0 layer has no issue"), IssueOf(Feet.Id), ECharacterTattooBuilderLayerIssueReason::None);
	TestTrue(TEXT("Opacity 0.5"), Tool->SetLayerOpacity(Feet.Id, 0.5f, Error));
	TestEqual(TEXT("Visible again: flagged"), IssueOf(Feet.Id), ECharacterTattooBuilderLayerIssueReason::AmbiguousOverlap);

	// Body switch re-evaluates against that body's data.
	TestTrue(TEXT("SetBody(m_med)"), Tool->SetBody(TEXT("m_med"), Error));
	TestTrue(TEXT("m_med has no ambiguous regions"), Tool->GetLayerIssues().IsEmpty());
	const bool bValidOnMMed = Tool->ValidateForAssembly(Reason);
	TestTrue(FString::Printf(TEXT("ValidateForAssembly on m_med (%s)"), *Reason.ToString()), bValidOnMMed);
	TestTrue(TEXT("SetBody(f_med)"), Tool->SetBody(TEXT("f_med"), Error));
	TestEqual(TEXT("Back on f_med: flagged"), IssueOf(Feet.Id), ECharacterTattooBuilderLayerIssueReason::AmbiguousOverlap);

	// Live previews re-evaluate (the warning appears during a drag); edits are never refused for it.
	FCharacterTattooBuilderLayer Live;
	Tool->GetLayer(Safe.Id, Live);
	Live.UV.Center = FVector2D(0.7, 0.7);
	TestTrue(TEXT("PreviewLayer into the region is accepted"), Tool->PreviewLayer(Live, Error));
	TestEqual(TEXT("Live preview is flagged"), IssueOf(Safe.Id), ECharacterTattooBuilderLayerIssueReason::AmbiguousOverlap);
	Tool->CancelPreview();
	TestEqual(TEXT("CancelPreview clears the live issue"), IssueOf(Safe.Id), ECharacterTattooBuilderLayerIssueReason::None);

	// Boundary (inclusive): the region starts at v = 0.75; a 0.25 layer centred at v = 0.625 ends exactly there.
	TestTrue(TEXT("SetUVPlacement touching the region is accepted"), Tool->SetUVPlacement(Safe.Id, Placement(FVector2D(0.7, 0.625), FVector2D(0.25, 0.25)), Error));
	TestEqual(TEXT("Touching (v + ry == region min) is flagged"), IssueOf(Safe.Id), ECharacterTattooBuilderLayerIssueReason::AmbiguousOverlap);
	TestTrue(TEXT("SetUVPlacement just above the region"), Tool->SetUVPlacement(Safe.Id, Placement(FVector2D(0.7, 0.62), FVector2D(0.25, 0.25)), Error));
	TestEqual(TEXT("Just above is not flagged"), IssueOf(Safe.Id), ECharacterTattooBuilderLayerIssueReason::None);

#if WITH_EDITOR
	// Undo / redo re-evaluate.
	{
		FScopedTestTransactionBuffer Buffer;
		if (Buffer.IsValid())
		{
			TestTrue(TEXT("Move the safe layer onto the region"), Tool->SetUVPlacement(Safe.Id, Placement(FVector2D(0.7, 0.75), FVector2D(0.1, 0.1)), Error));
			TestEqual(TEXT("Moved: flagged"), IssueOf(Safe.Id), ECharacterTattooBuilderLayerIssueReason::AmbiguousOverlap);
			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			TestEqual(TEXT("Undo clears the issue"), IssueOf(Safe.Id), ECharacterTattooBuilderLayerIssueReason::None);
			TestTrue(TEXT("Redo"), GEditor->RedoTransaction());
			TestEqual(TEXT("Redo restores the issue"), IssueOf(Safe.Id), ECharacterTattooBuilderLayerIssueReason::AmbiguousOverlap);
		}
		else
		{
			AddWarning(TEXT("Undo/redo part skipped: no editor transaction buffer, or a transaction is already active."));
		}
	}
#endif

	// A footprint within one texel of the ambiguous boundary can still contribute through raster coverage and bilinear filtering.
	const FCharacterTattooBuilderLayer NearBilinearReach = MakeLayer(BodySurface, FVector2D(0.7, 0.6971), FVector2D(0.2, 0.1), 0.f, Red.Get(), 1.f, true, TEXT("NearBilinearReach"));
	FCharacterTattooBuilderState NearState;
	NearState.Layers.Add(NearBilinearReach);
	TMap<FGuid, FCharacterTattooBuilderLayerIssue> NearIssues;
	ComputeUVLayerIssues(NearState, Config.Get(), [&Ambiguous](const FCharacterTattooBuilderSurfaceConfig&) { return Ambiguous.Get(); }, NearIssues);
	TestTrue(TEXT("The full bilinear reach is included in ambiguity checks"), NearIssues.Contains(NearBilinearReach.Id));

	// The direct API adds to the map and never replaces an entry (the tool resets the map before calling).
	{
		FCharacterTattooBuilderLayerIssue Existing;
		Existing.LayerId = Feet.Id;
		Existing.Surface = BodySurface;
		Existing.Issue = ECharacterTattooBuilderLayerIssueReason::ProjectionFailed;
		TMap<FGuid, FCharacterTattooBuilderLayerIssue> Issues;
		Issues.Add(Feet.Id, MoveTemp(Existing));
		const FCharacterTattooBuilderLayer Other = MakeLayer(BodySurface, FVector2D(0.7, 0.8), FVector2D(0.1, 0.1), 0.f, Red.Get(), 1.f, true, TEXT("Other"));
		FCharacterTattooBuilderState State;
		State.Layers = { Feet, Other };
		ComputeUVLayerIssues(State, Config.Get(), [&Ambiguous](const FCharacterTattooBuilderSurfaceConfig&) { return Ambiguous.Get(); }, Issues);
		TestEqual(TEXT("An existing entry is kept"), Issues.FindRef(Feet.Id).Issue, ECharacterTattooBuilderLayerIssueReason::ProjectionFailed);
		TestEqual(TEXT("A new issue is added"), Issues.FindRef(Other.Id).Issue, ECharacterTattooBuilderLayerIssueReason::AmbiguousOverlap);
		TestEqual(TEXT("Nothing else"), Issues.Num(), 2);
	}

	Tool->Shutdown();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "RenderCooker/TextureBuildData.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "EditorModes.h"
#include "EditorViewportClient.h"
#include "EditorWorldUtils.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Internationalization/Text.h"
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeDataAccess.h"
#include "LandscapeEdMode.h"
#include "LandscapeEditLayer.h"
#include "LandscapeEditorObject.h"
#include "LandscapeEditorPrivate.h"
#include "LandscapeInfo.h"
#include "LandscapeProxy.h"
#include "LevelEditorViewport.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Misc/App.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "SceneInterface.h"
#include "Templates/UniquePtr.h"
#include "Tests/AutomationEditorCommon.h"
#include "Tests/LandscapeTestUtils.h"
#include "TextureCompiler.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Landscape::AddComponentToolTest
{
	constexpr int32 SubsectionSizeQuads = 7;
	// The landscape is created with this many components per axis, then reduced to the components a test starts with
	constexpr int32 NumComponentsPerAxis = 3;
	// The cell the tests add a component in : the one with a neighbor on every side
	const FIntPoint AddedKey(1, 1);

	enum class EHeightmapKind : uint8
	{
		EditLayer,
		Merged,
	};

	// Terrain heights that differ in X and in Y and are not a plain ramp, so that a row or column copied from the wrong place is noticed
	static uint16 GetTerrainHeight(const FIntPoint& InVertex)
	{
		return static_cast<uint16>(LandscapeDataAccess::MidValue + 40 * InVertex.X + 90 * InVertex.Y + 17 * ((7 * InVertex.X + 13 * InVertex.Y) % 5));
	}

	// The keys (ULandscapeInfo::XYtoComponentMap) of all the components but the one the tests add
	static TArray<FIntPoint> GetKeysAroundAddedKey()
	{
		TArray<FIntPoint> Keys;
		for (int32 Y = 0; Y < NumComponentsPerAxis; ++Y)
		{
			for (int32 X = 0; X < NumComponentsPerAxis; ++X)
			{
				if (FIntPoint(X, Y) != AddedKey)
				{
					Keys.Add(FIntPoint(X, Y));
				}
			}
		}
		return Keys;
	}
}

/**
 * Adds a landscape component with the Add Component tool next to existing ones. Neighboring components each store their own copy of the
 * vertices on the edge they share : the new component has to agree with its neighbors on them, and the tool has to leave the neighbors alone.
 * The tool is driven the way a click drives it, from BeginTool on, without the viewport hit test.
 */
TEST_CLASS_WITH_FLAGS(LandscapeAddComponentTool, "Editor.Landscape.AddComponentTool",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	using EHeightmapKind = UE::Landscape::AddComponentToolTest::EHeightmapKind;
	using FComponentHeights = UE::Landscape::TestUtils::FComponentHeights;
	// The heights every component stores for itself, per section base
	using FHeightsPerComponent = TMap<FIntPoint, TArray<uint16>>;

	TUniquePtr<FScopedEditorWorld> ScopedEditorWorld;
	ALandscape* Landscape = nullptr;
	FEdModeLandscape* LandscapeEditMode = nullptr;
	FGuid EditLayerGuid;
	int32 ComponentSizeQuads = 0;
	bool bPrevUseInProcessClipboard = false;
	TOptional<int32> PrevBrushComponentSize;

	BEFORE_EACH()
	{
		// Slate's paste-enablement checks otherwise fail to open the clipboard on headless workers
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Platform.UseInProcessClipboard")))
		{
			bPrevUseInProcessClipboard = CVar->GetBool();
			CVar->Set(true, ECVF_SetByConsole);
		}

		// A Landscape mode that is already active, or still waiting to exit, would keep the landscape it targets : it has to be entered anew
		GLevelEditorModeTools().DestroyMode(FBuiltinEditorModes::EM_Landscape);

		FWorldInitializationValues InitializationValues = {};
		InitializationValues.CreateWorldPartition(false);
		InitializationValues.EnableWorldPartitionStreaming(false);
		ScopedEditorWorld = FAutomationEditorCommonUtils::CreateScopedEditorWorld(TEXT("Basic"), InitializationValues);
		ASSERT_THAT(IsNotNull(ScopedEditorWorld.Get()));
		ASSERT_THAT(IsNotNull(ScopedEditorWorld->GetWorld()));

		if (!FApp::CanEverRender())
		{
			TestRunner->AddInfo(TEXT("The merged result is not checked: the edit layers merge needs a GPU."));
		}
	}

	AFTER_EACH()
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Platform.UseInProcessClipboard")))
		{
			CVar->Set(bPrevUseInProcessClipboard, ECVF_SetByConsole);
		}

		// The mode saves its UI settings to the editor config when it exits
		if ((LandscapeEditMode != nullptr) && PrevBrushComponentSize.IsSet())
		{
			LandscapeEditMode->UISettings->BrushComponentSize = *PrevBrushComponentSize;
		}
		PrevBrushComponentSize.Reset();

		GLevelEditorModeTools().ActivateMode(FBuiltinEditorModes::EM_Default);
		LandscapeEditMode = nullptr;
		GEditor->ResetTransaction(INVTEXT("LandscapeAddComponentTool test"));
		if (Landscape != nullptr)
		{
			Landscape->Destroy();
			Landscape = nullptr;
		}
		FTextureCompilingManager::Get().FinishAllCompilation();
		ScopedEditorWorld.Reset();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	// Brings the merged result up to date where there is one. Returns false, after reporting the failure, when it did not get up to date
	bool MergeIfPossible()
	{
		return !FApp::CanEverRender() || Assert.IsTrue(UE::Landscape::TestUtils::Merge(*Landscape), TEXT("The landscape did not get up to date"));
	}

	/**
	 * Creates the landscape, reduces it to the given components and selects the Add Component tool
	 * @param InExistingKeys The keys (ULandscapeInfo::XYtoComponentMap) of the components the test starts with
	 * @return false, after reporting the failure, when something could not be set up
	 */
	bool SetUp(int32 InNumSubsections, TConstArrayView<FIntPoint> InExistingKeys)
	{
		using namespace UE::Landscape::AddComponentToolTest;

		ComponentSizeQuads = InNumSubsections * SubsectionSizeQuads;
		const int32 MaxVertex = NumComponentsPerAxis * ComponentSizeQuads;
		const int32 SizeVerts = MaxVertex + 1;

		TArray<uint16> HeightData;
		HeightData.Reserve(SizeVerts * SizeVerts);
		for (int32 Y = 0; Y < SizeVerts; ++Y)
		{
			for (int32 X = 0; X < SizeVerts; ++X)
			{
				HeightData.Add(GetTerrainHeight(FIntPoint(X, Y)));
			}
		}
		TMap<FGuid, TArray<uint16>> HeightDataPerLayer;
		HeightDataPerLayer.Add(FGuid(), MoveTemp(HeightData));
		TMap<FGuid, TArray<FLandscapeImportLayerInfo>> MaterialLayerDataPerLayer;
		MaterialLayerDataPerLayer.Add(FGuid(), TArray<FLandscapeImportLayerInfo>());

		Landscape = ScopedEditorWorld->GetWorld()->SpawnActor<ALandscape>(FVector::ZeroVector, FRotator::ZeroRotator);
		if (!Assert.IsNotNull(Landscape, TEXT("Failed to spawn the landscape")))
		{
			return false;
		}
		Landscape->Import(FGuid::NewGuid(), 0, 0, MaxVertex, MaxVertex, InNumSubsections, SubsectionSizeQuads, HeightDataPerLayer, nullptr,
			MaterialLayerDataPerLayer, ELandscapeImportAlphamapType::Additive, TArrayView<const FLandscapeLayer>());
		ULandscapeInfo* LandscapeInfo = Landscape->GetLandscapeInfo();
		const ULandscapeEditLayerBase* EditLayer = Landscape->GetEditLayerConst(0);
		if (!Assert.IsNotNull(LandscapeInfo, TEXT("The landscape has no landscape info"))
			|| !Assert.IsNotNull(EditLayer, TEXT("The landscape has no edit layer"))
			|| !MergeIfPossible())
		{
			return false;
		}
		EditLayerGuid = EditLayer->GetGuid();

		// The mode targets the landscape of the world when it is entered
		FEditorModeTools& EditorModeTools = GLevelEditorModeTools();
		EditorModeTools.ActivateMode(FBuiltinEditorModes::EM_Landscape);
		LandscapeEditMode = static_cast<FEdModeLandscape*>(EditorModeTools.GetActiveMode(FBuiltinEditorModes::EM_Landscape));
		if (!Assert.IsNotNull(LandscapeEditMode, TEXT("Failed to activate the Landscape mode"))
			|| !Assert.IsTrue(LandscapeEditMode->CurrentToolTarget.LandscapeInfo.Get() == LandscapeInfo,
				TEXT("The Landscape mode doesn't target the test landscape")))
		{
			return false;
		}

		TSet<ULandscapeComponent*> ComponentsToDelete;
		for (const TPair<FIntPoint, ULandscapeComponent*>& KeyAndComponent : LandscapeInfo->XYtoComponentMap)
		{
			if (!InExistingKeys.Contains(KeyAndComponent.Key))
			{
				ComponentsToDelete.Add(KeyAndComponent.Value);
			}
		}
		LandscapeEditMode->DeleteLandscapeComponents(LandscapeInfo, ComponentsToDelete);
		if (!AssertComponentsAre(InExistingKeys, TEXT("After reducing the landscape to the components of the test")) || !MergeIfPossible())
		{
			return false;
		}

		LandscapeEditMode->SetCurrentTool(UE::Landscape::Editor::Private::Tool::AddComponent);
		if (!Assert.IsTrue(LandscapeEditMode->IsToolActive(UE::Landscape::Editor::Private::Tool::AddComponent),
			TEXT("The Add Component tool is not active")))
		{
			return false;
		}
		PrevBrushComponentSize = LandscapeEditMode->UISettings->BrushComponentSize;
		LandscapeEditMode->UISettings->BrushComponentSize = 1;

		// The transaction the tests look at must be the tool's
		GEditor->ResetTransaction(INVTEXT("LandscapeAddComponentTool test"));
		return true;
	}

	// Uses the tool once, the way a click does, on the cell of the added key. Returns false, after reporting the failure, when it could not
	bool AddComponent()
	{
		using namespace UE::Landscape::AddComponentToolTest;

		FEditorViewportClient* ViewportClient = GCurrentLevelEditingViewportClient;
		if ((ViewportClient == nullptr) && !GEditor->GetLevelViewportClients().IsEmpty())
		{
			ViewportClient = GEditor->GetLevelViewportClients()[0];
		}
		// The tool creates the component in the world of the viewport
		FSceneInterface* Scene = (ViewportClient != nullptr) ? ViewportClient->GetScene() : nullptr;
		if ((ViewportClient == nullptr) || (Scene == nullptr) || (Scene->GetWorld() != ScopedEditorWorld->GetWorld()))
		{
			Assert.Fail(TEXT("No level viewport shows the test world to use the tool in"));
			return false;
		}

		// Anywhere inside the cell : with a brush of 1 component, the component brush covers the cell under the cursor
		const FVector HitLocation((AddedKey.X + 0.25) * ComponentSizeQuads, (AddedKey.Y + 0.25) * ComponentSizeQuads, 0.0);
		LandscapeEditMode->CurrentTool->BeginTool(ViewportClient, LandscapeEditMode->CurrentToolTarget, HitLocation);
		LandscapeEditMode->CurrentTool->EndTool(ViewportClient);
		return true;
	}

	// Reports, and returns false, unless the landscape has exactly the components with these keys, each with data on the edit layer
	bool AssertComponentsAre(TConstArrayView<FIntPoint> InExpectedKeys, const TCHAR* InWhen)
	{
		const ULandscapeInfo* LandscapeInfo = Landscape->GetLandscapeInfo();
		if (!Assert.IsTrue(LandscapeInfo->XYtoComponentMap.Num() == InExpectedKeys.Num(),
			FString::Printf(TEXT("%s : %d components instead of %d"), InWhen, LandscapeInfo->XYtoComponentMap.Num(), InExpectedKeys.Num())))
		{
			return false;
		}

		for (const FIntPoint& Key : InExpectedKeys)
		{
			const ULandscapeComponent* Component = LandscapeInfo->XYtoComponentMap.FindRef(Key);
			// GetHeightmap falls back to the final heightmap for a component that has no data for the edit layer
			if (!Assert.IsNotNull(Component, FString::Printf(TEXT("%s : no component at key (%d, %d)"), InWhen, Key.X, Key.Y))
				|| !Assert.IsNotNull(Component->GetLayerData(EditLayerGuid),
					FString::Printf(TEXT("%s : no edit layer data at key (%d, %d)"), InWhen, Key.X, Key.Y)))
			{
				return false;
			}
		}
		return true;
	}

	// Reads the heights every component stores for itself. Returns false, after reporting the failure, when a heightmap could not be read
	bool ReadHeights(EHeightmapKind InHeightmapKind, TArray<FComponentHeights>& OutComponentHeights)
	{
		const bool bIsMerged = (InHeightmapKind == EHeightmapKind::Merged);
		return Assert.IsTrue(
			UE::Landscape::TestUtils::ReadComponentHeights(*Landscape->GetLandscapeInfo(), bIsMerged ? FGuid() : EditLayerGuid, OutComponentHeights),
			bIsMerged ? TEXT("A final heightmap could not be read") : TEXT("An edit layer heightmap could not be read"));
	}

	bool TakeSnapshot(EHeightmapKind InHeightmapKind, FHeightsPerComponent& OutHeightsPerComponent)
	{
		TArray<FComponentHeights> AllComponentHeights;
		if (!ReadHeights(InHeightmapKind, AllComponentHeights))
		{
			return false;
		}

		OutHeightsPerComponent.Reset();
		for (FComponentHeights& ComponentHeights : AllComponentHeights)
		{
			OutHeightsPerComponent.Add(ComponentHeights.SectionBase, MoveTemp(ComponentHeights.Heights));
		}
		return true;
	}

	// Reports, and returns false, unless every component of the snapshot is still there with the heights it had
	bool AssertUnchangedSince(const FHeightsPerComponent& InSnapshot, EHeightmapKind InHeightmapKind)
	{
		TArray<FComponentHeights> AllComponentHeights;
		if (!ReadHeights(InHeightmapKind, AllComponentHeights))
		{
			return false;
		}

		int32 NumComponentsFound = 0;
		for (const FComponentHeights& ComponentHeights : AllComponentHeights)
		{
			const TArray<uint16>* HeightsBefore = InSnapshot.Find(ComponentHeights.SectionBase);
			if (HeightsBefore == nullptr)
			{
				continue;
			}

			++NumComponentsFound;
			for (int32 TexelIndex = 0; TexelIndex < HeightsBefore->Num(); ++TexelIndex)
			{
				if ((*HeightsBefore)[TexelIndex] != ComponentHeights.Heights[TexelIndex])
				{
					const int32 NumTexelsPerAxis = ComponentHeights.GetNumTexelsPerAxis();
					const FIntPoint Vertex = ComponentHeights.GetVertex(TexelIndex % NumTexelsPerAxis, TexelIndex / NumTexelsPerAxis);
					TestRunner->AddError(FString::Printf(TEXT("Vertex (%d, %d) went from %d to %d in the existing component at (%d, %d)"),
						Vertex.X, Vertex.Y, (*HeightsBefore)[TexelIndex], ComponentHeights.Heights[TexelIndex],
						ComponentHeights.SectionBase.X, ComponentHeights.SectionBase.Y));
					return false;
				}
			}
		}
		return Assert.IsTrue(NumComponentsFound == InSnapshot.Num(), TEXT("An existing component is gone"));
	}

	// Reports, and returns false, unless all the copies of every vertex hold the same height
	bool AssertCopiesAgree(EHeightmapKind InHeightmapKind)
	{
		TArray<FComponentHeights> AllComponentHeights;
		if (!ReadHeights(InHeightmapKind, AllComponentHeights))
		{
			return false;
		}

		TMap<FIntPoint, uint16> HeightPerVertex;
		for (const FComponentHeights& ComponentHeights : AllComponentHeights)
		{
			const int32 NumTexelsPerAxis = ComponentHeights.GetNumTexelsPerAxis();
			for (int32 TexelY = 0; TexelY < NumTexelsPerAxis; ++TexelY)
			{
				for (int32 TexelX = 0; TexelX < NumTexelsPerAxis; ++TexelX)
				{
					const FIntPoint Vertex = ComponentHeights.GetVertex(TexelX, TexelY);
					const uint16 Height = ComponentHeights.GetHeight(TexelX, TexelY);
					const uint16 FirstHeight = HeightPerVertex.FindOrAdd(Vertex, Height);
					if (Height != FirstHeight)
					{
						TestRunner->AddError(FString::Printf(TEXT("Vertex (%d, %d) is %d in the component at (%d, %d) and %d in another"),
							Vertex.X, Vertex.Y, Height, ComponentHeights.SectionBase.X, ComponentHeights.SectionBase.Y, FirstHeight));
						return false;
					}
				}
			}
		}
		return true;
	}

	// Reports, and returns false, if the tool modified one of the components that were already there. A component that is not modified is
	// neither dirtied nor part of what an undo has to restore
	bool AssertToolModifiedNoExistingComponent(TConstArrayView<FIntPoint> InExistingKeys)
	{
		const TArray<UObject*> ModifiedObjects = UE::Landscape::TestUtils::GetObjectsOfLastTransaction();
		for (const FIntPoint& Key : InExistingKeys)
		{
			const ULandscapeComponent* Component = Landscape->GetLandscapeInfo()->XYtoComponentMap.FindRef(Key);
			if (!Assert.IsFalse(ModifiedObjects.Contains(Component),
				FString::Printf(TEXT("The tool modified the existing component at key (%d, %d)"), Key.X, Key.Y)))
			{
				return false;
			}
		}
		return true;
	}

	/**
	 * Adds the component into the hole in the middle of a landscape, then checks that it is there, that its 8 neighbors were neither modified
	 * nor changed, and that all the copies of every vertex agree, on the edit layer and in the merged result
	 */
	void AddIntoHoleAndCheck(int32 InNumSubsections)
	{
		using namespace UE::Landscape::AddComponentToolTest;

		const TArray<FIntPoint> ExistingKeys = GetKeysAroundAddedKey();
		FHeightsPerComponent EditLayerHeightsBefore;
		FHeightsPerComponent MergedHeightsBefore;
		if (!SetUp(InNumSubsections, ExistingKeys)
			|| !TakeSnapshot(EHeightmapKind::EditLayer, EditLayerHeightsBefore)
			|| !TakeSnapshot(EHeightmapKind::Merged, MergedHeightsBefore)
			|| !AddComponent())
		{
			return;
		}

		TArray<FIntPoint> ExpectedKeys = ExistingKeys;
		ExpectedKeys.Add(AddedKey);
		if (!AssertComponentsAre(ExpectedKeys, TEXT("After adding"))
			|| !AssertToolModifiedNoExistingComponent(ExistingKeys)
			|| !AssertUnchangedSince(EditLayerHeightsBefore, EHeightmapKind::EditLayer)
			|| !AssertCopiesAgree(EHeightmapKind::EditLayer))
		{
			return;
		}

		if (FApp::CanEverRender() && MergeIfPossible() && AssertUnchangedSince(MergedHeightsBefore, EHeightmapKind::Merged))
		{
			AssertCopiesAgree(EHeightmapKind::Merged);
		}
	}

	// Makes one component's copy of one of its vertices, on the edit layer, disagree with the other components' copies of that vertex.
	// Returns false, after reporting the failure, when it could not
	bool MakeCopyDisagree(const FIntPoint& InKey, const FIntPoint& InLocalVertex)
	{
		ULandscapeComponent* Component = Landscape->GetLandscapeInfo()->XYtoComponentMap.FindRef(InKey);
		UTexture2D* Heightmap = (Component != nullptr) ? Component->GetHeightmap(EditLayerGuid) : nullptr;
		if ((Component == nullptr) || (Heightmap == nullptr))
		{
			Assert.Fail(TEXT("No edit layer heightmap to make a copy disagree in"));
			return false;
		}

		// A build of the texture must not read the source while it is written
		Heightmap->BlockOnAnyAsyncBuild();
		FColor* Texels = reinterpret_cast<FColor*>(Heightmap->GetPartial<FTextureBuildData>().Source.LockMip(0));
		if (Texels == nullptr)
		{
			Assert.Fail(TEXT("The edit layer heightmap could not be locked"));
			return false;
		}
		const int32 SizeU = Heightmap->GetPartial<FTextureBuildData>().Source.GetSizeX();
		const int32 SizeV = Heightmap->GetPartial<FTextureBuildData>().Source.GetSizeY();
		const FIntPoint TexelOffset(
			static_cast<int32>(Component->HeightmapScaleBias.Z * SizeU),
			static_cast<int32>(Component->HeightmapScaleBias.W * SizeV));
		FColor& Texel = Texels[(TexelOffset.X + InLocalVertex.X) + (TexelOffset.Y + InLocalVertex.Y) * SizeU];
		constexpr uint16 DisagreeingHeight = 50000;
		Texel.R = static_cast<uint8>(DisagreeingHeight >> 8);
		Texel.G = static_cast<uint8>(DisagreeingHeight & 0xFF);
		Heightmap->GetPartial<FTextureBuildData>().Source.UnlockMip(0);

		// The merge reads the texture resource, not its source
		Heightmap->UpdateResource();
		Landscape->RequestLayersContentUpdateForceAll();
		return MergeIfPossible();
	}

	TEST_METHOD(AddComponent_InAHole_SharesItsNeighborsHeightsAndLeavesThemAlone)
	{
		AddIntoHoleAndCheck(/*InNumSubsections = */1);
	}

	// With 2 subsections, the region the tool writes is one vertex wider than the new component and reaches into its neighbors
	TEST_METHOD(AddComponent_InAHoleWithTwoSubsections_SharesItsNeighborsHeightsAndLeavesThemAlone)
	{
		AddIntoHoleAndCheck(/*InNumSubsections = */2);
	}

	// The component above the cell has authority over the corner in the merge, and the tool reads the corner from the one on its left
	TEST_METHOD(AddComponent_WhereTwoNeighborsDisagreeOnACornerVertex_LeavesThemAsTheyWere)
	{
		using namespace UE::Landscape::AddComponentToolTest;

		const TArray<FIntPoint> ExistingKeys = { FIntPoint(1, 0), FIntPoint(0, 1) };
		FHeightsPerComponent EditLayerHeightsBefore;
		FHeightsPerComponent MergedHeightsBefore;
		if (!SetUp(/*InNumSubsections = */1, ExistingKeys)
			|| !MakeCopyDisagree(FIntPoint(0, 1), FIntPoint(SubsectionSizeQuads, 0))
			|| !TakeSnapshot(EHeightmapKind::EditLayer, EditLayerHeightsBefore)
			|| !TakeSnapshot(EHeightmapKind::Merged, MergedHeightsBefore)
			|| !AddComponent())
		{
			return;
		}

		TArray<FIntPoint> ExpectedKeys = ExistingKeys;
		ExpectedKeys.Add(AddedKey);
		if (!AssertComponentsAre(ExpectedKeys, TEXT("After adding"))
			|| !AssertToolModifiedNoExistingComponent(ExistingKeys)
			|| !AssertUnchangedSince(EditLayerHeightsBefore, EHeightmapKind::EditLayer))
		{
			return;
		}

		if (FApp::CanEverRender() && MergeIfPossible())
		{
			AssertUnchangedSince(MergedHeightsBefore, EHeightmapKind::Merged);
		}
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS

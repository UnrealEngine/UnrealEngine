// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Editor.h"
#include "EditorWorldUtils.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Internationalization/Text.h"
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeDataAccess.h"
#include "LandscapeEdit.h"
#include "LandscapeEditLayer.h"
#include "LandscapeInfo.h"
#include "LandscapeLayerInfoObject.h"
#include "LandscapeProxy.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Misc/App.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "ScopedTransaction.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "Tests/AutomationEditorCommon.h"
#include "Tests/LandscapeTestUtils.h"
#include "TextureCompiler.h"
#include "UObject/Package.h"

namespace UE::Landscape::EditInterfaceTest
{
	constexpr int32 SubsectionSizeQuads = 7;
	// 3x3 components, so that the middle one has a neighbor across each of its edges and corners
	constexpr int32 NumComponentsPerAxis = 3;
	constexpr uint16 InitialHeight = static_cast<uint16>(LandscapeDataAccess::MidValue);

	// How a test landscape is laid out. The component edges are at the multiples of the component size, so a landscape that starts at a
	// negative vertex has one at vertex 0
	struct FLayout
	{
		const TCHAR* Name;
		int32 NumSubsections;
		// The landscape's first vertex on both axes, in components
		int32 FirstComponent;
	};

	constexpr FLayout Layouts[] =
	{
		{ TEXT("1 subsection"), 1, 0 },
		{ TEXT("2 subsections"), 2, 0 },
		{ TEXT("1 subsection, starting at a negative vertex"), 1, -1 },
	};

	// A vertex coordinate that scales with the layout : a number of components from the landscape's first vertex, plus an offset in vertices
	struct FCoordinate
	{
		int32 NumComponents;
		int32 Offset;
	};

	// A region to write. Min and Max are both inside it
	struct FRegionCase
	{
		const TCHAR* Name;
		FCoordinate MinX;
		FCoordinate MinY;
		FCoordinate MaxX;
		FCoordinate MaxY;
	};

	// The component edges are where a write has more than one copy of a vertex to update. The first and last entries don't depend on that :
	// they tell a broken test apart from a broken edge
	constexpr FRegionCase RegionCases[] =
	{
		{ TEXT("inside one component"),                       { 0, 2 },  { 0, 2 },  { 0, 4 }, { 0, 5 } },
		{ TEXT("starting on a component edge in X"),          { 1, 0 },  { 0, 2 },  { 1, 2 }, { 0, 4 } },
		{ TEXT("starting on a component edge in Y"),          { 0, 2 },  { 1, 0 },  { 0, 4 }, { 1, 2 } },
		{ TEXT("ending on a component edge in X"),            { 1, -2 }, { 0, 2 },  { 1, 0 }, { 0, 4 } },
		{ TEXT("ending on a component edge in Y"),            { 0, 2 },  { 1, -2 }, { 0, 4 }, { 1, 0 } },
		{ TEXT("one vertex on a corner shared by 4 components"), { 1, 0 }, { 1, 0 }, { 1, 0 }, { 1, 0 } },
		{ TEXT("the extent of one component"),                { 1, 0 },  { 1, 0 },  { 2, 0 }, { 2, 0 } },
		{ TEXT("the last vertex of the landscape"),           { 3, 0 },  { 3, 0 },  { 3, 0 }, { 3, 0 } },
		{ TEXT("the first column of the landscape"),          { 0, 0 },  { 0, 0 },  { 0, 0 }, { 3, 0 } },
		{ TEXT("the last column of the landscape"),           { 3, 0 },  { 0, 0 },  { 3, 0 }, { 3, 0 } },
		{ TEXT("the whole landscape"),                        { 0, 0 },  { 0, 0 },  { 3, 0 }, { 3, 0 } },
	};

	enum class EHeightmapKind : uint8
	{
		EditLayer,
		Merged,
	};

	// The height the tests write to a vertex. It differs for every vertex of the landscape, so that a copy written from the wrong element of
	// the data is noticed
	static uint16 GetWrittenHeight(const FIntPoint& InVertex)
	{
		return static_cast<uint16>(40000 + InVertex.X + 128 * InVertex.Y);
	}

	// The height the tests give a vertex in the copy of one component, both counted from the first component and vertex of the landscape. It
	// differs for every component as well as for every vertex, so that a read tells which copy it returned
	static uint16 GetComponentHeight(const FIntPoint& InComponent, const FIntPoint& InVertex)
	{
		return static_cast<uint16>(3000 * (1 + InComponent.X + NumComponentsPerAxis * InComponent.Y) + InVertex.X + 64 * InVertex.Y);
	}

	// The weight the tests write to a vertex, never 0
	static uint8 GetWrittenWeight(const FIntPoint& InVertex)
	{
		return static_cast<uint8>(1 + ((7 * InVertex.X + 13 * InVertex.Y) % 200 + 200) % 200);
	}

	// The weight the tests give a vertex in the copy of one component, both counted from the first component and vertex of the landscape. It
	// differs for every component, so that a read tells which copy it returned, and is never 0
	static uint8 GetComponentWeight(const FIntPoint& InComponent, const FIntPoint& InVertex)
	{
		return static_cast<uint8>(1 + 25 * (InComponent.X + NumComponentsPerAxis * InComponent.Y) + (InVertex.X + 3 * InVertex.Y) % 25);
	}

	static bool IsInRegion(const FIntRect& InRegion, const FIntPoint& InVertex)
	{
		return (InVertex.X >= InRegion.Min.X) && (InVertex.X <= InRegion.Max.X) && (InVertex.Y >= InRegion.Min.Y) && (InVertex.Y <= InRegion.Max.Y);
	}

	// The heights the tests write to a region, row by row
	static TArray<uint16> MakeWrittenHeights(const FIntRect& InRegion)
	{
		TArray<uint16> Heights;
		Heights.Reserve((InRegion.Max.X - InRegion.Min.X + 1) * (InRegion.Max.Y - InRegion.Min.Y + 1));
		for (int32 Y = InRegion.Min.Y; Y <= InRegion.Max.Y; ++Y)
		{
			for (int32 X = InRegion.Min.X; X <= InRegion.Max.X; ++X)
			{
				Heights.Add(GetWrittenHeight(FIntPoint(X, Y)));
			}
		}
		return Heights;
	}
}

/**
 * Neighboring landscape components each store their own copy of the vertices on the edge they share. These tests write heights and then read
 * every component's own copy of every vertex : a write must reach all the copies of the vertices it is meant for, and nothing else.
 */
TEST_CLASS_WITH_FLAGS(LandscapeEditInterface, "Editor.Landscape.EditInterface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	using FComponentHeights = UE::Landscape::TestUtils::FComponentHeights;

	// A flat landscape of one of the layouts
	struct FTestLandscape
	{
		ALandscape* Landscape = nullptr;
		FGuid EditLayerGuid;
		int32 ComponentSizeQuads = 0;
		// The first and last vertex of the landscape, on both axes
		int32 MinVertex = 0;
		int32 MaxVertex = 0;

		int32 GetVertex(const UE::Landscape::EditInterfaceTest::FCoordinate& InCoordinate) const
		{
			return MinVertex + InCoordinate.NumComponents * ComponentSizeQuads + InCoordinate.Offset;
		}

		FIntRect GetRegion(const UE::Landscape::EditInterfaceTest::FRegionCase& InRegionCase) const
		{
			return FIntRect(
				FIntPoint(GetVertex(InRegionCase.MinX), GetVertex(InRegionCase.MinY)),
				FIntPoint(GetVertex(InRegionCase.MaxX), GetVertex(InRegionCase.MaxY)));
		}

		// The height WriteComponentHeights gives InVertex in the copy of the component at InSectionBase
		uint16 GetComponentHeight(const FIntPoint& InSectionBase, const FIntPoint& InVertex) const
		{
			const FIntPoint FirstVertex(MinVertex, MinVertex);
			return UE::Landscape::EditInterfaceTest::GetComponentHeight((InSectionBase - FirstVertex) / ComponentSizeQuads, InVertex - FirstVertex);
		}

		// The weight WriteComponentWeights gives InVertex in the copy of the component at InSectionBase
		uint8 GetComponentWeight(const FIntPoint& InSectionBase, const FIntPoint& InVertex) const
		{
			const FIntPoint FirstVertex(MinVertex, MinVertex);
			return UE::Landscape::EditInterfaceTest::GetComponentWeight((InSectionBase - FirstVertex) / ComponentSizeQuads, InVertex - FirstVertex);
		}
	};

	TUniquePtr<FScopedEditorWorld> ScopedEditorWorld;
	// The landscape of the last FTestLandscape, to destroy
	ALandscape* Landscape = nullptr;

	BEFORE_EACH()
	{
		FWorldInitializationValues InitializationValues = {};
		InitializationValues.CreateWorldPartition(false);
		InitializationValues.EnableWorldPartitionStreaming(false);
		ScopedEditorWorld = FAutomationEditorCommonUtils::CreateScopedEditorWorld(TEXT("Basic"), InitializationValues);
		ASSERT_THAT(IsNotNull(ScopedEditorWorld.Get()));
		ASSERT_THAT(IsNotNull(ScopedEditorWorld->GetWorld()));
	}

	AFTER_EACH()
	{
		DestroyLandscape();
		GEditor->ResetTransaction(INVTEXT("LandscapeEditInterface test"));
		FTextureCompilingManager::Get().FinishAllCompilation();
		ScopedEditorWorld.Reset();
	}

	void DestroyLandscape()
	{
		if (Landscape != nullptr)
		{
			Landscape->Destroy();
			Landscape = nullptr;
		}
	}

	// Replaces the test landscape by a flat one with the given layout. Returns false, after reporting the failure, when it could not be set up
	bool CreateLandscape(const UE::Landscape::EditInterfaceTest::FLayout& InLayout, FTestLandscape& OutTestLandscape)
	{
		using namespace UE::Landscape::EditInterfaceTest;

		DestroyLandscape();
		OutTestLandscape = FTestLandscape();
		OutTestLandscape.ComponentSizeQuads = InLayout.NumSubsections * SubsectionSizeQuads;
		OutTestLandscape.MinVertex = InLayout.FirstComponent * OutTestLandscape.ComponentSizeQuads;
		OutTestLandscape.MaxVertex = OutTestLandscape.MinVertex + NumComponentsPerAxis * OutTestLandscape.ComponentSizeQuads;
		const int32 SizeVerts = NumComponentsPerAxis * OutTestLandscape.ComponentSizeQuads + 1;

		TArray<uint16> HeightData;
		HeightData.Init(InitialHeight, SizeVerts * SizeVerts);
		TMap<FGuid, TArray<uint16>> HeightDataPerLayer;
		HeightDataPerLayer.Add(FGuid(), MoveTemp(HeightData));
		TMap<FGuid, TArray<FLandscapeImportLayerInfo>> MaterialLayerDataPerLayer;
		MaterialLayerDataPerLayer.Add(FGuid(), TArray<FLandscapeImportLayerInfo>());

		Landscape = ScopedEditorWorld->GetWorld()->SpawnActor<ALandscape>(FVector::ZeroVector, FRotator::ZeroRotator);
		if (!Assert.IsNotNull(Landscape, FString::Printf(TEXT("%s : failed to spawn the landscape"), InLayout.Name)))
		{
			return false;
		}
		const int32 MinVertex = OutTestLandscape.MinVertex;
		const int32 MaxVertex = OutTestLandscape.MaxVertex;
		Landscape->Import(FGuid::NewGuid(), MinVertex, MinVertex, MaxVertex, MaxVertex, InLayout.NumSubsections, SubsectionSizeQuads,
			HeightDataPerLayer, nullptr, MaterialLayerDataPerLayer, ELandscapeImportAlphamapType::Additive, TArrayView<const FLandscapeLayer>());
		OutTestLandscape.Landscape = Landscape;

		const ULandscapeEditLayerBase* EditLayer = Landscape->GetEditLayerConst(0);
		if (!Assert.IsTrue(Landscape->LandscapeComponents.Num() == NumComponentsPerAxis * NumComponentsPerAxis,
				FString::Printf(TEXT("%s : the landscape has %d components"), InLayout.Name, Landscape->LandscapeComponents.Num()))
			|| !Assert.IsNotNull(EditLayer, FString::Printf(TEXT("%s : the landscape has no edit layer"), InLayout.Name)))
		{
			return false;
		}
		OutTestLandscape.EditLayerGuid = EditLayer->GetGuid();
		for (const ULandscapeComponent* Component : Landscape->LandscapeComponents)
		{
			// GetHeightmap falls back to the final heightmap for a component that has no data for the edit layer
			if (!Assert.IsNotNull(Component->GetLayerData(OutTestLandscape.EditLayerGuid),
				FString::Printf(TEXT("%s : a component has no data for the edit layer"), InLayout.Name)))
			{
				return false;
			}
		}

		// The first update after an import only initializes the edit layers and their resources
		return !FApp::CanEverRender()
			|| Assert.IsTrue(UE::Landscape::TestUtils::Merge(*Landscape),
				FString::Printf(TEXT("%s : the imported landscape did not get up to date"), InLayout.Name));
	}

	/**
	 * Compares every component's copy of every vertex with the height InGetExpectedHeight returns for it
	 * @return a description of the mismatches, empty when there are none
	 */
	FString FindMismatch(const FTestLandscape& InTestLandscape, UE::Landscape::EditInterfaceTest::EHeightmapKind InHeightmapKind,
		TFunctionRef<uint16(const FComponentHeights& InComponentHeights, const FIntPoint& InVertex)> InGetExpectedHeight) const
	{
		using namespace UE::Landscape::EditInterfaceTest;

		const bool bIsMerged = (InHeightmapKind == EHeightmapKind::Merged);
		const FGuid HeightmapGuid = bIsMerged ? FGuid() : InTestLandscape.EditLayerGuid;
		TArray<FComponentHeights> AllComponentHeights;
		if (!UE::Landscape::TestUtils::ReadComponentHeights(*InTestLandscape.Landscape->GetLandscapeInfo(), HeightmapGuid, AllComponentHeights))
		{
			return TEXT("a heightmap could not be read");
		}

		int32 NumMismatches = 0;
		FString FirstMismatch;
		for (const FComponentHeights& ComponentHeights : AllComponentHeights)
		{
			const int32 NumTexelsPerAxis = ComponentHeights.GetNumTexelsPerAxis();
			for (int32 TexelY = 0; TexelY < NumTexelsPerAxis; ++TexelY)
			{
				for (int32 TexelX = 0; TexelX < NumTexelsPerAxis; ++TexelX)
				{
					const FIntPoint Vertex = ComponentHeights.GetVertex(TexelX, TexelY);
					const uint16 ExpectedHeight = InGetExpectedHeight(ComponentHeights, Vertex);
					const uint16 Height = ComponentHeights.GetHeight(TexelX, TexelY);
					if (Height != ExpectedHeight)
					{
						if (NumMismatches == 0)
						{
							FirstMismatch = FString::Printf(
								TEXT("vertex (%d, %d) is %d instead of %d in the %s heightmap of the component at (%d, %d)"),
								Vertex.X, Vertex.Y, Height, ExpectedHeight, bIsMerged ? TEXT("final") : TEXT("edit layer"),
								ComponentHeights.SectionBase.X, ComponentHeights.SectionBase.Y);
						}
						++NumMismatches;
					}
				}
			}
		}

		return (NumMismatches > 0) ? FString::Printf(TEXT("%d wrong vertex copies, the first : %s"), NumMismatches, *FirstMismatch) : FString();
	}

	// Reports a mismatch, if there is one, and lets the test go on to its next case
	void ExpectNoMismatch(const FString& InCaseName, const FString& InMismatch)
	{
		if (!InMismatch.IsEmpty())
		{
			TestRunner->AddError(FString::Printf(TEXT("%s : %s"), *InCaseName, *InMismatch));
		}
	}

	TEST_METHOD(SetHeightData_WritesEveryCopyOfTheVerticesOfTheRegionAndNothingElse)
	{
		using namespace UE::Landscape::EditInterfaceTest;

		const bool bCanMerge = FApp::CanEverRender();
		if (!bCanMerge)
		{
			TestRunner->AddInfo(TEXT("The merged result is not checked: the edit layers merge needs a GPU."));
		}

		for (const FLayout& Layout : Layouts)
		{
			for (const FRegionCase& RegionCase : RegionCases)
			{
				FTestLandscape TestLandscape;
				if (!CreateLandscape(Layout, TestLandscape))
				{
					return;
				}

				const FIntRect Region = TestLandscape.GetRegion(RegionCase);
				const FString CaseName = FString::Printf(TEXT("%s, %s %s"), Layout.Name, RegionCase.Name, *Region.ToString());
				{
					// The way the import and the sculpting tools write
					const TArray<uint16> Heights = MakeWrittenHeights(Region);
					const FScopedSetLandscapeEditingLayer Scope(Landscape, TestLandscape.EditLayerGuid,
						[this] { Landscape->RequestLayersContentUpdate(ELandscapeLayerUpdateMode::Update_Heightmap_All); });
					FHeightmapAccessor</*bInUseInterp = */false> HeightmapAccessor(Landscape->GetLandscapeInfo());
					HeightmapAccessor.SetData(Region.Min.X, Region.Min.Y, Region.Max.X, Region.Max.Y, Heights.GetData());
				}

				const auto GetExpectedHeight = [&Region](const FComponentHeights&, const FIntPoint& InVertex)
				{
					return IsInRegion(Region, InVertex) ? GetWrittenHeight(InVertex) : InitialHeight;
				};
				ExpectNoMismatch(CaseName, FindMismatch(TestLandscape, EHeightmapKind::EditLayer, GetExpectedHeight));

				if (bCanMerge)
				{
					if (UE::Landscape::TestUtils::Merge(*Landscape))
					{
						ExpectNoMismatch(CaseName, FindMismatch(TestLandscape, EHeightmapKind::Merged, GetExpectedHeight));
					}
					else
					{
						TestRunner->AddError(FString::Printf(TEXT("%s : the landscape did not get up to date"), *CaseName));
					}
				}
			}
		}
	}

	// For a caller that fills in a new component with the heights its neighbors already hold, as the Add Component tool does
	TEST_METHOD(SetComponentHeightData_WritesTheComponentAndLeavesItsNeighborsAlone)
	{
		using namespace UE::Landscape::EditInterfaceTest;

		for (const FLayout& Layout : Layouts)
		{
			FTestLandscape TestLandscape;
			if (!CreateLandscape(Layout, TestLandscape))
			{
				return;
			}

			// The middle component, with a region that reaches one vertex into its neighbors on every side
			const int32 ComponentSize = TestLandscape.ComponentSizeQuads;
			const FIntPoint SectionBase(TestLandscape.MinVertex + ComponentSize, TestLandscape.MinVertex + ComponentSize);
			const ULandscapeComponent* WrittenComponent = Landscape->GetLandscapeInfo()->XYtoComponentMap.FindRef(SectionBase / ComponentSize);
			ASSERT_THAT(IsNotNull(WrittenComponent, Layout.Name));
			ASSERT_THAT(IsTrue(WrittenComponent->GetSectionBase() == SectionBase, Layout.Name));
			const FIntRect Region(SectionBase - FIntPoint(1, 1), SectionBase + FIntPoint(ComponentSize + 1, ComponentSize + 1));
			const TArray<uint16> Heights = MakeWrittenHeights(Region);
			{
				// Modify() only records an object inside a transaction
				const FScopedTransaction Transaction(INVTEXT("LandscapeEditInterface test"));
				const FScopedSetLandscapeEditingLayer Scope(Landscape, TestLandscape.EditLayerGuid);
				FLandscapeEditDataInterface LandscapeEdit(Landscape->GetLandscapeInfo(), TestLandscape.EditLayerGuid);
				LandscapeEdit.SetComponentHeightData(WrittenComponent, Region.Min.X, Region.Min.Y, Region.Max.X, Region.Max.Y, Heights.GetData(),
					/*InStride = */0);
			}

			const auto GetExpectedHeight = [&SectionBase](const FComponentHeights& InComponentHeights, const FIntPoint& InVertex)
			{
				return (InComponentHeights.SectionBase == SectionBase) ? GetWrittenHeight(InVertex) : InitialHeight;
			};
			ExpectNoMismatch(Layout.Name, FindMismatch(TestLandscape, EHeightmapKind::EditLayer, GetExpectedHeight));

			// A component that is not modified is neither dirtied nor part of what an undo has to restore
			const TArray<UObject*> ModifiedObjects = UE::Landscape::TestUtils::GetObjectsOfLastTransaction();
			ASSERT_THAT(IsTrue(ModifiedObjects.Contains(WrittenComponent),
				FString::Printf(TEXT("%s : the written component was not modified"), Layout.Name)));
			for (const ULandscapeComponent* Component : Landscape->LandscapeComponents)
			{
				ASSERT_THAT(IsTrue((Component == WrittenComponent) || !ModifiedObjects.Contains(Component),
					FString::Printf(TEXT("%s : the component at %s was modified"), Layout.Name, *Component->GetSectionBase().ToString())));
			}
		}
	}

	// Gives every component its own heights for the vertices it stores : see FTestLandscape::GetComponentHeight
	void WriteComponentHeights(const FTestLandscape& InTestLandscape)
	{
		const int32 ComponentSize = InTestLandscape.ComponentSizeQuads;
		const FScopedSetLandscapeEditingLayer Scope(Landscape, InTestLandscape.EditLayerGuid);
		FLandscapeEditDataInterface LandscapeEdit(Landscape->GetLandscapeInfo(), InTestLandscape.EditLayerGuid);
		for (const ULandscapeComponent* Component : Landscape->LandscapeComponents)
		{
			const FIntPoint SectionBase = Component->GetSectionBase();
			TArray<uint16> Heights;
			Heights.Reserve((ComponentSize + 1) * (ComponentSize + 1));
			for (int32 Y = SectionBase.Y; Y <= SectionBase.Y + ComponentSize; ++Y)
			{
				for (int32 X = SectionBase.X; X <= SectionBase.X + ComponentSize; ++X)
				{
					Heights.Add(InTestLandscape.GetComponentHeight(SectionBase, FIntPoint(X, Y)));
				}
			}
			LandscapeEdit.SetComponentHeightData(Component, SectionBase.X, SectionBase.Y, SectionBase.X + ComponentSize, SectionBase.Y + ComponentSize,
				Heights.GetData(), /*InStride = */0);
		}
	}

	ULandscapeComponent* GetMiddleComponent(const FTestLandscape& InTestLandscape) const
	{
		const int32 ComponentSize = InTestLandscape.ComponentSizeQuads;
		const FIntPoint SectionBase(InTestLandscape.MinVertex + ComponentSize, InTestLandscape.MinVertex + ComponentSize);
		return Landscape->GetLandscapeInfo()->XYtoComponentMap.FindRef(SectionBase / ComponentSize);
	}

	/**
	 * When several components store a vertex, a read returns the copy of the upper-left one, which is the copy the edit layers merge keeps (see
	 * FMergeRenderBatch::ComputeComponentLinearIndex), whether or not the region covers the quads of that component
	 * @return the section base of the component whose copy of InVertex a read has to return, unset when no component stores it
	 */
	TOptional<FIntPoint> FindSectionBaseToRead(const FTestLandscape& InTestLandscape, const FIntPoint& InVertex) const
	{
		using namespace UE::Landscape::EditInterfaceTest;

		const int32 ComponentSize = InTestLandscape.ComponentSizeQuads;
		TOptional<FIntPoint> ComponentToRead;
		for (const TPair<FIntPoint, ULandscapeComponent*>& Component : InTestLandscape.Landscape->GetLandscapeInfo()->XYtoComponentMap)
		{
			const FIntPoint SectionBase = Component.Key * ComponentSize;
			if (!IsInRegion(FIntRect(SectionBase, SectionBase + FIntPoint(ComponentSize, ComponentSize)), InVertex))
			{
				continue;
			}

			const bool bHasPriority = !ComponentToRead.IsSet()
				|| (Component.Key.Y < ComponentToRead->Y) || ((Component.Key.Y == ComponentToRead->Y) && (Component.Key.X < ComponentToRead->X));
			if (bHasPriority)
			{
				ComponentToRead = Component.Key;
			}
		}

		return ComponentToRead.IsSet() ? TOptional<FIntPoint>(*ComponentToRead * ComponentSize) : TOptional<FIntPoint>();
	}

	ULandscapeLayerInfoObject* AddTargetLayer(const TCHAR* InLayerName)
	{
		ULandscapeLayerInfoObject* LayerInfo = NewObject<ULandscapeLayerInfoObject>(GetTransientPackage(), NAME_None, RF_Transient);
		LayerInfo->SetLayerName(InLayerName, /*bInModify = */false);
		Landscape->AddTargetLayer(InLayerName, FLandscapeTargetLayerSettings(LayerInfo));
		return LayerInfo;
	}

	// Writes the weights of GetWrittenWeight to InRegion of a layer. A write of weights reaches every copy of a vertex
	void WriteWeights(const FTestLandscape& InTestLandscape, ULandscapeLayerInfoObject* InLayerInfo, const FIntRect& InRegion)
	{
		using namespace UE::Landscape::EditInterfaceTest;

		TArray<uint8> Weights;
		for (int32 Y = InRegion.Min.Y; Y <= InRegion.Max.Y; ++Y)
		{
			for (int32 X = InRegion.Min.X; X <= InRegion.Max.X; ++X)
			{
				Weights.Add(GetWrittenWeight(FIntPoint(X, Y)));
			}
		}
		const FScopedSetLandscapeEditingLayer Scope(Landscape, InTestLandscape.EditLayerGuid);
		FLandscapeEditDataInterface LandscapeEdit(Landscape->GetLandscapeInfo(), InTestLandscape.EditLayerGuid);
		LandscapeEdit.SetAlphaData(InLayerInfo, InRegion.Min.X, InRegion.Min.Y, InRegion.Max.X, InRegion.Max.Y, Weights.GetData(), /*Stride = */0);
	}

	// Gives every component its own weights of a layer for the vertices it stores : see FTestLandscape::GetComponentWeight. A write of weights
	// reaches every registered component that stores a vertex, so each component is written while it is the only one registered
	void WriteComponentWeights(const FTestLandscape& InTestLandscape, ULandscapeLayerInfoObject* InLayerInfo)
	{
		ULandscapeInfo* LandscapeInfo = Landscape->GetLandscapeInfo();
		const int32 ComponentSize = InTestLandscape.ComponentSizeQuads;
		TArray<ULandscapeComponent*> Components;
		for (ULandscapeComponent* Component : Landscape->LandscapeComponents)
		{
			Components.Add(Component);
			LandscapeInfo->UnregisterActorComponent(Component);
		}

		for (ULandscapeComponent* Component : Components)
		{
			LandscapeInfo->RegisterActorComponent(Component);
			const FIntPoint SectionBase = Component->GetSectionBase();
			TArray<uint8> Weights;
			Weights.Reserve((ComponentSize + 1) * (ComponentSize + 1));
			for (int32 Y = SectionBase.Y; Y <= SectionBase.Y + ComponentSize; ++Y)
			{
				for (int32 X = SectionBase.X; X <= SectionBase.X + ComponentSize; ++X)
				{
					Weights.Add(InTestLandscape.GetComponentWeight(SectionBase, FIntPoint(X, Y)));
				}
			}
			{
				const FScopedSetLandscapeEditingLayer Scope(Landscape, InTestLandscape.EditLayerGuid);
				FLandscapeEditDataInterface LandscapeEdit(LandscapeInfo, InTestLandscape.EditLayerGuid);
				LandscapeEdit.SetAlphaData(InLayerInfo, SectionBase.X, SectionBase.Y, SectionBase.X + ComponentSize, SectionBase.Y + ComponentSize,
					Weights.GetData(), /*Stride = */0);
			}
			LandscapeInfo->UnregisterActorComponent(Component);
		}

		for (ULandscapeComponent* Component : Components)
		{
			LandscapeInfo->RegisterActorComponent(Component);
		}
	}

	FIntRect GetWholeRegion(const FTestLandscape& InTestLandscape) const
	{
		return FIntRect(InTestLandscape.MinVertex, InTestLandscape.MinVertex, InTestLandscape.MaxVertex, InTestLandscape.MaxVertex);
	}

	/**
	 * Compares what a read of InRegion returned with the value InGetExpectedValue returns for each of its vertices, unset for a vertex that
	 * no component stores
	 * @param bInCheckUnstoredVertices True for a read that must not return the vertices no component stores, false for one that interpolates them
	 * @return a description of the mismatches, empty when there are none
	 */
	template <typename ValueType>
	FString FindReadMismatch(const FIntRect& InRegion, const TMap<FIntPoint, ValueType>& InReadValues, const bool bInCheckUnstoredVertices,
		TFunctionRef<TOptional<ValueType>(const FIntPoint& InVertex)> InGetExpectedValue) const
	{
		int32 NumMismatches = 0;
		FString FirstMismatch;
		for (int32 Y = InRegion.Min.Y; Y <= InRegion.Max.Y; ++Y)
		{
			for (int32 X = InRegion.Min.X; X <= InRegion.Max.X; ++X)
			{
				const TOptional<ValueType> ExpectedValue = InGetExpectedValue(FIntPoint(X, Y));
				const ValueType* ReadValue = InReadValues.Find(FIntPoint(X, Y));
				FString Mismatch;
				if (ExpectedValue.IsSet() && (ReadValue == nullptr))
				{
					Mismatch = TEXT("was not read");
				}
				else if (ExpectedValue.IsSet() && (*ReadValue != *ExpectedValue))
				{
					Mismatch = FString::Printf(TEXT("was read as %d instead of %d"), *ReadValue, *ExpectedValue);
				}
				else if (bInCheckUnstoredVertices && !ExpectedValue.IsSet() && (ReadValue != nullptr))
				{
					Mismatch = TEXT("was read though no component stores it");
				}

				if (!Mismatch.IsEmpty())
				{
					if (NumMismatches == 0)
					{
						FirstMismatch = FString::Printf(TEXT("vertex (%d, %d) %s"), X, Y, *Mismatch);
					}
					++NumMismatches;
				}
			}
		}

		return (NumMismatches > 0) ? FString::Printf(TEXT("%d wrong vertices, the first : %s"), NumMismatches, *FirstMismatch) : FString();
	}

	/**
	 * Reads every region of RegionCases with every component of the landscape, and then with each component in turn missing, as it is for a
	 * read when it is deleted or not loaded
	 * @param InFindReadMismatch Reads a region and returns a description of what is wrong with the result, empty when nothing is
	 */
	void ExpectNoMismatchInReads(const UE::Landscape::EditInterfaceTest::FLayout& InLayout, const FTestLandscape& InTestLandscape,
		TFunctionRef<FString(const FIntRect& InRegion)> InFindReadMismatch)
	{
		using namespace UE::Landscape::EditInterfaceTest;

		ULandscapeInfo* LandscapeInfo = Landscape->GetLandscapeInfo();
		TArray<ULandscapeComponent*> MissingComponents = { nullptr };
		for (ULandscapeComponent* Component : Landscape->LandscapeComponents)
		{
			MissingComponents.Add(Component);
		}

		for (ULandscapeComponent* MissingComponent : MissingComponents)
		{
			if (MissingComponent != nullptr)
			{
				LandscapeInfo->UnregisterActorComponent(MissingComponent);
			}

			const FString MissingComponentName = (MissingComponent != nullptr)
				? FString::Printf(TEXT("without the component at %s"), *MissingComponent->GetSectionBase().ToString())
				: FString(TEXT("with every component"));
			for (const FRegionCase& RegionCase : RegionCases)
			{
				const FIntRect Region = InTestLandscape.GetRegion(RegionCase);
				ExpectNoMismatch(FString::Printf(TEXT("%s, %s, %s %s"), InLayout.Name, *MissingComponentName, RegionCase.Name, *Region.ToString()),
					InFindReadMismatch(Region));
			}

			if (MissingComponent != nullptr)
			{
				LandscapeInfo->RegisterActorComponent(MissingComponent);
			}
		}
	}

	// A vertex on the border of a region is also stored by the components across that border, whose quads the region doesn't cover : the upper-left
	// one has priority, and when the region starts on the last row or column of the landscape, or borders a component that is deleted or not loaded,
	// one of those is the only one to store it. Every component is given different heights, which tells the copy a read returned
	TEST_METHOD(GetHeightDataFast_ReadsEveryVertexOfTheRegionFromTheUpperLeftComponentThatStoresIt)
	{
		using namespace UE::Landscape::EditInterfaceTest;

		for (const FLayout& Layout : Layouts)
		{
			FTestLandscape TestLandscape;
			if (!CreateLandscape(Layout, TestLandscape))
			{
				return;
			}
			WriteComponentHeights(TestLandscape);

			ExpectNoMismatchInReads(Layout, TestLandscape, [this, &TestLandscape](const FIntRect& InRegion)
			{
				TMap<FIntPoint, uint16> ReadHeights;
				{
					FLandscapeEditDataInterface LandscapeEdit(Landscape->GetLandscapeInfo(), TestLandscape.EditLayerGuid);
					LandscapeEdit.GetHeightDataFast(InRegion.Min.X, InRegion.Min.Y, InRegion.Max.X, InRegion.Max.Y, ReadHeights);
				}

				return FindReadMismatch<uint16>(InRegion, ReadHeights, /*bInCheckUnstoredVertices = */true, [this, &TestLandscape](const FIntPoint& InVertex)
				{
					const TOptional<FIntPoint> SectionBase = FindSectionBaseToRead(TestLandscape, InVertex);
					return SectionBase.IsSet() ? TOptional<uint16>(TestLandscape.GetComponentHeight(*SectionBase, InVertex)) : TOptional<uint16>();
				});
			});
		}
	}

	// Same as GetHeightDataFast, except that the vertices no component stores are interpolated
	TEST_METHOD(GetHeightData_ReadsEveryVertexOfTheRegionThatAComponentStoresFromTheUpperLeftOne)
	{
		using namespace UE::Landscape::EditInterfaceTest;

		for (const FLayout& Layout : Layouts)
		{
			FTestLandscape TestLandscape;
			if (!CreateLandscape(Layout, TestLandscape))
			{
				return;
			}
			WriteComponentHeights(TestLandscape);

			ExpectNoMismatchInReads(Layout, TestLandscape, [this, &TestLandscape](const FIntRect& InRegion)
			{
				TMap<FIntPoint, uint16> ReadHeights;
				{
					FLandscapeEditDataInterface LandscapeEdit(Landscape->GetLandscapeInfo(), TestLandscape.EditLayerGuid);
					int32 X1 = InRegion.Min.X;
					int32 Y1 = InRegion.Min.Y;
					int32 X2 = InRegion.Max.X;
					int32 Y2 = InRegion.Max.Y;
					LandscapeEdit.GetHeightData(X1, Y1, X2, Y2, ReadHeights);
				}

				return FindReadMismatch<uint16>(InRegion, ReadHeights, /*bInCheckUnstoredVertices = */false, [this, &TestLandscape](const FIntPoint& InVertex)
				{
					const TOptional<FIntPoint> SectionBase = FindSectionBaseToRead(TestLandscape, InVertex);
					return SectionBase.IsSet() ? TOptional<uint16>(TestLandscape.GetComponentHeight(*SectionBase, InVertex)) : TOptional<uint16>();
				});
			});
		}
	}

	// Every component is given different weights, which tells the copy a read returned
	TEST_METHOD(GetWeightDataFast_ReadsEveryVertexOfTheRegionFromTheUpperLeftComponentThatStoresIt)
	{
		using namespace UE::Landscape::EditInterfaceTest;

		for (const FLayout& Layout : Layouts)
		{
			FTestLandscape TestLandscape;
			if (!CreateLandscape(Layout, TestLandscape))
			{
				return;
			}

			ULandscapeLayerInfoObject* LayerInfo = AddTargetLayer(TEXT("Layer"));
			WriteComponentWeights(TestLandscape, LayerInfo);

			ExpectNoMismatchInReads(Layout, TestLandscape, [this, &TestLandscape, LayerInfo](const FIntRect& InRegion)
			{
				TMap<FIntPoint, uint8> ReadWeights;
				{
					FLandscapeEditDataInterface LandscapeEdit(Landscape->GetLandscapeInfo(), TestLandscape.EditLayerGuid);
					LandscapeEdit.GetWeightDataFast(LayerInfo, InRegion.Min.X, InRegion.Min.Y, InRegion.Max.X, InRegion.Max.Y, ReadWeights);
				}

				return FindReadMismatch<uint8>(InRegion, ReadWeights, /*bInCheckUnstoredVertices = */true, [this, &TestLandscape](const FIntPoint& InVertex)
				{
					const TOptional<FIntPoint> SectionBase = FindSectionBaseToRead(TestLandscape, InVertex);
					return SectionBase.IsSet() ? TOptional<uint8>(TestLandscape.GetComponentWeight(*SectionBase, InVertex)) : TOptional<uint8>();
				});
			});
		}
	}

	// Same as GetWeightDataFast, except that the vertices no component stores are interpolated
	TEST_METHOD(GetWeightData_ReadsEveryVertexOfTheRegionThatAComponentStoresFromTheUpperLeftOne)
	{
		using namespace UE::Landscape::EditInterfaceTest;

		for (const FLayout& Layout : Layouts)
		{
			FTestLandscape TestLandscape;
			if (!CreateLandscape(Layout, TestLandscape))
			{
				return;
			}

			ULandscapeLayerInfoObject* LayerInfo = AddTargetLayer(TEXT("Layer"));
			WriteComponentWeights(TestLandscape, LayerInfo);

			ExpectNoMismatchInReads(Layout, TestLandscape, [this, &TestLandscape, LayerInfo](const FIntRect& InRegion)
			{
				TMap<FIntPoint, uint8> ReadWeights;
				{
					FLandscapeEditDataInterface LandscapeEdit(Landscape->GetLandscapeInfo(), TestLandscape.EditLayerGuid);
					int32 X1 = InRegion.Min.X;
					int32 Y1 = InRegion.Min.Y;
					int32 X2 = InRegion.Max.X;
					int32 Y2 = InRegion.Max.Y;
					LandscapeEdit.GetWeightData(LayerInfo, X1, Y1, X2, Y2, ReadWeights);
				}

				return FindReadMismatch<uint8>(InRegion, ReadWeights, /*bInCheckUnstoredVertices = */false, [this, &TestLandscape](const FIntPoint& InVertex)
				{
					const TOptional<FIntPoint> SectionBase = FindSectionBaseToRead(TestLandscape, InVertex);
					return SectionBase.IsSet() ? TOptional<uint8>(TestLandscape.GetComponentWeight(*SectionBase, InVertex)) : TOptional<uint8>();
				});
			});
		}
	}

	// The edit layers merge keeps all the layers of a vertex from one component : a layer that only another component sharing the vertex has is
	// not part of it
	TEST_METHOD(GetWeightDataFast_OfAllLayers_ReturnsNoWeightOfALayerTheComponentItReadsAVertexFromDoesNotHave)
	{
		using namespace UE::Landscape::EditInterfaceTest;

		for (const FLayout& Layout : Layouts)
		{
			FTestLandscape TestLandscape;
			if (!CreateLandscape(Layout, TestLandscape))
			{
				return;
			}

			ULandscapeInfo* LandscapeInfo = Landscape->GetLandscapeInfo();
			ULandscapeLayerInfoObject* FirstLayerInfo = AddTargetLayer(TEXT("FirstLayer"));
			ULandscapeLayerInfoObject* SecondLayerInfo = AddTargetLayer(TEXT("SecondLayer"));
			WriteWeights(TestLandscape, FirstLayerInfo, GetWholeRegion(TestLandscape));

			// Only the middle component gets the second layer, the copies its neighbors store of its edge vertices are kept out of the write
			ULandscapeComponent* MiddleComponent = GetMiddleComponent(TestLandscape);
			ASSERT_THAT(IsNotNull(MiddleComponent, Layout.Name));
			const FIntPoint SectionBase = MiddleComponent->GetSectionBase();
			const FIntRect MiddleRegion(SectionBase, SectionBase + FIntPoint(TestLandscape.ComponentSizeQuads, TestLandscape.ComponentSizeQuads));
			TArray<ULandscapeComponent*> Neighbors;
			for (ULandscapeComponent* Component : Landscape->LandscapeComponents)
			{
				if (Component != MiddleComponent)
				{
					Neighbors.Add(Component);
					LandscapeInfo->UnregisterActorComponent(Component);
				}
			}
			WriteWeights(TestLandscape, SecondLayerInfo, MiddleRegion);
			for (ULandscapeComponent* Neighbor : Neighbors)
			{
				LandscapeInfo->RegisterActorComponent(Neighbor);
				const bool bHasSecondLayer = Neighbor->GetWeightmapLayerAllocations(TestLandscape.EditLayerGuid).ContainsByPredicate(
					[SecondLayerInfo](const FWeightmapLayerAllocationInfo& InAllocation) { return InAllocation.LayerInfo == SecondLayerInfo; });
				ASSERT_THAT(IsFalse(bHasSecondLayer, FString::Printf(TEXT("%s : the component at %s has the second layer"), Layout.Name, *Neighbor->GetSectionBase().ToString())));
			}

			const int32 FirstLayerIndex = LandscapeInfo->GetLayerInfoIndex(FirstLayerInfo);
			const int32 SecondLayerIndex = LandscapeInfo->GetLayerInfoIndex(SecondLayerInfo);
			ASSERT_THAT(IsTrue((FirstLayerIndex != INDEX_NONE) && (SecondLayerIndex != INDEX_NONE), Layout.Name));

			TMap<FIntPoint, TArray<uint8>> ReadWeights;
			{
				FLandscapeEditDataInterface LandscapeEdit(LandscapeInfo, TestLandscape.EditLayerGuid);
				LandscapeEdit.GetWeightDataFast(/*LayerInfo = */nullptr, MiddleRegion.Min.X, MiddleRegion.Min.Y, MiddleRegion.Max.X, MiddleRegion.Max.Y, ReadWeights);
			}

			int32 NumMismatches = 0;
			FString FirstMismatch;
			for (int32 Y = MiddleRegion.Min.Y; Y <= MiddleRegion.Max.Y; ++Y)
			{
				for (int32 X = MiddleRegion.Min.X; X <= MiddleRegion.Max.X; ++X)
				{
					const FIntPoint Vertex(X, Y);
					const TArray<uint8>* Weights = ReadWeights.Find(Vertex);
					// The middle component rebalances the first layer where it writes the second one : only a neighbor's copy of it is known
					const TOptional<FIntPoint> ReadSectionBase = FindSectionBaseToRead(TestLandscape, Vertex);
					const bool bIsReadFromMiddle = ReadSectionBase.IsSet() && (*ReadSectionBase == SectionBase);
					FString Mismatch;
					if ((Weights == nullptr) || !Weights->IsValidIndex(FirstLayerIndex) || !Weights->IsValidIndex(SecondLayerIndex))
					{
						Mismatch = TEXT("was not read");
					}
					else if ((*Weights)[SecondLayerIndex] != (bIsReadFromMiddle ? GetWrittenWeight(Vertex) : 0))
					{
						Mismatch = FString::Printf(TEXT("has a weight of %d in the second layer"), (*Weights)[SecondLayerIndex]);
					}
					else if (!bIsReadFromMiddle && ((*Weights)[FirstLayerIndex] != GetWrittenWeight(Vertex)))
					{
						Mismatch = FString::Printf(TEXT("has a weight of %d instead of %d in the first layer"), (*Weights)[FirstLayerIndex], GetWrittenWeight(Vertex));
					}

					if (!Mismatch.IsEmpty())
					{
						if (NumMismatches == 0)
						{
							FirstMismatch = FString::Printf(TEXT("vertex (%d, %d) %s"), X, Y, *Mismatch);
						}
						++NumMismatches;
					}
				}
			}
			ExpectNoMismatch(Layout.Name, (NumMismatches > 0) ? FString::Printf(TEXT("%d wrong vertices, the first : %s"), NumMismatches, *FirstMismatch) : FString());
		}
	}

	// A component gets a heightmap of its own when it is deleted or moved to another landscape proxy : that copies what the component stores
	TEST_METHOD(SplitHeightmap_KeepsTheHeightsOfTheComponentAndLeavesItsNeighborsAlone)
	{
		using namespace UE::Landscape::EditInterfaceTest;

		for (const FLayout& Layout : Layouts)
		{
			FTestLandscape TestLandscape;
			if (!CreateLandscape(Layout, TestLandscape))
			{
				return;
			}
			WriteComponentHeights(TestLandscape);

			ULandscapeComponent* SplitComponent = GetMiddleComponent(TestLandscape);
			ASSERT_THAT(IsNotNull(SplitComponent, Layout.Name));
			{
				// Modify() only records an object inside a transaction
				const FScopedTransaction Transaction(INVTEXT("LandscapeEditInterface test"));
				ALandscape::SplitHeightmap(SplitComponent);
			}

			ExpectNoMismatch(Layout.Name, FindMismatch(TestLandscape, EHeightmapKind::EditLayer,
				[&TestLandscape](const FComponentHeights& InComponentHeights, const FIntPoint& InVertex)
				{
					return TestLandscape.GetComponentHeight(InComponentHeights.SectionBase, InVertex);
				}));

			const TArray<UObject*> ModifiedObjects = UE::Landscape::TestUtils::GetObjectsOfLastTransaction();
			for (const ULandscapeComponent* Component : Landscape->LandscapeComponents)
			{
				ASSERT_THAT(IsTrue((Component == SplitComponent) || !ModifiedObjects.Contains(Component),
					FString::Printf(TEXT("%s : the component at %s was modified"), Layout.Name, *Component->GetSectionBase().ToString())));
			}
		}
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MetaHumanRigEvaluatedState.h"
#include "MetaHumanSkeletalMeshEditTool.h"
#include "MetaHumanSkeletalMeshEditToolConfig.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "SkeletalMeshEditToolTestUtils.h"
#include "Tools/CharacterEditAssetLock.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(FMetaHumanSkeletalMeshEditToolScriptingSpec,
	"MetaHuman.TechTools.SkeletalMeshEditTool.Scripting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

	using FEditState = UMetaHumanSkeletalMeshEditTool::FEditState;

	// Script edits run the same solver calls as the edits they are compared with, so their results match exactly.
	static constexpr float SameEditTolerance = 0.0f;
	// Edits are driven by a few millimeters or more; anything under a hundredth of a millimeter is solver noise.
	static constexpr float ChangedTolerance = 1.0e-3f;
	static constexpr float RestoredTolerance = 1.0e-3f;

	/** A tool attached to a stand-in asset, as a host attaches it, so that its script functions run. No mesh targets. */
	struct FScriptedTool
	{
		TStrongObjectPtr<UObject> Asset;
		TSharedPtr<FCharacterEditAssetLock> Lock;
		TStrongObjectPtr<UMetaHumanSkeletalMeshEditTool> Tool;

		bool IsUsable() const { return Tool.IsValid(); }
	};

	/** An empty initial state starts the face from the archetype, adapted to the body, as a new character does. Reports failures. */
	FScriptedTool MakeScriptedTool(const FEditState& InInitialState = FEditState())
	{
		FScriptedTool Scripted;
		const UMetaHumanSkeletalMeshEditToolConfig* Config = UE::MetaHuman::SkelMeshToolTest::GetSharedTestIdentityConfig();
		if (!Config)
		{
			AddError(TEXT("The MetaHuman test identity config is not available"));
			return Scripted;
		}
		TStrongObjectPtr<UMetaHumanSkeletalMeshEditTool> Tool(NewObject<UMetaHumanSkeletalMeshEditTool>(GetTransientPackage()));
		const UMetaHumanSkeletalMeshEditTool::FInitParams InitParams{ .Config = Config, .InitialState = InInitialState };
		if (!Tool->Initialize(InitParams))
		{
			AddError(TEXT("The tool failed to initialize from the MetaHuman test identity config"));
			return Scripted;
		}
		Scripted.Asset = TStrongObjectPtr<UObject>(NewObject<UPackage>(nullptr, MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/FaceScriptingTestAsset")), RF_Transient));
		Scripted.Lock = MakeShared<FCharacterEditAssetLock>(Scripted.Asset.Get());
		Tool->SetAssetLock(Scripted.Lock);
		Scripted.Tool = MoveTemp(Tool);
		return Scripted;
	}

	/**
	 * The face model's region names, in gizmo order, when the tool lists every region that has a handle. A row that picks a
	 * region by gizmo index picks one with a handle: the test face model's neck has none. Otherwise reports an error and
	 * returns none, so that a row can return early.
	 */
	TArray<FName> RequireRegionNames(const FScriptedTool& InScripted)
	{
		const TMap<FName, FVector> Regions = InScripted.Tool->GetFaceRegions();
		const TArray<FName> Names = GetModelRegionNames();
		const TSharedRef<const FMetaHumanCharacterIdentity::FState> State = InScripted.Tool->GetFaceState();
		int32 NumWithHandle = 0;
		for (int32 GizmoIndex = 0; GizmoIndex < Names.Num(); ++GizmoIndex)
		{
			NumWithHandle += State->HasGizmo(GizmoIndex) && Regions.Contains(Names[GizmoIndex]) ? 1 : 0;
		}
		const bool bListsTheRegionsWithHandles = NumWithHandle > 0 && Regions.Num() == NumWithHandle;
		TestTrue(TEXT("The tool lists the face model's regions that have a handle"), bListsTheRegionsWithHandles);
		return bListsTheRegionsWithHandles ? Names : TArray<FName>();
	}

	/** The tool's landmarks. Reports an error when there are none, so that a row can return early on an empty result. */
	TMap<int32, FVector> RequireLandmarks(const FScriptedTool& InScripted)
	{
		const TMap<int32, FVector> Landmarks = InScripted.Tool->ScriptGetFaceLandmarks();
		TestFalse(TEXT("The face has landmarks"), Landmarks.IsEmpty());
		return Landmarks;
	}

	/** The face model's region names, in gizmo order. */
	static TArray<FName> GetModelRegionNames()
	{
		TArray<FName> Names;
		const UMetaHumanSkeletalMeshEditToolConfig* Config = UE::MetaHuman::SkelMeshToolTest::GetSharedTestIdentityConfig();
		const TSharedPtr<UMetaHumanSkeletalMeshEditTool::FIdentityModels> Models = Config ? Config->GetOrBuildIdentityModels() : nullptr;
		if (Models.IsValid() && Models->Face.IsValid())
		{
			for (const FString& Name : Models->Face->GetRegionNames())
			{
				Names.Add(FName(Name));
			}
		}
		return Names;
	}

	/**
	 * Script region positions in gizmo order, to compare with GetFaceGizmos. A region with no handle is not listed, so it
	 * takes InTool's gizmo value. Empty when a region with a handle is missing.
	 */
	static TArray<FVector3f> ToVectors(const TMap<FName, FVector>& InPositions, TNotNull<const UMetaHumanSkeletalMeshEditTool*> InTool)
	{
		const TArray<FName> Names = GetModelRegionNames();
		const TArray<FVector3f> Gizmos = InTool->GetFaceGizmos();
		const TSharedRef<const FMetaHumanCharacterIdentity::FState> State = InTool->GetFaceState();
		TArray<FVector3f> Out;
		for (int32 GizmoIndex = 0; GizmoIndex < Names.Num(); ++GizmoIndex)
		{
			const FVector* Position = InPositions.Find(Names[GizmoIndex]);
			if (State->HasGizmo(GizmoIndex) ? !Position : !Gizmos.IsValidIndex(GizmoIndex))
			{
				return {};
			}
			Out.Add(Position ? FVector3f(*Position) : Gizmos[GizmoIndex]);
		}
		return Out;
	}

	/** Script landmark positions in landmark order, to compare with GetFaceLandmarks. Empty when a landmark is missing. */
	static TArray<FVector3f> ToVectors(const TMap<int32, FVector>& InPositions, TNotNull<const UMetaHumanSkeletalMeshEditTool*> InTool)
	{
		TArray<FVector3f> Out;
		for (const int32 VertexId : InTool->GetFaceState()->GetLandmarkVertexIndices())
		{
			const FVector* Position = InPositions.Find(VertexId);
			if (!Position)
			{
				return {};
			}
			Out.Add(FVector3f(*Position));
		}
		return Out;
	}

	static FSharedBuffer CommittedFace(const FScriptedTool& InScripted)
	{
		return InScripted.Tool->GetCommittedState().FaceStateData;
	}

	/** A head vertex, and its position, that is not a landmark and is off the center line, near a landmark so that it is on the face. */
	static TOptional<TPair<int32, FVector>> FindOffCenterCandidate(TNotNull<const UMetaHumanSkeletalMeshEditTool*> InTool)
	{
		const int32 VerticesAroundALandmark = 16;
		const double MinDistanceFromCenterLine = 1.0;
		const TMap<int32, FVector> Landmarks = InTool->ScriptGetFaceLandmarks();
		for (const TPair<int32, FVector>& Landmark : Landmarks)
		{
			for (const TPair<int32, FVector>& Near : InTool->GetFaceVerticesNear(Landmark.Value, VerticesAroundALandmark))
			{
				if (!Landmarks.Contains(Near.Key) && FMath::Abs(Near.Value.X) > MinDistanceFromCenterLine)
				{
					return Near;
				}
			}
		}
		return {};
	}

	/** A vector with InValue on one axis and 0 on the others, set after construction so that a value that is not finite does not trip the constructor's NaN diagnostic. */
	static FVector MakeAxisVector(const int32 InAxis, const double InValue)
	{
		FVector Out = FVector::ZeroVector;
		Out[InAxis] = InValue;
		return Out;
	}

	/** The face states of blend sources, read with the face model as BlendFace reads them, to pass to the editor's blend call. */
	static TArray<TSharedPtr<const FMetaHumanCharacterIdentity::FState>> ReadBlendSources(TConstArrayView<FEditState> InSources)
	{
		TArray<TSharedPtr<const FMetaHumanCharacterIdentity::FState>> States;
		const UMetaHumanSkeletalMeshEditToolConfig* Config = UE::MetaHuman::SkelMeshToolTest::GetSharedTestIdentityConfig();
		const TSharedPtr<UMetaHumanSkeletalMeshEditTool::FIdentityModels> Models = Config ? Config->GetOrBuildIdentityModels() : nullptr;
		for (const FEditState& Source : InSources)
		{
			TSharedPtr<FMetaHumanCharacterIdentity::FState> State = Models.IsValid() && Models->Face.IsValid() ? Models->Face->CreateState() : nullptr;
			if (!State.IsValid() || !State->Deserialize(Source.FaceStateData))
			{
				return {};
			}
			States.Add(MoveTemp(State));
		}
		return States;
	}

END_DEFINE_SPEC(FMetaHumanSkeletalMeshEditToolScriptingSpec)

void FMetaHumanSkeletalMeshEditToolScriptingSpec::Define()
{
	Describe("Face regions", [this]()
	{
		It("Lists each region that has a handle, by the face model's name, at the position of its gizmo, and no other", [this]()
		{
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Scripted.IsUsable())
			{
				return;
			}
			const TMap<FName, FVector> Regions = Scripted.Tool->GetFaceRegions();
			const TArray<FVector3f> Gizmos = Scripted.Tool->GetFaceGizmos();
			const TArray<FName> Names = GetModelRegionNames();
			const TSharedRef<const FMetaHumanCharacterIdentity::FState> State = Scripted.Tool->GetFaceState();
			if (!TestFalse(TEXT("The face model names its regions"), Names.IsEmpty()))
			{
				return;
			}
			TestFalse(TEXT("An index below 0 has no gizmo"), State->HasGizmo(INDEX_NONE));
			TestFalse(TEXT("An index past the last gizmo has no gizmo"), State->HasGizmo(State->NumGizmos()));

			int32 NumWithHandle = 0;
			TArray<FString> WithoutHandle;
			for (int32 GizmoIndex = 0; GizmoIndex < Names.Num(); ++GizmoIndex)
			{
				const FVector* Position = Regions.Find(Names[GizmoIndex]);
				if (State->HasGizmo(GizmoIndex))
				{
					++NumWithHandle;
					TestTrue(FString::Printf(TEXT("Region %s is listed at the position of gizmo %d"), *Names[GizmoIndex].ToString(), GizmoIndex),
						Position && Gizmos.IsValidIndex(GizmoIndex) && FVector3f(*Position).Equals(Gizmos[GizmoIndex], SameEditTolerance));
				}
				else
				{
					WithoutHandle.Add(Names[GizmoIndex].ToString());
					TestNull(FString::Printf(TEXT("Region %s, which has no handle, is not listed"), *Names[GizmoIndex].ToString()), Position);
					TestTrue(FString::Printf(TEXT("Moving region %s, which has no handle, is refused"), *Names[GizmoIndex].ToString()),
						Scripted.Tool->MoveFaceRegion(Names[GizmoIndex], FVector(0.0, 0.0, 0.5)).IsEmpty());
				}
			}
			TestEqual(TEXT("Only the regions with a handle are listed"), Regions.Num(), NumWithHandle);
			TestFalse(TEXT("No region is unnamed"), Regions.Contains(NAME_None));
			AddInfo(FString::Printf(TEXT("Regions of the test face model with no handle: %s"), WithoutHandle.IsEmpty() ? TEXT("none") : *FString::Join(WithoutHandle, TEXT(", "))));
		});

		It("MoveFaceRegion moves the gizmo of the region it names, as a drag of that gizmo does", [this]()
		{
			const FScriptedTool Scripted = MakeScriptedTool();
			const FScriptedTool Dragged = MakeScriptedTool();
			if (!Scripted.IsUsable() || !Dragged.IsUsable())
			{
				return;
			}
			const TArray<FName> Names = GetModelRegionNames();
			if (!TestFalse(TEXT("The face model names its regions"), Names.IsEmpty()))
			{
				return;
			}
			const TSharedRef<const FMetaHumanCharacterIdentity::FState> State = Scripted.Tool->GetFaceState();
			const FVector3f Delta(0.0f, 0.2f, 0.3f);
			const bool bSymmetric = false;
			for (int32 GizmoIndex = 0; GizmoIndex < Names.Num(); ++GizmoIndex)
			{
				if (!State->HasGizmo(GizmoIndex))
				{
					continue;
				}
				const TArray<FVector3f> Before = Scripted.Tool->GetFaceGizmos();
				Scripted.Tool->MoveFaceRegion(Names[GizmoIndex], FVector(Delta), bSymmetric);
				const TArray<FVector3f> After = Scripted.Tool->GetFaceGizmos();

				Dragged.Tool->BeginInteraction();
				Dragged.Tool->TranslateFaceGizmo(Dragged.Tool->GetFaceState(), GizmoIndex, Delta, bSymmetric);
				Dragged.Tool->EndInteraction();

				int32 MostMoved = INDEX_NONE;
				for (int32 Index = 0; Index < FMath::Min(Before.Num(), After.Num()); ++Index)
				{
					if (MostMoved == INDEX_NONE || FVector3f::Dist(After[Index], Before[Index]) > FVector3f::Dist(After[MostMoved], Before[MostMoved]))
					{
						MostMoved = Index;
					}
				}
				const FString Region = Names[GizmoIndex].ToString();
				TestEqual(FString::Printf(TEXT("Moving region %s moves gizmo %d the most"), *Region, GizmoIndex), MostMoved, GizmoIndex);
				TestTrue(FString::Printf(TEXT("Moving region %s gives the positions of a drag of gizmo %d"), *Region, GizmoIndex),
					UE::MetaHuman::SkelMeshToolTest::CompareVertices(After, Dragged.Tool->GetFaceGizmos(), SameEditTolerance));
			}
		});

		It("TranslateFaceGizmo changes nothing, and reports no change, for an index with no gizmo", [this]()
		{
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Scripted.IsUsable())
			{
				return;
			}
			const TSharedRef<const FMetaHumanCharacterIdentity::FState> State = Scripted.Tool->GetFaceState();
			const TArray<FVector3f> Before = Scripted.Tool->GetFaceGizmos();
			int32 NumFaceChanges = 0;
			const FDelegateHandle FaceChanged = Scripted.Tool->OnFaceStateChanged.AddLambda([&NumFaceChanges]() { ++NumFaceChanges; });
			ON_SCOPE_EXIT
			{
				Scripted.Tool->OnFaceStateChanged.Remove(FaceChanged);
			};
			const bool bSymmetric = true;
			for (const int32 GizmoIndex : { int32(INDEX_NONE), State->NumGizmos() })
			{
				const TArray<FVector3f> Returned = Scripted.Tool->TranslateFaceGizmo(State, GizmoIndex, FVector3f(0.0f, 0.0f, 0.5f), bSymmetric);
				TestTrue(FString::Printf(TEXT("Index %d returns the gizmos as they were"), GizmoIndex), UE::MetaHuman::SkelMeshToolTest::CompareVertices(Returned, Before, SameEditTolerance));
				TestTrue(FString::Printf(TEXT("Index %d leaves the gizmos"), GizmoIndex), UE::MetaHuman::SkelMeshToolTest::CompareVertices(Scripted.Tool->GetFaceGizmos(), Before, SameEditTolerance));
			}
			TestEqual(TEXT("No face change is reported"), NumFaceChanges, 0);
		});

		It("MoveFaceRegion gives the positions and state of the editor's gizmo drag call for the same delta", [this]()
		{
			const FVector3f Deltas[] = { FVector3f(0.0f, 0.0f, 0.5f), FVector3f(30.0f, -20.0f, 40.0f) };
			for (const FVector3f& Delta : Deltas)
			{
				const FScriptedTool Scripted = MakeScriptedTool();
				const FScriptedTool Dragged = MakeScriptedTool();
				if (!Scripted.IsUsable() || !Dragged.IsUsable())
				{
					return;
				}
				const TArray<FName> Names = RequireRegionNames(Scripted);
				if (Names.IsEmpty())
				{
					return;
				}
				const int32 RegionIndex = Names.Num() / 2;
				const TArray<FVector3f> Before = Scripted.Tool->GetFaceGizmos();

				const TMap<FName, FVector> Moved = Scripted.Tool->MoveFaceRegion(Names[RegionIndex], FVector(Delta));

				// An interactive gizmo drag: begin, drag from the press-time state, end.
				const TSharedRef<const FMetaHumanCharacterIdentity::FState> PressState = Dragged.Tool->GetFaceState();
				Dragged.Tool->BeginInteraction();
				const bool bSymmetric = true;
				Dragged.Tool->TranslateFaceGizmo(PressState, RegionIndex, Delta, bSymmetric);
				Dragged.Tool->EndInteraction();

				const FString What = FString::Printf(TEXT("delta (%g, %g, %g)"), Delta.X, Delta.Y, Delta.Z);
				TestTrue(What + TEXT(": the move changes the regions"), UE::MetaHuman::SkelMeshToolTest::VerticesDiffer(ToVectors(Moved, Scripted.Tool.Get()), Before, ChangedTolerance));
				TestTrue(What + TEXT(": the returned positions are the tool's gizmos"), UE::MetaHuman::SkelMeshToolTest::CompareVertices(ToVectors(Moved, Scripted.Tool.Get()), Scripted.Tool->GetFaceGizmos(), SameEditTolerance));
				TestTrue(What + TEXT(": a script move and a drag give the same positions"), UE::MetaHuman::SkelMeshToolTest::CompareVertices(ToVectors(Moved, Scripted.Tool.Get()), Dragged.Tool->GetFaceGizmos(), SameEditTolerance));
				TestTrue(What + TEXT(": a script move and a drag commit the same state"), UE::MetaHuman::SkelMeshToolTest::AreBuffersEqual(CommittedFace(Scripted), CommittedFace(Dragged)));
			}
		});

		It("MoveFaceRegion eases the region to a stop past its bounds", [this]()
		{
			const FScriptedTool Far = MakeScriptedTool();
			const FScriptedTool Farther = MakeScriptedTool();
			if (!Far.IsUsable() || !Farther.IsUsable())
			{
				return;
			}
			const TArray<FName> Names = RequireRegionNames(Far);
			if (Names.IsEmpty())
			{
				return;
			}
			const FName Region = Names[0];
			const FVector Begin = Far.Tool->GetFaceRegions()[Region];

			const FVector FarDelta(100.0, 100.0, 100.0);
			const TMap<FName, FVector> MovedFar = Far.Tool->MoveFaceRegion(Region, FarDelta);
			const TMap<FName, FVector> MovedFarther = Farther.Tool->MoveFaceRegion(Region, 2.0 * FarDelta);
			if (!TestTrue(TEXT("Both moves return the region"), MovedFar.Contains(Region) && MovedFarther.Contains(Region)))
			{
				return;
			}

			// A face region is a few centimeters across, so a region that followed even a tenth of the delta has not stopped.
			const double SameStopTolerance = 1.0e-3;
			const double MaxTravel = 0.1 * FarDelta.Y;
			TestTrue(FString::Printf(TEXT("A 100 cm move moves the region: it went from %s to %s"), *Begin.ToString(), *MovedFar[Region].ToString()),
				FVector::Dist(MovedFar[Region], Begin) > ChangedTolerance);
			TestTrue(FString::Printf(TEXT("A 100 cm move stops near the start: it went from %s to %s"), *Begin.ToString(), *MovedFar[Region].ToString()),
				FVector::Dist(MovedFar[Region], Begin) < MaxTravel);
			TestTrue(FString::Printf(TEXT("A 200 cm move stops where a 100 cm move does: %s and %s"), *MovedFarther[Region].ToString(), *MovedFar[Region].ToString()),
				MovedFarther[Region].Equals(MovedFar[Region], SameStopTolerance));
		});

		It("Refused region moves change nothing", [this]()
		{
			FScriptedTool Scripted = MakeScriptedTool();
			if (!Scripted.IsUsable())
			{
				return;
			}
			const TArray<FName> Names = RequireRegionNames(Scripted);
			if (Names.IsEmpty())
			{
				return;
			}
			const TArray<FVector3f> Before = Scripted.Tool->GetFaceGizmos();
			const FSharedBuffer CommittedBefore = CommittedFace(Scripted);

			TestTrue(TEXT("An unknown region is refused"), Scripted.Tool->MoveFaceRegion(FName("NoSuchRegion"), FVector(0.0, 0.0, 1.0)).IsEmpty());
			TestTrue(TEXT("A delta that is not finite is refused"), Scripted.Tool->MoveFaceRegion(Names[0], MakeAxisVector(1, NAN)).IsEmpty());
			TestTrue(TEXT("A delta beyond 10000 cm is refused"), Scripted.Tool->MoveFaceRegion(Names[0], FVector(0.0, 0.0, 10001.0)).IsEmpty());
			TestTrue(TEXT("A delta beyond the float range is refused"), Scripted.Tool->MoveFaceRegion(Names[0], FVector(0.0, 1.0e39, 0.0)).IsEmpty());
			Scripted.Tool->BeginInteraction();
			TestTrue(TEXT("A move during an editor drag is refused"), Scripted.Tool->MoveFaceRegion(Names[0], FVector(0.0, 0.0, 1.0)).IsEmpty());
			Scripted.Tool->CancelInteraction();
			TestTrue(TEXT("The refusals leave the regions"), UE::MetaHuman::SkelMeshToolTest::CompareVertices(Scripted.Tool->GetFaceGizmos(), Before, SameEditTolerance));
			TestTrue(TEXT("The refusals commit nothing"), UE::MetaHuman::SkelMeshToolTest::AreBuffersEqual(CommittedFace(Scripted), CommittedBefore));

			Scripted.Lock.Reset();
			TestTrue(TEXT("A tool that edits no asset refuses"), Scripted.Tool->MoveFaceRegion(Names[0], FVector(0.0, 0.0, 1.0)).IsEmpty());
			TestTrue(TEXT("A tool that edits no asset lists no regions"), Scripted.Tool->GetFaceRegions().IsEmpty());
		});
	});

	Describe("Face landmarks", [this]()
	{
		It("Lists each landmark by its head-mesh vertex, at that vertex's position", [this]()
		{
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Scripted.IsUsable())
			{
				return;
			}
			const TMap<int32, FVector> Landmarks = RequireLandmarks(Scripted);
			TestEqual(TEXT("Every landmark is listed"), Landmarks.Num(), Scripted.Tool->GetFaceLandmarks().Num());
			for (const TPair<int32, FVector>& Landmark : Landmarks)
			{
				const TMap<int32, FVector> Nearest = Scripted.Tool->GetFaceVerticesNear(Landmark.Value, 1);
				const bool bIsAtItsVertex = Nearest.Num() == 1 && Nearest.Contains(Landmark.Key) && Nearest[Landmark.Key].Equals(Landmark.Value, SameEditTolerance);
				TestTrue(FString::Printf(TEXT("Landmark %d sits on head vertex %d"), Landmark.Key, Landmark.Key), bIsAtItsVertex);
			}
		});

		It("GetFaceVerticesNear lists the nearest head vertices", [this]()
		{
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Scripted.IsUsable())
			{
				return;
			}
			const TMap<FName, FVector> Regions = Scripted.Tool->GetFaceRegions();
			if (!TestFalse(TEXT("The face has named regions"), Regions.IsEmpty()))
			{
				return;
			}
			const FVector Point = Regions.CreateConstIterator()->Value + FVector(0.0, 1.0, 0.0);
			const int32 Count = 8;
			const int32 WiderCount = 64;
			const TMap<int32, FVector> Near = Scripted.Tool->GetFaceVerticesNear(Point, Count);
			TestEqual(TEXT("The count asked for is listed"), Near.Num(), Count);
			double FarthestListed = 0.0;
			for (const TPair<int32, FVector>& Vertex : Near)
			{
				FarthestListed = FMath::Max(FarthestListed, FVector::Dist(Vertex.Value, Point));
			}
			const TMap<int32, FVector> Wider = Scripted.Tool->GetFaceVerticesNear(Point, WiderCount);
			bool bNoneCloserMissed = Wider.Num() == WiderCount;
			for (const TPair<int32, FVector>& Vertex : Wider)
			{
				bNoneCloserMissed &= Near.Contains(Vertex.Key) || FVector::Dist(Vertex.Value, Point) >= FarthestListed;
			}
			TestTrue(TEXT("No vertex nearer than the listed ones is left out"), bNoneCloserMissed);
		});

		It("FindNearestFaceVertices gives the face vertices that sorting every one by distance puts first, in that order", [this]()
		{
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Scripted.IsUsable())
			{
				return;
			}
			const TSharedRef<const FMetaHumanCharacterIdentity::FState> State = Scripted.Tool->GetFaceState();
			const TArray<FVector3f> Vertices = State->Evaluate().Vertices;
			const TArray<FVector3f> Gizmos = Scripted.Tool->GetFaceGizmos();
			if (!TestFalse(TEXT("The face has gizmos"), Gizmos.IsEmpty()))
			{
				return;
			}
			const UMetaHumanSkeletalMeshEditToolConfig* Config = UE::MetaHuman::SkelMeshToolTest::GetSharedTestIdentityConfig();
			const TSharedPtr<UMetaHumanSkeletalMeshEditTool::FIdentityModels> Models = Config ? Config->GetOrBuildIdentityModels() : nullptr;
			if (!TestTrue(TEXT("The face model is available"), Models.IsValid() && Models->Face.IsValid()))
			{
				return;
			}
			const int32 FaceMeshIndex = 0;
			const int32 NumFaceVertices = Models->Face->GetNumLOD0MeshVertices(FaceMeshIndex);
			const FVector3f Points[] = { Gizmos[0] + FVector3f(0.0f, 1.0f, 0.0f), FVector3f(0.0f, 0.0f, 150.0f), FVector3f(100.0f, 100.0f, 100.0f) };
			for (const FVector3f& Point : Points)
			{
				TArray<TPair<float, int32>> Sorted;
				for (int32 VertexIndex = 0; VertexIndex < NumFaceVertices; ++VertexIndex)
				{
					Sorted.Emplace(FVector3f::DistSquared(State->GetVertex(Vertices, FaceMeshIndex, VertexIndex), Point), VertexIndex);
				}
				Sorted.Sort();
				for (const int32 Count : { 1, 8, NumFaceVertices + 10 })
				{
					TArray<FVector3f> Positions;
					const TArray<int32> Nearest = State->FindNearestFaceVertices(Point, Count, Positions);
					TArray<int32> Expected;
					TArray<FVector3f> ExpectedPositions;
					for (int32 Index = 0; Index < FMath::Min(Count, Sorted.Num()); ++Index)
					{
						Expected.Add(Sorted[Index].Value);
						ExpectedPositions.Add(State->GetVertex(Vertices, FaceMeshIndex, Sorted[Index].Value));
					}
					const FString What = FString::Printf(TEXT("Point %s, count %d"), *Point.ToString(), Count);
					TestEqual(What + TEXT(": the vertices, nearest first"), Nearest, Expected);
					TestTrue(What + TEXT(": their positions"), UE::MetaHuman::SkelMeshToolTest::CompareVertices(Positions, ExpectedPositions, SameEditTolerance));
				}
			}
		});

		It("MoveFaceLandmark moves the landmark toward the delta and commits", [this]()
		{
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Scripted.IsUsable())
			{
				return;
			}
			const TMap<int32, FVector> Before = RequireLandmarks(Scripted);
			if (Before.IsEmpty())
			{
				return;
			}
			const int32 VertexId = Before.CreateConstIterator()->Key;
			const FSharedBuffer CommittedBefore = CommittedFace(Scripted);
			const FVector Delta(0.0, 0.0, 2.0);

			const TMap<int32, FVector> After = Scripted.Tool->MoveFaceLandmark(VertexId, Delta);

			TestTrue(TEXT("The moved landmark is listed"), After.Contains(VertexId));
			const double Moved = After.Contains(VertexId) ? FVector::DotProduct(After[VertexId] - Before[VertexId], Delta.GetSafeNormal()) : 0.0;
			TestTrue(FString::Printf(TEXT("The landmark follows part of the delta (moved %f cm along it)"), Moved), Moved > ChangedTolerance);
			TestTrue(TEXT("The returned positions are the tool's landmarks"), UE::MetaHuman::SkelMeshToolTest::CompareVertices(
				ToVectors(After, Scripted.Tool.Get()), Scripted.Tool->GetFaceLandmarks(), SameEditTolerance));
			TestTrue(TEXT("The move is committed"), UE::MetaHuman::SkelMeshToolTest::BuffersDiffer(CommittedFace(Scripted), CommittedBefore));
		});

		It("AddFaceLandmark takes the nearest head vertex and its mirror, and RemoveFaceLandmark removes both", [this]()
		{
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Scripted.IsUsable())
			{
				return;
			}
			const TOptional<TPair<int32, FVector>> Candidate = FindOffCenterCandidate(Scripted.Tool.Get());
			if (!TestTrue(TEXT("The face has an off-center vertex that is not a landmark"), Candidate.IsSet()))
			{
				return;
			}
			const TMap<int32, FVector> Before = Scripted.Tool->ScriptGetFaceLandmarks();
			const FSharedBuffer CommittedBefore = CommittedFace(Scripted);

			const TArray<int32> Added = Scripted.Tool->ScriptAddFaceLandmark(Candidate->Value + FVector(0.0, 0.01, 0.0));

			if (!TestEqual(TEXT("An off-center add adds the vertex and its mirror"), Added.Num(), 2))
			{
				return;
			}
			TestEqual(TEXT("The first vertex added is the one nearest the point"), Added[0], Candidate->Key);
			const TMap<int32, FVector> WithAdded = Scripted.Tool->ScriptGetFaceLandmarks();
			TestTrue(TEXT("Both added vertices are listed as landmarks"), WithAdded.Contains(Added[0]) && WithAdded.Contains(Added[1]));
			TestEqual(TEXT("The add adds two landmarks"), WithAdded.Num(), Before.Num() + 2);
			if (WithAdded.Contains(Added[0]) && WithAdded.Contains(Added[1]))
			{
				const FVector Mirrored(-WithAdded[Added[0]].X, WithAdded[Added[0]].Y, WithAdded[Added[0]].Z);
				// The archetype face is symmetric to within a millimeter, not exactly.
				const double MirrorTolerance = 0.1;
				TestTrue(FString::Printf(TEXT("Vertex %d at %s mirrors vertex %d at %s across the face's center line"), Added[1], *WithAdded[Added[1]].ToString(), Added[0], *WithAdded[Added[0]].ToString()),
					WithAdded[Added[1]].Equals(Mirrored, MirrorTolerance));
			}
			TestTrue(TEXT("The add is committed"), UE::MetaHuman::SkelMeshToolTest::BuffersDiffer(CommittedFace(Scripted), CommittedBefore));

			const TMap<int32, FVector> AfterRemove = Scripted.Tool->ScriptRemoveFaceLandmark(Added[0]);
			TestFalse(TEXT("The removed landmark is no longer listed"), AfterRemove.Contains(Added[0]));
			TestFalse(TEXT("Its mirror is removed with it"), AfterRemove.Contains(Added[1]));
			TestEqual(TEXT("The remove leaves the landmarks there were before the add"), AfterRemove.Num(), Before.Num());
		});

		It("A landmark added on the face's center line is added alone", [this]()
		{
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Scripted.IsUsable())
			{
				return;
			}
			const TMap<int32, FVector> Landmarks = RequireLandmarks(Scripted);
			// Of the free vertices around the landmarks on the center line, the one nearest X = 0 is on it: its own mirror.
			const double CenterLandmarkTolerance = 0.01;
			const int32 VerticesAroundALandmark = 64;
			int32 Center = INDEX_NONE;
			FVector CenterPosition = FVector::ZeroVector;
			for (const TPair<int32, FVector>& Landmark : Landmarks)
			{
				if (FMath::Abs(Landmark.Value.X) >= CenterLandmarkTolerance)
				{
					continue;
				}
				for (const TPair<int32, FVector>& Near : Scripted.Tool->GetFaceVerticesNear(Landmark.Value, VerticesAroundALandmark))
				{
					if (!Landmarks.Contains(Near.Key) && (Center == INDEX_NONE || FMath::Abs(Near.Value.X) < FMath::Abs(CenterPosition.X)))
					{
						Center = Near.Key;
						CenterPosition = Near.Value;
					}
				}
			}
			if (!TestNotEqual(TEXT("The face has a center-line vertex that is not a landmark"), Center, int32(INDEX_NONE)))
			{
				return;
			}
			const TArray<int32> Added = Scripted.Tool->ScriptAddFaceLandmark(CenterPosition);
			TestEqual(TEXT("A center-line add adds one landmark"), Added, TArray<int32>{ Center });
		});

		It("Refused landmark edits change nothing", [this]()
		{
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Scripted.IsUsable())
			{
				return;
			}
			const TMap<int32, FVector> Landmarks = RequireLandmarks(Scripted);
			if (Landmarks.IsEmpty())
			{
				return;
			}
			const TPair<int32, FVector> First = *Landmarks.CreateConstIterator();
			const TOptional<TPair<int32, FVector>> Candidate = FindOffCenterCandidate(Scripted.Tool.Get());
			if (!TestTrue(TEXT("The face has an off-center vertex that is not a landmark"), Candidate.IsSet()))
			{
				return;
			}
			const int32 NotALandmark = Candidate->Key;
			const FSharedBuffer CommittedBefore = CommittedFace(Scripted);

			TestTrue(TEXT("Moving a vertex that is not a landmark is refused"), Scripted.Tool->MoveFaceLandmark(NotALandmark, FVector(0.0, 0.0, 1.0)).IsEmpty());
			TestTrue(TEXT("A landmark delta that is not finite is refused"), Scripted.Tool->MoveFaceLandmark(First.Key, MakeAxisVector(0, NAN)).IsEmpty());
			TestTrue(TEXT("A landmark delta beyond 10000 cm is refused"), Scripted.Tool->MoveFaceLandmark(First.Key, FVector(-10001.0, 0.0, 0.0)).IsEmpty());
			TestTrue(TEXT("Removing a vertex that is not a landmark is refused"), Scripted.Tool->ScriptRemoveFaceLandmark(NotALandmark).IsEmpty());
			TestTrue(TEXT("Adding where a landmark already is is refused"), Scripted.Tool->ScriptAddFaceLandmark(First.Value).IsEmpty());
			TestTrue(TEXT("Adding at a point that is not finite is refused"), Scripted.Tool->ScriptAddFaceLandmark(MakeAxisVector(1, INFINITY)).IsEmpty());
			TestTrue(TEXT("Adding at a point beyond 10000 cm is refused"), Scripted.Tool->ScriptAddFaceLandmark(FVector(2.0e20, 0.0, 0.0)).IsEmpty());
			TestTrue(TEXT("Asking for no vertices is refused"), Scripted.Tool->GetFaceVerticesNear(First.Value, 0).IsEmpty());
			TestTrue(TEXT("Vertices near a point that is not finite are refused"), Scripted.Tool->GetFaceVerticesNear(MakeAxisVector(0, NAN), 1).IsEmpty());
			TestTrue(TEXT("Vertices near a point beyond 10000 cm are refused"), Scripted.Tool->GetFaceVerticesNear(FVector(0.0, 0.0, 2.0e20), 1).IsEmpty());
			TestEqual(TEXT("Vertices near a point 10000 cm away are listed"), Scripted.Tool->GetFaceVerticesNear(FVector(0.0, 0.0, 10000.0), 1).Num(), 1);
			TestEqual(TEXT("The refusals leave the landmarks"), Scripted.Tool->ScriptGetFaceLandmarks().Num(), Landmarks.Num());
			TestTrue(TEXT("The refusals commit nothing"), UE::MetaHuman::SkelMeshToolTest::AreBuffersEqual(CommittedFace(Scripted), CommittedBefore));
		});
	});

	Describe("Reset and blend", [this]()
	{
		It("ResetFace gives back the face a new character has", [this]()
		{
			const FScriptedTool Fresh = MakeScriptedTool();
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Fresh.IsUsable() || !Scripted.IsUsable())
			{
				return;
			}
			const TArray<FName> Names = RequireRegionNames(Scripted);
			if (Names.IsEmpty())
			{
				return;
			}
			Scripted.Tool->MoveFaceRegion(Names[0], FVector(0.0, 0.0, 1.0));
			Scripted.Tool->MoveFaceRegion(Names.Last(), FVector(1.0, 0.0, 0.0));
			const TArray<FVector3f> Moved = Scripted.Tool->GetFaceGizmos();
			const FSharedBuffer CommittedMoved = CommittedFace(Scripted);

			const TMap<FName, FVector> Reset = Scripted.Tool->ScriptResetFace();

			TestTrue(TEXT("The reset changes the regions"), UE::MetaHuman::SkelMeshToolTest::VerticesDiffer(ToVectors(Reset, Scripted.Tool.Get()), Moved, ChangedTolerance));
			float MaxDelta = 0.0f;
			TestTrue(TEXT("The reset regions are a new character's"), UE::MetaHuman::SkelMeshToolTest::CompareVertices(ToVectors(Reset, Scripted.Tool.Get()), Fresh.Tool->GetFaceGizmos(), RestoredTolerance, MaxDelta));
			AddInfo(FString::Printf(TEXT("Largest difference from a new character after the reset: %f cm"), MaxDelta));
			TestTrue(TEXT("The reset is committed"), UE::MetaHuman::SkelMeshToolTest::BuffersDiffer(CommittedFace(Scripted), CommittedMoved));
		});

		It("BlendFace at strength 1 gives the source's regions, and at strength 0 changes nothing and records no edit", [this]()
		{
			const FScriptedTool Source = MakeScriptedTool();
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Source.IsUsable() || !Scripted.IsUsable())
			{
				return;
			}
			const TArray<FName> Names = RequireRegionNames(Source);
			if (Names.IsEmpty())
			{
				return;
			}
			for (int32 Index = 0; Index < Names.Num(); Index += 3)
			{
				Source.Tool->MoveFaceRegion(Names[Index], FVector(0.3, -0.2, 0.4));
			}
			const TArray<FEditState> Sources = { Source.Tool->GetCommittedState() };
			const TArray<FVector3f> Before = Scripted.Tool->GetFaceGizmos();

			const FSharedBuffer CommittedBefore = CommittedFace(Scripted);
			const TMap<FName, FVector> Unchanged = Scripted.Tool->BlendFace(Sources, { 1.0f }, 0.0f);
			TestTrue(TEXT("Strength 0 leaves every region"), UE::MetaHuman::SkelMeshToolTest::CompareVertices(ToVectors(Unchanged, Scripted.Tool.Get()), Before, SameEditTolerance));
			TestTrue(TEXT("Strength 0 commits nothing"), UE::MetaHuman::SkelMeshToolTest::AreBuffersEqual(CommittedFace(Scripted), CommittedBefore));

			const TMap<FName, FVector> Blended = Scripted.Tool->BlendFace(Sources, { 2.5f }, 1.0f);
			const TArray<FVector3f> Target = Source.Tool->GetFaceGizmos();
			float MaxDelta = 0.0f;
			TestTrue(TEXT("Strength 1 moves the regions to the source's"), UE::MetaHuman::SkelMeshToolTest::CompareVertices(ToVectors(Blended, Scripted.Tool.Get()), Target, RestoredTolerance, MaxDelta));
			AddInfo(FString::Printf(TEXT("Largest difference from the source after a full blend: %f cm"), MaxDelta));
			TestTrue(TEXT("The blend changes the regions"), UE::MetaHuman::SkelMeshToolTest::VerticesDiffer(ToVectors(Blended, Scripted.Tool.Get()), Before, ChangedTolerance));
		});

		It("BlendFace weights each source by the strength times its share of the ratios, as the editor's blend call is given weights", [this]()
		{
			const FScriptedTool SourceA = MakeScriptedTool();
			const FScriptedTool SourceB = MakeScriptedTool();
			const FScriptedTool Scripted = MakeScriptedTool();
			const FScriptedTool Scaled = MakeScriptedTool();
			const FScriptedTool Editor = MakeScriptedTool();
			if (!SourceA.IsUsable() || !SourceB.IsUsable() || !Scripted.IsUsable() || !Scaled.IsUsable() || !Editor.IsUsable())
			{
				return;
			}
			const TArray<FName> Names = RequireRegionNames(SourceA);
			if (Names.IsEmpty())
			{
				return;
			}
			for (int32 Index = 0; Index < Names.Num(); Index += 3)
			{
				SourceA.Tool->MoveFaceRegion(Names[Index], FVector(0.3, -0.2, 0.4));
			}
			SourceB.Tool->MoveFaceRegion(Names[Names.Num() / 2], FVector(0.0, 0.5, 0.5));
			const TArray<FEditState> Sources = { SourceA.Tool->GetCommittedState(), SourceB.Tool->GetCommittedState() };
			const TArray<TSharedPtr<const FMetaHumanCharacterIdentity::FState>> SourceStates = ReadBlendSources(Sources);
			if (!TestEqual(TEXT("The sources are read"), SourceStates.Num(), Sources.Num()))
			{
				return;
			}
			const TArray<FVector3f> Before = Scripted.Tool->GetFaceGizmos();

			// Strength 0.8 shared 3 to 1 gives the weights 0.6 and 0.2.
			const TArray<FVector3f> Blended = ToVectors(Scripted.Tool->BlendFace(Sources, { 3.0f, 1.0f }, 0.8f), Scripted.Tool.Get());
			const TArray<FVector3f> BlendedScaled = ToVectors(Scaled.Tool->BlendFace(Sources, { 6.0f, 2.0f }, 0.8f), Scaled.Tool.Get());
			const float Weights[] = { 0.6f, 0.2f };
			const int32 AllRegions = INDEX_NONE;
			const bool bSymmetric = true;
			Editor.Tool->BeginInteraction();
			const TArray<FVector3f> EditorBlended = Editor.Tool->BlendFaceRegion(AllRegions, Editor.Tool->GetFaceState(), SourceStates, Weights, EBlendOptions::Both, bSymmetric);
			Editor.Tool->EndInteraction();

			TestTrue(TEXT("The blend changes the regions"), UE::MetaHuman::SkelMeshToolTest::VerticesDiffer(Blended, Before, ChangedTolerance));
			TestTrue(TEXT("The blend gives the regions of the editor's blend call with weights 0.6 and 0.2"), UE::MetaHuman::SkelMeshToolTest::CompareVertices(Blended, EditorBlended, SameEditTolerance));
			TestTrue(TEXT("Ratios of 6 and 2 give what ratios of 3 and 1 give"), UE::MetaHuman::SkelMeshToolTest::CompareVertices(BlendedScaled, Blended, SameEditTolerance));
			TestTrue(TEXT("The blend and the editor's blend call commit the same state"), UE::MetaHuman::SkelMeshToolTest::AreBuffersEqual(CommittedFace(Scripted), CommittedFace(Editor)));
		});

		It("BlendFace on one region moves that region to the source's when the regions around it agree", [this]()
		{
			const FScriptedTool Source = MakeScriptedTool();
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Source.IsUsable() || !Scripted.IsUsable())
			{
				return;
			}
			const TArray<FName> Names = RequireRegionNames(Source);
			if (Names.IsEmpty())
			{
				return;
			}
			const int32 RegionIndex = Names.Num() / 2;
			const TArray<FVector3f> Before = Scripted.Tool->GetFaceGizmos();
			Source.Tool->MoveFaceRegion(Names[RegionIndex], FVector(0.0, 0.5, 0.5));
			const TArray<FVector3f> Target = Source.Tool->GetFaceGizmos();
			if (!TestTrue(TEXT("The source has every region"), Target.Num() == Before.Num()))
			{
				return;
			}
			TestTrue(TEXT("The source's region differs from the face's before the blend"), FVector3f::Dist(Before[RegionIndex], Target[RegionIndex]) > ChangedTolerance);

			const TArray<FVector3f> After = ToVectors(Scripted.Tool->BlendFace({ Source.Tool->GetCommittedState() }, { 1.0f }, 1.0f, Names[RegionIndex]), Scripted.Tool.Get());

			if (!TestTrue(TEXT("The blend returns every region"), After.Num() == Target.Num()))
			{
				return;
			}
			const float Distance = FVector3f::Dist(After[RegionIndex], Target[RegionIndex]);
			TestTrue(FString::Printf(TEXT("Region %s is at the source's position after the blend (%f cm from it)"), *Names[RegionIndex].ToString(), Distance),
				Distance < RestoredTolerance);
		});

		It("BlendFace on one region leaves the other regions", [this]()
		{
			const FScriptedTool Source = MakeScriptedTool();
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Source.IsUsable() || !Scripted.IsUsable())
			{
				return;
			}
			const TArray<FName> Names = RequireRegionNames(Source);
			if (Names.IsEmpty())
			{
				return;
			}
			const int32 RegionIndex = Names.Num() / 2;
			// The region farthest above or below the blended one is not its mirror. The neck is left out: the face is fitted
			// to the body there.
			const TArray<FVector3f> Before = Scripted.Tool->GetFaceGizmos();
			const FName NeckName("neck");
			int32 OtherIndex = INDEX_NONE;
			for (int32 Index = 0; Index < Before.Num(); ++Index)
			{
				const float Height = FMath::Abs(Before[Index].Z - Before[RegionIndex].Z);
				if (Names[Index] != NeckName && (OtherIndex == INDEX_NONE || Height > FMath::Abs(Before[OtherIndex].Z - Before[RegionIndex].Z)))
				{
					OtherIndex = Index;
				}
			}
			if (!TestNotEqual(TEXT("The face has another region to compare"), OtherIndex, int32(INDEX_NONE)))
			{
				return;
			}
			Source.Tool->MoveFaceRegion(Names[RegionIndex], FVector(0.0, 0.5, 0.5));
			Source.Tool->MoveFaceRegion(Names[OtherIndex], FVector(0.0, 0.5, 0.5));
			const TArray<FVector3f> Target = Source.Tool->GetFaceGizmos();
			if (!TestTrue(TEXT("The source has every region"), Target.Num() == Before.Num()))
			{
				return;
			}
			TestTrue(TEXT("The source's other region differs from the face's"), FVector3f::Dist(Before[OtherIndex], Target[OtherIndex]) > ChangedTolerance);

			const TArray<FVector3f> After = ToVectors(Scripted.Tool->BlendFace({ Source.Tool->GetCommittedState() }, { 1.0f }, 1.0f, Names[RegionIndex]), Scripted.Tool.Get());

			if (!TestTrue(TEXT("The blend returns every region"), After.Num() == Target.Num()))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("Region %s, which was not blended, stays where it was"), *Names[OtherIndex].ToString()),
				After[OtherIndex].Equals(Before[OtherIndex], SameEditTolerance));
			// The blended region keeps the source's offset from the regions around it, which differ here, so it goes most
			// of the way to the source's position rather than all of it.
			const float Remaining = FVector3f::Dist(After[RegionIndex], Target[RegionIndex]);
			const float Start = FVector3f::Dist(Before[RegionIndex], Target[RegionIndex]);
			TestTrue(FString::Printf(TEXT("Region %s moves most of the way to the source's: %f cm left of %f"), *Names[RegionIndex].ToString(), Remaining, Start),
				Remaining < 0.5f * Start);
		});

		It("Refused blends change nothing", [this]()
		{
			const FScriptedTool Source = MakeScriptedTool();
			const FScriptedTool Scripted = MakeScriptedTool();
			if (!Source.IsUsable() || !Scripted.IsUsable())
			{
				return;
			}
			const FEditState Valid = Source.Tool->GetCommittedState();
			FEditState Empty;
			FEditState Corrupt = Valid;
			const uint8 Garbage[] = { 1, 2, 3, 4, 5, 6, 7, 8 };
			Corrupt.FaceStateData = FSharedBuffer::Clone(Garbage, sizeof(Garbage));
			const FSharedBuffer CommittedBefore = CommittedFace(Scripted);

			TestTrue(TEXT("No sources is refused"), Scripted.Tool->BlendFace({}, {}, 1.0f).IsEmpty());
			TestTrue(TEXT("More ratios than sources is refused"), Scripted.Tool->BlendFace({ Valid }, { 0.5f, 0.5f }, 1.0f).IsEmpty());
			TestTrue(TEXT("Fewer ratios than sources is refused"), Scripted.Tool->BlendFace({ Valid, Valid }, { 0.5f }, 1.0f).IsEmpty());
			TestTrue(TEXT("A strength above 1 is refused"), Scripted.Tool->BlendFace({ Valid }, { 1.0f }, 1.5f).IsEmpty());
			TestTrue(TEXT("A negative strength is refused"), Scripted.Tool->BlendFace({ Valid }, { 1.0f }, -0.1f).IsEmpty());
			TestTrue(TEXT("A strength that is not a number is refused"), Scripted.Tool->BlendFace({ Valid }, { 1.0f }, NAN).IsEmpty());
			TestTrue(TEXT("A negative ratio is refused"), Scripted.Tool->BlendFace({ Valid, Valid }, { 1.0f, -0.5f }, 1.0f).IsEmpty());
			TestTrue(TEXT("A ratio that is not a number is refused"), Scripted.Tool->BlendFace({ Valid }, { NAN }, 1.0f).IsEmpty());
			TestTrue(TEXT("An infinite ratio is refused"), Scripted.Tool->BlendFace({ Valid }, { INFINITY }, 1.0f).IsEmpty());
			TestTrue(TEXT("Ratios that are all 0 are refused"), Scripted.Tool->BlendFace({ Valid, Valid }, { 0.0f, 0.0f }, 1.0f).IsEmpty());
			TestTrue(TEXT("Ratios that are all 0 are refused at strength 0 too"), Scripted.Tool->BlendFace({ Valid }, { 0.0f }, 0.0f).IsEmpty());
			TestTrue(TEXT("A source with no face is refused"), Scripted.Tool->BlendFace({ Empty }, { 1.0f }, 1.0f).IsEmpty());
			AddExpectedMessage(TEXT("failed to deserialize"), EAutomationExpectedMessageFlags::Contains, 0);
			AddExpectedMessage(TEXT("does not contain a MHC state"), EAutomationExpectedMessageFlags::Contains, 0);
			TestTrue(TEXT("A source that is not a face state is refused"), Scripted.Tool->BlendFace({ Corrupt }, { 1.0f }, 1.0f).IsEmpty());
			TestTrue(TEXT("An unknown region is refused"), Scripted.Tool->BlendFace({ Valid }, { 1.0f }, 1.0f, FName("NoSuchRegion")).IsEmpty());
			TestTrue(TEXT("The refusals commit nothing"), UE::MetaHuman::SkelMeshToolTest::AreBuffersEqual(CommittedFace(Scripted), CommittedBefore));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS

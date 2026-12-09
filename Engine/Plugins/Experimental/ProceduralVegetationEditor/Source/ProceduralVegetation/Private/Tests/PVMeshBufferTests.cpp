// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/PVTestsCommon.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

#include "Helpers/PVMeshBuffer.h"

#include "Utils/PVDynamicMeshVertexAttribute.h"

#define PV_MESH_BUFFER_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(MeshBuffer, TestName)

namespace PVMeshBufferTests
{
	using namespace PV::Export;
	using UE::AnimationCore::FBoneWeight;
	using UE::Geometry::FDynamicMesh3;
	using UE::Geometry::FIndex3i;

	constexpr double PositionTolerance = 0.01;
	constexpr double UVTolerance = 1.0e-4;
	constexpr double NormalTolerance = 1.0e-4;

	// Layout of the shared two-triangle fixture: a quad in the XY plane whose triangles share the 1-2 edge.
	constexpr int32 QuadTriangleVertices[2][3] = {{0, 1, 2}, {1, 3, 2}};

	struct FQuadParams
	{
		// Give each triangle its own vertex instances, so the two shared corners can carry different attributes
		bool bSplitInstances = false;

		// Flip the second triangle's instance normals. Requires bSplitInstances
		bool bOpposedNormals = false;

		// Give each triangle its own UV entries, so the two shared corners can carry different UVs
		bool bSplitUVs = false;

		int32 NumUVChannels = 1;

		bool bTwoMaterials = false;

		double TangentSignA = 1.0;
		double TangentSignB = 1.0;
	};

	FVector2d BaseUV(const int32 VertexIndex, const int32 ChannelIndex)
	{
		const FVector2d Corners[4] = {{0.0, 0.0}, {1.0, 0.0}, {0.0, 1.0}, {1.0, 1.0}};
		return Corners[VertexIndex] + FVector2d(ChannelIndex * 10.0, ChannelIndex * 20.0);
	}

	FPVMeshBuffer MakeQuad(const FQuadParams& Params)
	{
		FPVMeshBuffer Buffer;
		Buffer.DisableBones();

		const int32 MaterialA = Buffer.AddUniqueMaterial(FSoftObjectPath(TEXT("/Game/PVTests/MatA.MatA")));
		const int32 MaterialB = Params.bTwoMaterials
			? Buffer.AddUniqueMaterial(FSoftObjectPath(TEXT("/Game/PVTests/MatB.MatB")))
			: MaterialA;

		Buffer.SetNumVertices(4);
		Buffer.SetVertexPosition(0, FVector3d(0.0, 0.0, 0.0));
		Buffer.SetVertexPosition(1, FVector3d(100.0, 0.0, 0.0));
		Buffer.SetVertexPosition(2, FVector3d(0.0, 100.0, 0.0));
		Buffer.SetVertexPosition(3, FVector3d(100.0, 100.0, 0.0));

		Buffer.SetNumVertexInstances(Params.bSplitInstances ? 6 : 4);
		if (Params.bSplitInstances)
		{
			for (int32 TriangleIndex = 0; TriangleIndex < 2; ++TriangleIndex)
			{
				const bool bFlip = Params.bOpposedNormals && TriangleIndex == 1;
				const double TangentSign = TriangleIndex == 0 ? Params.TangentSignA : Params.TangentSignB;
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					FPVMeshVertexInstance Instance;
					Instance.ParentVertex = QuadTriangleVertices[TriangleIndex][Corner];
					Instance.Normal = FVector3d(0.0, 0.0, bFlip ? -1.0 : 1.0);
					Instance.Tangent = FVector4d(1.0, 0.0, 0.0, TangentSign);
					Buffer.SetVertexInstance(TriangleIndex * 3 + Corner, Instance);
				}
			}
		}
		else
		{
			for (int32 VertexIndex = 0; VertexIndex < 4; ++VertexIndex)
			{
				FPVMeshVertexInstance Instance;
				Instance.ParentVertex = VertexIndex;
				Instance.Normal = FVector3d(0.0, 0.0, 1.0);
				Instance.Tangent = FVector4d(1.0, 0.0, 0.0, Params.TangentSignA);
				Buffer.SetVertexInstance(VertexIndex, Instance);
			}
		}

		Buffer.SetNumUVChannels(Params.NumUVChannels);
		for (int32 ChannelIndex = 0; ChannelIndex < Params.NumUVChannels; ++ChannelIndex)
		{
			TArray<FVector2d>& Channel = Buffer.GetUVs(ChannelIndex);
			if (Params.bSplitUVs)
			{
				Channel.SetNum(6);
				for (int32 TriangleIndex = 0; TriangleIndex < 2; ++TriangleIndex)
				{
					const FVector2d Seam = TriangleIndex == 1 ? FVector2d(0.5, 0.5) : FVector2d::ZeroVector;
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						Channel[TriangleIndex * 3 + Corner] = BaseUV(QuadTriangleVertices[TriangleIndex][Corner], ChannelIndex) + Seam;
					}
				}
			}
			else
			{
				Channel.SetNum(4);
				for (int32 VertexIndex = 0; VertexIndex < 4; ++VertexIndex)
				{
					Channel[VertexIndex] = BaseUV(VertexIndex, ChannelIndex);
				}
			}
		}

		Buffer.SetNumTriangles(2);
		for (int32 TriangleIndex = 0; TriangleIndex < 2; ++TriangleIndex)
		{
			FPVMeshTriangle Triangle;
			Triangle.MaterialID = TriangleIndex == 0 ? MaterialA : MaterialB;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 VertexIndex = QuadTriangleVertices[TriangleIndex][Corner];
				Triangle.Indices[Corner] = VertexIndex;
				Triangle.VertexInstanceIndices[Corner] = Params.bSplitInstances ? TriangleIndex * 3 + Corner : VertexIndex;
			}
			for (int32 ChannelIndex = 0; ChannelIndex < MaxNumUVChannels; ++ChannelIndex)
			{
				if (ChannelIndex >= Params.NumUVChannels)
				{
					Triangle.UVIndices[ChannelIndex] = FIndex3i::Invalid();
					continue;
				}
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					Triangle.UVIndices[ChannelIndex][Corner] = Params.bSplitUVs
						? TriangleIndex * 3 + Corner
						: QuadTriangleVertices[TriangleIndex][Corner];
				}
			}
			Buffer.SetTriangle(TriangleIndex, Triangle);
		}

		return Buffer;
	}

	// Three triangles meeting on the 0-1 edge, which FDynamicMesh3 can only represent by duplicating vertices 0 and 1.
	FPVMeshBuffer MakeNonManifoldFan()
	{
		FPVMeshBuffer Buffer;
		Buffer.DisableBones();

		const int32 MaterialID = Buffer.AddUniqueMaterial(FSoftObjectPath(TEXT("/Game/PVTests/MatA.MatA")));

		const FVector3d Positions[5] = {
			{0.0, 0.0, 0.0},
			{100.0, 0.0, 0.0},
			{0.0, 100.0, 0.0},
			{0.0, -100.0, 0.0},
			{0.0, 0.0, 100.0}
		};

		Buffer.SetNumVertices(5);
		Buffer.SetNumVertexInstances(5);
		Buffer.SetNumUVChannels(1);
		TArray<FVector2d>& Channel = Buffer.GetUVs(0);
		Channel.SetNum(5);
		for (int32 VertexIndex = 0; VertexIndex < 5; ++VertexIndex)
		{
			Buffer.SetVertexPosition(VertexIndex, Positions[VertexIndex]);

			FPVMeshVertexInstance Instance;
			Instance.ParentVertex = VertexIndex;
			Instance.Normal = FVector3d(0.0, 0.0, 1.0);
			Instance.Tangent = FVector4d(1.0, 0.0, 0.0, 1.0);
			Buffer.SetVertexInstance(VertexIndex, Instance);

			Channel[VertexIndex] = FVector2d(VertexIndex, VertexIndex);
		}

		const FIndex3i FanTriangles[3] = {{0, 1, 2}, {1, 0, 3}, {0, 1, 4}};
		Buffer.SetNumTriangles(3);
		for (int32 TriangleIndex = 0; TriangleIndex < 3; ++TriangleIndex)
		{
			FPVMeshTriangle Triangle;
			Triangle.Indices = FanTriangles[TriangleIndex];
			Triangle.VertexInstanceIndices = FanTriangles[TriangleIndex];
			Triangle.UVIndices[0] = FanTriangles[TriangleIndex];
			Triangle.UVIndices[1] = FIndex3i::Invalid();
			Triangle.UVIndices[2] = FIndex3i::Invalid();
			Triangle.MaterialID = MaterialID;
			Buffer.SetTriangle(TriangleIndex, Triangle);
		}

		return Buffer;
	}

	void ConvertToDynamicMesh(const FPVMeshBuffer& Source, FDynamicMesh3& OutMesh, const bool bCopyBones = false)
	{
		FCopyToDynamicMeshOptions Options;
		Options.bForceEmpty = true;
		Options.bCopyBones = bCopyBones;
		Source.CopyToDynamicMesh(OutMesh, Options);
	}

	FPVMeshBuffer AppendFromDynamicMesh(
		const FDynamicMesh3& InMesh,
		const TArray<FSoftObjectPath>& Materials,
		const FTransform& Transform = FTransform::Identity,
		const bool bCopyBones = false
	)
	{
		FPVMeshBuffer Result;
		if (bCopyBones)
		{
			Result.EnableBones();
		}
		else
		{
			Result.DisableBones();
		}

		FAppendFromMeshOptions Options;
		Options.bCopyBones = bCopyBones;
		Options.bCreateDefaultBoneHierarchy = false;
		Options.BoneParentCopyBehavior = EBoneParentCopyBehavior::CreateRootBones;
		Options.BoneNamePrefix = FString();
		Options.SetTransform(Transform);
		Options.SetMaterials(Materials);
		Result.AppendFromDynamicMesh(InMesh, Options);
		return Result;
	}

	// Round trip through FDynamicMesh3, keeping the intermediate mesh for inspection.
	FPVMeshBuffer RoundTrip(const FPVMeshBuffer& Source, FDynamicMesh3& OutMesh, const FTransform& Transform = FTransform::Identity)
	{
		ConvertToDynamicMesh(Source, OutMesh, Source.HasBones());
		return AppendFromDynamicMesh(OutMesh, Source.GetUniqueMaterials(), Transform, Source.HasBones());
	}

	int32 FindInstanceForVertex(const FPVMeshBuffer& Buffer, const int32 TriangleIndex, const int32 VertexIndex)
	{
		const FPVMeshTriangle& Triangle = Buffer.GetTriangles()[TriangleIndex];
		for (int32 Slot = 0; Slot < 3; ++Slot)
		{
			if (Triangle.Indices[Slot] == VertexIndex)
			{
				return Triangle.VertexInstanceIndices[Slot];
			}
		}
		return INDEX_NONE;
	}

	int32 FindUVForVertex(const FPVMeshBuffer& Buffer, const int32 TriangleIndex, const int32 VertexIndex, const int32 ChannelIndex)
	{
		const FPVMeshTriangle& Triangle = Buffer.GetTriangles()[TriangleIndex];
		for (int32 Slot = 0; Slot < 3; ++Slot)
		{
			if (Triangle.Indices[Slot] == VertexIndex)
			{
				return Triangle.UVIndices[ChannelIndex][Slot];
			}
		}
		return INDEX_NONE;
	}

	int32 FindVertexAtPosition(const FPVMeshBuffer& Buffer, const FVector3d& Position)
	{
		const TArray<FPVMeshVertex>& Vertices = Buffer.GetVertices();
		for (int32 VertexIndex = 0; VertexIndex < Vertices.Num(); ++VertexIndex)
		{
			if (Vertices[VertexIndex].Position.Equals(Position, PositionTolerance))
			{
				return VertexIndex;
			}
		}
		return INDEX_NONE;
	}
}

PV_MESH_BUFFER_TEST(DynamicMeshRoundTripPreservesSplitNormals)
{
	using namespace PVMeshBufferTests;

	FQuadParams Params;
	Params.bSplitInstances = true;
	Params.bOpposedNormals = true;
	const FPVMeshBuffer Source = MakeQuad(Params);

	FDynamicMesh3 Mesh;
	const FPVMeshBuffer Result = RoundTrip(Source, Mesh);

	const UE::Geometry::FDynamicMeshNormalOverlay* Normals = Mesh.Attributes()->PrimaryNormals();
	UTEST_NOT_NULL("Normal overlay exists", Normals);
	UTEST_EQUAL("Vertices are shared", Mesh.VertexCount(), 4);
	UTEST_TRUE("Normal elements outnumber vertices", Normals->ElementCount() > Mesh.VertexCount());

	const FIndex3i NormalTriA = Normals->GetTriangle(0);
	const FIndex3i NormalTriB = Normals->GetTriangle(1);
	for (int32 SlotA = 0; SlotA < 3; ++SlotA)
	{
		UTEST_FALSE("Normal tuples are disjoint at the shared corners", NormalTriB.Contains(NormalTriA[SlotA]));
	}

	for (const int32 SharedVertex : {1, 2})
	{
		const int32 InstanceA = FindInstanceForVertex(Result, 0, SharedVertex);
		const int32 InstanceB = FindInstanceForVertex(Result, 1, SharedVertex);
		UTEST_NOT_EQUAL("Shared corner keeps two instances", InstanceA, InstanceB);
		UTEST_TRUE("First triangle normal recovered",
			Result.GetVertexInstances()[InstanceA].Normal.Equals(FVector3d::UpVector, NormalTolerance));
		UTEST_TRUE("Second triangle normal recovered",
			Result.GetVertexInstances()[InstanceB].Normal.Equals(-FVector3d::UpVector, NormalTolerance));
	}

	return true;
}

PV_MESH_BUFFER_TEST(DynamicMeshRoundTripPreservesUVSeams)
{
	using namespace PVMeshBufferTests;

	FQuadParams Params;
	Params.bSplitUVs = true;
	const FPVMeshBuffer Source = MakeQuad(Params);

	FDynamicMesh3 Mesh;
	const FPVMeshBuffer Result = RoundTrip(Source, Mesh);

	const UE::Geometry::FDynamicMeshUVOverlay* UVs = Mesh.Attributes()->PrimaryUV();
	UTEST_NOT_NULL("UV overlay exists", UVs);
	UTEST_TRUE("UV elements outnumber vertices", UVs->ElementCount() > Mesh.VertexCount());

	UTEST_EQUAL("UV channel count", Result.GetNumUVChannels(), 1);
	for (const int32 SharedVertex : {1, 2})
	{
		const int32 UVIndexA = FindUVForVertex(Result, 0, SharedVertex, 0);
		const int32 UVIndexB = FindUVForVertex(Result, 1, SharedVertex, 0);
		UTEST_NOT_EQUAL("Shared corner keeps two UV entries", UVIndexA, UVIndexB);

		const FVector2d ExpectedA = BaseUV(SharedVertex, 0);
		const FVector2d ExpectedB = ExpectedA + FVector2d(0.5, 0.5);
		UTEST_TRUE("First triangle UV recovered", Result.GetUVs(0)[UVIndexA].Equals(ExpectedA, UVTolerance));
		UTEST_TRUE("Second triangle UV recovered", Result.GetUVs(0)[UVIndexB].Equals(ExpectedB, UVTolerance));
	}

	return true;
}

PV_MESH_BUFFER_TEST(DynamicMeshRoundTripPreservesTangentSign)
{
	using namespace PVMeshBufferTests;

	FQuadParams Params;
	Params.bSplitInstances = true;
	Params.TangentSignA = 1.0;
	Params.TangentSignB = -1.0;
	const FPVMeshBuffer Source = MakeQuad(Params);

	FDynamicMesh3 Mesh;
	const FPVMeshBuffer Result = RoundTrip(Source, Mesh);

	for (int32 TriangleIndex = 0; TriangleIndex < 2; ++TriangleIndex)
	{
		const int32 ExpectedSign = TriangleIndex == 0 ? 1 : -1;
		for (int32 Slot = 0; Slot < 3; ++Slot)
		{
			const int32 InstanceIndex = Result.GetTriangles()[TriangleIndex].VertexInstanceIndices[Slot];
			const int32 ActualSign = FMath::RoundToInt32(Result.GetVertexInstances()[InstanceIndex].Tangent.W);
			UTEST_EQUAL("Tangent sign recovered", ActualSign, ExpectedSign);
		}
	}

	// A mirroring transform swaps the handedness of every tangent frame.
	const FTransform Mirror(FQuat::Identity, FVector::ZeroVector, FVector(-1.0, 1.0, 1.0));
	FDynamicMesh3 MirroredMesh;
	const FPVMeshBuffer Mirrored = RoundTrip(Source, MirroredMesh, Mirror);

	for (int32 TriangleIndex = 0; TriangleIndex < 2; ++TriangleIndex)
	{
		const int32 ExpectedSign = TriangleIndex == 0 ? -1 : 1;
		for (int32 Slot = 0; Slot < 3; ++Slot)
		{
			const int32 InstanceIndex = Mirrored.GetTriangles()[TriangleIndex].VertexInstanceIndices[Slot];
			const int32 ActualSign = FMath::RoundToInt32(Mirrored.GetVertexInstances()[InstanceIndex].Tangent.W);
			UTEST_EQUAL("Mirrored tangent sign flipped", ActualSign, ExpectedSign);
		}
	}

	return true;
}

PV_MESH_BUFFER_TEST(DynamicMeshRoundTripSanitizesZeroTangentSign)
{
	using namespace PVMeshBufferTests;

	// MeshDescription defaults the binormal sign to 0, which must never survive into a buffer tangent.
	FQuadParams Params;
	Params.TangentSignA = 0.0;
	const FPVMeshBuffer Source = MakeQuad(Params);

	FDynamicMesh3 Mesh;
	const FPVMeshBuffer Result = RoundTrip(Source, Mesh);

	UTEST_TRUE("Vertex instances produced", Result.NumVertexInstances() > 0);
	for (const FPVMeshVertexInstance& Instance : Result.GetVertexInstances())
	{
		UTEST_EQUAL("Zero tangent sign resolved to +1", FMath::RoundToInt32(Instance.Tangent.W), 1);
	}

	return true;
}

PV_MESH_BUFFER_TEST(DynamicMeshConversionSkipsTangentsWhenDisabled)
{
	using namespace PVMeshBufferTests;

	FQuadParams Params;
	Params.bSplitInstances = true;
	Params.TangentSignB = -1.0;
	const FPVMeshBuffer Source = MakeQuad(Params);

	FCopyToDynamicMeshOptions CopyOptions;
	CopyOptions.bForceEmpty = true;
	CopyOptions.bCopyTangents = false;

	FDynamicMesh3 Mesh;
	Source.CopyToDynamicMesh(Mesh, CopyOptions);

	UTEST_FALSE("Tangent space not created", Mesh.Attributes()->HasTangentSpace());
	UTEST_EQUAL("Only the normal layer exists", Mesh.Attributes()->NumNormalLayers(), 1);
	UTEST_NOT_NULL("Normals still copied", Mesh.Attributes()->PrimaryNormals());
	UTEST_EQUAL("Triangles still copied", Mesh.TriangleCount(), Source.NumTriangles());

	// With no tangent overlay to read back, the append falls back to a default frame instead of the source signs.
	const FPVMeshBuffer Result = AppendFromDynamicMesh(Mesh, Source.GetUniqueMaterials());
	for (const FPVMeshVertexInstance& Instance : Result.GetVertexInstances())
	{
		UTEST_EQUAL("Tangent sign defaulted", FMath::RoundToInt32(Instance.Tangent.W), 1);
	}

	return true;
}

PV_MESH_BUFFER_TEST(DynamicMeshRoundTripPreservesThreeUVChannels)
{
	using namespace PVMeshBufferTests;

	FQuadParams Params;
	Params.NumUVChannels = MaxNumUVChannels;
	const FPVMeshBuffer Source = MakeQuad(Params);

	FDynamicMesh3 Mesh;
	const FPVMeshBuffer Result = RoundTrip(Source, Mesh);

	UTEST_EQUAL("UV layer count", Mesh.Attributes()->NumUVLayers(), MaxNumUVChannels);
	UTEST_EQUAL("UV channel count", Result.GetNumUVChannels(), MaxNumUVChannels);

	for (int32 ChannelIndex = 0; ChannelIndex < MaxNumUVChannels; ++ChannelIndex)
	{
		for (int32 VertexIndex = 0; VertexIndex < 4; ++VertexIndex)
		{
			const int32 TriangleIndex = VertexIndex == 3 ? 1 : 0;
			const int32 UVIndex = FindUVForVertex(Result, TriangleIndex, VertexIndex, ChannelIndex);
			UTEST_TRUE("UV entry exists", UVIndex != INDEX_NONE);
			UTEST_TRUE("UV recovered", Result.GetUVs(ChannelIndex)[UVIndex].Equals(BaseUV(VertexIndex, ChannelIndex), UVTolerance));
		}
	}

	return true;
}

PV_MESH_BUFFER_TEST(DynamicMeshRoundTripPreservesMaterialIDs)
{
	using namespace PVMeshBufferTests;

	FQuadParams Params;
	Params.bTwoMaterials = true;
	const FPVMeshBuffer Source = MakeQuad(Params);

	FDynamicMesh3 Mesh;
	const FPVMeshBuffer Result = RoundTrip(Source, Mesh);

	UTEST_EQUAL("Material count", Result.NumMaterials(), Source.NumMaterials());
	for (int32 TriangleIndex = 0; TriangleIndex < 2; ++TriangleIndex)
	{
		// AddUniqueMaterial numbers materials by visit order, so only the resolved path is comparable.
		const FSoftObjectPath& Expected = Source.GetUniqueMaterials()[Source.GetTriangles()[TriangleIndex].MaterialID];
		const FSoftObjectPath& Actual = Result.GetUniqueMaterials()[Result.GetTriangles()[TriangleIndex].MaterialID];
		UTEST_EQUAL("Material path recovered", Actual.ToString(), Expected.ToString());
	}

	return true;
}

PV_MESH_BUFFER_TEST(DynamicMeshAppendRemapsSourceMaterialIndices)
{
	using namespace PVMeshBufferTests;

	const FSoftObjectPath MatA(TEXT("/Game/PVTests/MatA.MatA"));
	const FSoftObjectPath MatB(TEXT("/Game/PVTests/MatB.MatB"));

	FDynamicMesh3 MeshA;
	ConvertToDynamicMesh(MakeQuad(FQuadParams()), MeshA);

	FQuadParams ParamsB;
	ParamsB.bTwoMaterials = true;
	FDynamicMesh3 MeshB;
	ConvertToDynamicMesh(MakeQuad(ParamsB), MeshB);

	FPVMeshBuffer Buffer;
	Buffer.DisableBones();

	FAppendFromMeshOptions Options;
	Options.bCopyBones = false;
	Options.bCreateDefaultBoneHierarchy = false;
	Options.SetMaterials({MatA});
	Buffer.AppendFromDynamicMesh(MeshA, Options);

	// Reversed against the buffer-global order the first append established, so the remap is not the identity.
	Options.SetMaterials({MatB, MatA});
	Buffer.AppendFromDynamicMesh(MeshB, Options);

	UTEST_EQUAL("Materials unioned by path", Buffer.NumMaterials(), 2);
	UTEST_EQUAL("First material keeps slot 0", Buffer.GetUniqueMaterials()[0].ToString(), MatA.ToString());
	UTEST_EQUAL("Second material appended", Buffer.GetUniqueMaterials()[1].ToString(), MatB.ToString());

	const int32 TriangleCountA = MeshA.TriangleCount();
	UTEST_EQUAL("Every triangle appended", Buffer.NumTriangles(), TriangleCountA + MeshB.TriangleCount());

	const TArray<FSoftObjectPath>& UniqueMaterials = Buffer.GetUniqueMaterials();
	for (int32 TriangleIndex = 0; TriangleIndex < TriangleCountA; ++TriangleIndex)
	{
		UTEST_EQUAL("First mesh resolves to MatA",
			UniqueMaterials[Buffer.GetTriangles()[TriangleIndex].MaterialID].ToString(), MatA.ToString());
	}

	const FSoftObjectPath ExpectedForMeshB[2] = {MatB, MatA};
	for (int32 TriangleIndex = 0; TriangleIndex < 2; ++TriangleIndex)
	{
		const FPVMeshTriangle& Triangle = Buffer.GetTriangles()[TriangleCountA + TriangleIndex];
		UTEST_EQUAL("Second mesh resolves through the remap",
			UniqueMaterials[Triangle.MaterialID].ToString(), ExpectedForMeshB[TriangleIndex].ToString());
	}

	UTEST_NOT_EQUAL("Source-local index differs from the buffer-global one",
		Buffer.GetTriangles()[TriangleCountA].MaterialID, 0);

	return true;
}

PV_MESH_BUFFER_TEST(DynamicMeshRoundTripPreservesBoneWeights)
{
	using namespace PVMeshBufferTests;

	FPVMeshBuffer Source = MakeQuad(FQuadParams());
	Source.EnableBones();
	Source.SetNumBones(3);
	Source.SetBoneName(0, TEXT("Root"));
	Source.SetBoneParent(0, INDEX_NONE);
	Source.SetBoneTransform(0, FTransform::Identity);
	Source.SetBoneName(1, TEXT("Branch"));
	Source.SetBoneParent(1, 0);
	Source.SetBoneTransform(1, FTransform(FVector(0.0, 0.0, 50.0)));
	Source.SetBoneName(2, TEXT("Leaf"));
	Source.SetBoneParent(2, 1);
	Source.SetBoneTransform(2, FTransform(FVector(0.0, 0.0, 150.0)));

	// Raw weights summing to the maximum in descending order, so nothing is renormalised or reordered.
	const FBoneWeight VertexWeights[4][2] = {
		{FBoneWeight(0, static_cast<uint16>(65535)), FBoneWeight(0, static_cast<uint16>(0))},
		{FBoneWeight(1, static_cast<uint16>(65535)), FBoneWeight(0, static_cast<uint16>(0))},
		{FBoneWeight(1, static_cast<uint16>(40000)), FBoneWeight(2, static_cast<uint16>(25535))},
		{FBoneWeight(2, static_cast<uint16>(65535)), FBoneWeight(0, static_cast<uint16>(0))}
	};
	const int32 NumWeights[4] = {1, 1, 2, 1};
	for (int32 VertexIndex = 0; VertexIndex < 4; ++VertexIndex)
	{
		Source.SetVertexBoneWeights(VertexIndex, TArrayView<const FBoneWeight>(VertexWeights[VertexIndex], NumWeights[VertexIndex]));
	}

	FDynamicMesh3 Mesh;
	const FPVMeshBuffer Result = RoundTrip(Source, Mesh);

	UTEST_EQUAL("Bone count", Result.NumBones(), Source.NumBones());
	for (int32 BoneIndex = 0; BoneIndex < Source.NumBones(); ++BoneIndex)
	{
		const FPVMeshBone& Expected = Source.GetBones()[BoneIndex];
		const FPVMeshBone& Actual = Result.GetBones()[BoneIndex];
		UTEST_EQUAL("Bone name recovered", Actual.BoneName.ToString(), Expected.BoneName.ToString());
		UTEST_EQUAL("Bone parent recovered", Actual.BoneParent, Expected.BoneParent);
		UTEST_TRUE("Bone world transform recovered", Actual.BoneTransform.Equals(Expected.BoneTransform, PositionTolerance));
	}

	for (int32 VertexIndex = 0; VertexIndex < 4; ++VertexIndex)
	{
		const FPVMeshVertex& Actual = Result.GetVertices()[VertexIndex];
		UTEST_EQUAL("Influence count recovered", Actual.NumWeights, NumWeights[VertexIndex]);
		for (int32 WeightIndex = 0; WeightIndex < NumWeights[VertexIndex]; ++WeightIndex)
		{
			// Quantised comparison: a float round trip would hide sub-LSB drift.
			UTEST_EQUAL("Bone index recovered",
				static_cast<int32>(Actual.Weights[WeightIndex].GetBoneIndex()),
				static_cast<int32>(VertexWeights[VertexIndex][WeightIndex].GetBoneIndex()));
			UTEST_EQUAL("Raw weight recovered",
				static_cast<int32>(Actual.Weights[WeightIndex].GetRawWeight()),
				static_cast<int32>(VertexWeights[VertexIndex][WeightIndex].GetRawWeight()));
		}
	}

	return true;
}

PV_MESH_BUFFER_TEST(DynamicMeshRoundTripPreservesVertexIntAttributes)
{
	using namespace PVMeshBufferTests;

	const FPVMeshBuffer Source = MakeNonManifoldFan();

	const FName AttributeName(TEXT("PVTestVertexID"));
	const TArray<int32> SourceValues = {10, 20, 30, 40, 50};

	FCopyToDynamicMeshOptions CopyOptions;
	CopyOptions.bForceEmpty = true;
	CopyOptions.VertexIntAttributes.Add(AttributeName, TConstArrayView<int32>(SourceValues));

	FDynamicMesh3 Mesh;
	Source.CopyToDynamicMesh(Mesh, CopyOptions);

	UTEST_TRUE("Non-manifold resolution duplicated vertices", Mesh.VertexCount() > Source.NumVertices());

	const PV::TDynamicMeshVertexAttributeDefinition<int32> Definition(AttributeName);
	const PV::TDynamicMeshVertexAttributeExt<int32>* Attribute = Definition.GetAttribute(Mesh);
	UTEST_NOT_NULL("Attribute attached", Attribute);

	// Every mesh vertex, original or duplicated, must carry the value of the source vertex it came from.
	for (const int32 VertexID : Mesh.VertexIndicesItr())
	{
		const int32 SourceVertexIndex = FindVertexAtPosition(Source, Mesh.GetVertex(VertexID));
		UTEST_TRUE("Mesh vertex maps back to a source vertex", SourceVertexIndex != INDEX_NONE);
		UTEST_EQUAL("Attribute value inherited", Attribute->GetValue(VertexID), SourceValues[SourceVertexIndex]);
	}

	return true;
}

PV_MESH_BUFFER_TEST(DynamicMeshRoundTripIsIdempotent)
{
	using namespace PVMeshBufferTests;

	FQuadParams Params;
	Params.bSplitInstances = true;
	Params.bOpposedNormals = true;
	Params.bSplitUVs = true;
	Params.NumUVChannels = 2;
	Params.bTwoMaterials = true;
	Params.TangentSignB = -1.0;
	const FPVMeshBuffer Source = MakeQuad(Params);

	FDynamicMesh3 First;
	const FPVMeshBuffer Intermediate = RoundTrip(Source, First);

	FDynamicMesh3 Second;
	FCopyToDynamicMeshOptions CopyOptions;
	CopyOptions.bForceEmpty = true;
	Intermediate.CopyToDynamicMesh(Second, CopyOptions);

	UTEST_EQUAL("Vertex count is stable", Second.VertexCount(), First.VertexCount());
	UTEST_EQUAL("Triangle count is stable", Second.TriangleCount(), First.TriangleCount());
	UTEST_EQUAL("Normal layer count is stable", Second.Attributes()->NumNormalLayers(), First.Attributes()->NumNormalLayers());
	UTEST_EQUAL("UV layer count is stable", Second.Attributes()->NumUVLayers(), First.Attributes()->NumUVLayers());

	for (int32 LayerIndex = 0; LayerIndex < First.Attributes()->NumNormalLayers(); ++LayerIndex)
	{
		UTEST_EQUAL("Normal element count is stable",
			Second.Attributes()->GetNormalLayer(LayerIndex)->ElementCount(),
			First.Attributes()->GetNormalLayer(LayerIndex)->ElementCount());
	}
	for (int32 LayerIndex = 0; LayerIndex < First.Attributes()->NumUVLayers(); ++LayerIndex)
	{
		UTEST_EQUAL("UV element count is stable",
			Second.Attributes()->GetUVLayer(LayerIndex)->ElementCount(),
			First.Attributes()->GetUVLayer(LayerIndex)->ElementCount());
	}

	return true;
}

PV_MESH_BUFFER_TEST(DynamicMeshConversionHandlesNonManifold)
{
	using namespace PVMeshBufferTests;

	// An exact duplicate of triangle 0 gives the quad's shared edge a third incident triangle, so it is
	// resolved like any other non-manifold edge: the edge's vertices are duplicated and no triangle is lost.
	FPVMeshBuffer Duplicated = MakeQuad(FQuadParams());
	Duplicated.SetNumTriangles(3);
	Duplicated.SetTriangle(2, Duplicated.GetTriangles()[0]);

	FDynamicMesh3 DuplicateMesh;
	FCopyToDynamicMeshOptions CopyOptions;
	CopyOptions.bForceEmpty = true;
	Duplicated.CopyToDynamicMesh(DuplicateMesh, CopyOptions);

	UTEST_EQUAL("Duplicate triangle kept", DuplicateMesh.TriangleCount(), 3);
	UTEST_EQUAL("Shared edge vertices duplicated", DuplicateMesh.VertexCount(), Duplicated.NumVertices() + 2);

	// A non-manifold edge is resolved by duplicating vertices, so the triangles all survive.
	const FPVMeshBuffer Fan = MakeNonManifoldFan();
	FDynamicMesh3 FanMesh;
	Fan.CopyToDynamicMesh(FanMesh, CopyOptions);

	UTEST_EQUAL("Non-manifold triangles kept", FanMesh.TriangleCount(), Fan.NumTriangles());
	UTEST_EQUAL("Two vertices duplicated", FanMesh.VertexCount(), Fan.NumVertices() + 2);

	const FPVMeshBuffer Result = AppendFromDynamicMesh(FanMesh, Fan.GetUniqueMaterials());
	UTEST_EQUAL("Duplicated vertices land in the buffer", Result.NumVertices(), FanMesh.VertexCount());
	UTEST_EQUAL("Triangles land in the buffer", Result.NumTriangles(), FanMesh.TriangleCount());

	return true;
}

#undef PV_MESH_BUFFER_TEST

#endif // WITH_DEV_AUTOMATION_TESTS

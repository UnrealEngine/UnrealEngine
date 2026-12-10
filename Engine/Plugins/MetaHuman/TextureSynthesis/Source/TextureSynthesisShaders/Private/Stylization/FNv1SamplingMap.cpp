// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// CPU part of the FNv1 reprojection: asset loading and the sampling map, ported from fnv1_reprojection.py. Every
// numpy float32 operation is repeated in float32 in the written order; _multiply_add is a double product plus a
// double addend, rounded to float32.

#include "Stylization/FNv1Reprojection.h"

#include "Algo/Sort.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Stylization/FNv1ReprojectionPrivate.h"
#include "Tasks/Task.h"
#include "Sha256.h"
#include "StylizationLog.h"

namespace UE::TextureSynthesis::Stylization
{
namespace Private
{
const TCHAR* ReprojectionVersion = TEXT("fnv1-toolbox-gui-3-uv-seams");
constexpr float DegenerateDenominator = 1e-6f;
constexpr double CorrectionWeightTolerance = 1e-6;
// The correspondence weights are float32 values of barycentric coordinates, so their sum is within float rounding of one.
constexpr double CorrespondenceWeightTolerance = 1e-4;

struct FFace
{
	TArray<int32, TInlineAllocator<4>> Vertices;
	TArray<int32, TInlineAllocator<4>> UVs;
};

struct FMesh
{
	TArray<FVector3f> Vertices;
	TArray<FVector2f> UVs;
	TArray<FFace> Triangles;
	TArray<FFace> Quads;
};

static bool FailSamplingMap(const FString& Message, FString& OutError)
{
	OutError = Message;
	return false;
}

/** A JSON number that is an integer from 0 to INT32_MAX, as an index of the app's data; false for anything else. */
static bool ToIndex(double Value, int32& OutIndex)
{
	if (!FMath::IsFinite(Value) || Value < 0.0 || Value > static_cast<double>(MAX_int32) || Value != FMath::FloorToDouble(Value))
	{
		return false;
	}
	OutIndex = static_cast<int32>(Value);
	return true;
}

/** The index field Name of Object (see ToIndex). */
static bool TryGetIndexField(const FJsonObject& Object, const TCHAR* Name, int32& OutIndex)
{
	double Value = 0.0;
	return Object.TryGetNumberField(Name, Value) && ToIndex(Value, OutIndex);
}

/** The string field Name of Object, or an empty string when it is missing or not a string. */
static FString GetMapManifestString(const FJsonObject& Object, const TCHAR* Name)
{
	FString Value;
	return Object.TryGetStringField(Name, Value) ? Value : FString();
}

/** _multiply_add: the fused float32 instruction of the Toolbox build, emulated as the app does. */
float MultiplyAdd(float A, float B, float C)
{
	return static_cast<float>(static_cast<double>(A) * static_cast<double>(B) + static_cast<double>(C));
}

FVector2f MultiplyAdd(float A, const FVector2f& B, const FVector2f& C)
{
	return FVector2f(MultiplyAdd(A, B.X, C.X), MultiplyAdd(A, B.Y, C.Y));
}

/** numpy string parsing: the decimal text becomes a double, then float32. */
float ParseFloat32(const FString& Text)
{
	return static_cast<float>(FCString::Atod(*Text));
}

bool ObjIndex(const FString& Text, int32 Count, int32& OutIndex)
{
	const int32 Value = FCString::Atoi(*Text);
	OutIndex = Value > 0 ? Value - 1 : Count + Value;
	return Value != 0 && 0 <= OutIndex && OutIndex < Count;
}

/** The lines of a text file as FFileHelper::LoadFileToStringArray splits them: at CR, LF or CR LF, without a last empty line. */
bool ReadLines(const IResourceSource& Source, const FString& Path, TArray<FString>& OutLines)
{
	OutLines.Reset();
	FString Text;
	FString ReadError;
	if (!ReadResourceText(Source, Path, Text, ReadError))
	{
		return false;
	}
	for (const TCHAR* Pos = *Text; *Pos != 0;)
	{
		const TCHAR* LineStart = Pos;
		while (*Pos != 0 && *Pos != TEXT('\r') && *Pos != TEXT('\n'))
		{
			++Pos;
		}
		OutLines.Add(FString::ConstructFromPtrSize(LineStart, UE_PTRDIFF_TO_INT32(Pos - LineStart)));
		if (*Pos == TEXT('\r'))
		{
			++Pos;
		}
		if (*Pos == TEXT('\n'))
		{
			++Pos;
		}
	}
	return true;
}

bool LoadObj(const IResourceSource& Source, const FString& Path, FMesh& OutMesh, FString& OutError)
{
	TArray<FString> Lines;
	if (!ReadLines(Source, Path, Lines))
	{
		return FailSamplingMap(FString::Printf(TEXT("Could not read the mapping mesh %s"), *Source.DescribeFile(Path)), OutError);
	}
	for (const FString& Line : Lines)
	{
		FString Content = Line;
		int32 Comment;
		if (Content.FindChar(TEXT('#'), Comment))
		{
			Content.LeftInline(Comment);
		}
		TArray<FString> Fields;
		Content.ParseIntoArrayWS(Fields);
		if (Fields.Num() == 0)
		{
			continue;
		}
		if (Fields[0] == TEXT("v"))
		{
			if (Fields.Num() < 4)
			{
				return FailSamplingMap(TEXT("An OBJ position requires three coordinates."), OutError);
			}
			OutMesh.Vertices.Add(FVector3f(ParseFloat32(Fields[1]), ParseFloat32(Fields[2]), ParseFloat32(Fields[3])));
		}
		else if (Fields[0] == TEXT("vt"))
		{
			if (Fields.Num() < 3)
			{
				return FailSamplingMap(TEXT("An OBJ texture coordinate requires two coordinates."), OutError);
			}
			// uv[1] = 1 - v in float32.
			OutMesh.UVs.Add(FVector2f(ParseFloat32(Fields[1]), 1.0f - ParseFloat32(Fields[2])));
		}
		else if (Fields[0] == TEXT("f"))
		{
			if (Fields.Num() != 4 && Fields.Num() != 5)
			{
				return FailSamplingMap(TEXT("The mapping meshes support triangles and quads only."), OutError);
			}
			FFace Face;
			for (int32 Corner = 1; Corner < Fields.Num(); ++Corner)
			{
				TArray<FString> Indices;
				Fields[Corner].ParseIntoArray(Indices, TEXT("/"), false);
				int32 Vertex = 0;
				int32 UV = 0;
				if (Indices.Num() < 2 || Indices[1].IsEmpty() || !ObjIndex(Indices[0], OutMesh.Vertices.Num(), Vertex) || !ObjIndex(Indices[1], OutMesh.UVs.Num(), UV))
				{
					return FailSamplingMap(TEXT("Every mapping-mesh corner requires a valid vertex and UV index."), OutError);
				}
				Face.Vertices.Add(Vertex);
				Face.UVs.Add(UV);
			}
			(Face.Vertices.Num() == 3 ? OutMesh.Triangles : OutMesh.Quads).Add(MoveTemp(Face));
		}
	}
	if (OutMesh.Vertices.Num() == 0 || OutMesh.UVs.Num() == 0 || (OutMesh.Triangles.Num() == 0 && OutMesh.Quads.Num() == 0))
	{
		return FailSamplingMap(FString::Printf(TEXT("The mapping mesh %s is empty."), *Path), OutError);
	}
	for (const FVector3f& Vertex : OutMesh.Vertices)
	{
		if (!FMath::IsFinite(Vertex.X) || !FMath::IsFinite(Vertex.Y) || !FMath::IsFinite(Vertex.Z))
		{
			return FailSamplingMap(TEXT("The mapping mesh contains non-finite positions."), OutError);
		}
	}
	for (const FVector2f& UV : OutMesh.UVs)
	{
		if (!FMath::IsFinite(UV.X) || !FMath::IsFinite(UV.Y))
		{
			return FailSamplingMap(TEXT("The mapping mesh contains non-finite texture coordinates."), OutError);
		}
	}
	return true;
}

constexpr int32 SourceQuadSplit[2][3] = {{0, 1, 2}, {0, 2, 3}};
constexpr int32 AlternateQuadSplit[2][3] = {{0, 1, 3}, {1, 2, 3}};

/** _split_face: the two triangles of a quad for one split. */
void SplitFace(const FFace& Face, const int32 Split[2][3], FFace OutTriangles[2])
{
	for (int32 Index = 0; Index < 2; ++Index)
	{
		OutTriangles[Index].Vertices.Reset();
		OutTriangles[Index].UVs.Reset();
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			OutTriangles[Index].Vertices.Add(Face.Vertices[Split[Index][Corner]]);
			OutTriangles[Index].UVs.Add(Face.UVs[Split[Index][Corner]]);
		}
	}
}

/** adjust_uv_corners: corners 1 and 2 move by one UV period toward corner 0 when more than half a period away. */
void AdjustUVCorners(FVector2f UV[3])
{
	for (int32 Corner = 1; Corner < 3; ++Corner)
	{
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			const float Difference = UV[Corner][Axis] - UV[0][Axis];
			if (Difference > 0.5f)
			{
				UV[Corner][Axis] = UV[Corner][Axis] - 1.0f;
			}
			else if (Difference < -0.5f)
			{
				UV[Corner][Axis] = UV[Corner][Axis] + 1.0f;
			}
		}
	}
}

struct FIndexTriple
{
	int32 A = 0;
	int32 B = 0;
	int32 C = 0;
	bool operator==(const FIndexTriple& Other) const
	{
		return A == Other.A && B == Other.B && C == Other.C;
	}
	friend uint32 GetTypeHash(const FIndexTriple& Triple)
	{
		return HashCombine(HashCombine(::GetTypeHash(Triple.A), ::GetTypeHash(Triple.B)), ::GetTypeHash(Triple.C));
	}
};

FIndexTriple Sorted(int32 A, int32 B, int32 C)
{
	int32 Values[3] = {A, B, C};
	Algo::Sort(Values);
	return {Values[0], Values[1], Values[2]};
}

struct FCornerKey
{
	int32 Vertex = 0;
	int32 UV = 0;
	bool operator==(const FCornerKey& Other) const
	{
		return Vertex == Other.Vertex && UV == Other.UV;
	}
	friend uint32 GetTypeHash(const FCornerKey& Key)
	{
		return HashCombine(::GetTypeHash(Key.Vertex), ::GetTypeHash(Key.UV));
	}
};

/** (b0 uv0 + b1 uv1) + b2 uv2 in float32. */
FVector2f Barycentric(const float Weights[3], const FVector2f UV[3])
{
	FVector2f Result;
	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		Result[Axis] = (Weights[0] * UV[0][Axis] + Weights[1] * UV[1][Axis]) + Weights[2] * UV[2][Axis];
	}
	return Result;
}

bool ReadJSON(const IResourceSource& Source, const FString& Path, TSharedPtr<FJsonObject>& OutObject, FString& OutError)
{
	FString Text;
	FString ReadError;
	if (!ReadResourceText(Source, Path, Text, ReadError) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), OutObject) || !OutObject.IsValid())
	{
		return FailSamplingMap(FString::Printf(TEXT("Could not read %s"), *Source.DescribeFile(Path)), OutError);
	}
	return true;
}

bool ReadWeights(const TSharedPtr<FJsonObject>& Item, const TCHAR* Key, float OutWeights[3], FString& OutError)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Item->TryGetArrayField(Key, Values) || Values->Num() != 3)
	{
		return FailSamplingMap(TEXT("A correspondence needs three barycentric coordinates."), OutError);
	}
	for (int32 Index = 0; Index < 3; ++Index)
	{
		double Weight = 0.0;
		if (!(*Values)[Index].IsValid() || !(*Values)[Index]->TryGetNumber(Weight))
		{
			return FailSamplingMap(TEXT("Correspondence weights must be numbers."), OutError);
		}
		OutWeights[Index] = static_cast<float>(Weight);
		if (!FMath::IsFinite(OutWeights[Index]))
		{
			return FailSamplingMap(TEXT("Correspondence weights must be finite."), OutError);
		}
	}
	return true;
}

bool ReadIndices(const TSharedPtr<FJsonObject>& Item, const TCHAR* Key, int32 OutIndices[3], FString& OutError)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Item->TryGetArrayField(Key, Values) || Values->Num() != 3)
	{
		return FailSamplingMap(TEXT("A correspondence needs three vertex indices."), OutError);
	}
	for (int32 Index = 0; Index < 3; ++Index)
	{
		double Value = 0.0;
		if (!(*Values)[Index].IsValid() || !(*Values)[Index]->TryGetNumber(Value) || !ToIndex(Value, OutIndices[Index]))
		{
			return FailSamplingMap(TEXT("A correspondence vertex index must be an integer from 0 to 2147483647."), OutError);
		}
	}
	return true;
}

/** source_vertex_uvs: the DHI UV of every FNv1 vertex from its barycentric correspondence on the DHI mesh. */
bool SourceVertexUVs(const FMesh& Source, const FMesh& Target, const TSharedPtr<FJsonObject>& Document, TArray<FVector2f>& OutMapped, FString& OutError)
{
	// lookup keeps the first triangle per sorted vertex triple; first_uv keeps each vertex's first UV in face and corner order.
	TMap<FIndexTriple, FFace> Lookup;
	TMap<int32, FVector2f> FirstUV;
	FFace Split[2];
	for (const TArray<FFace>* Faces : {&Source.Triangles, &Source.Quads})
	{
		for (const FFace& Face : *Faces)
		{
			for (int32 Corner = 0; Corner < Face.Vertices.Num(); ++Corner)
			{
				if (!FirstUV.Contains(Face.Vertices[Corner]))
				{
					FirstUV.Add(Face.Vertices[Corner], Source.UVs[Face.UVs[Corner]]);
				}
			}
			if (Face.Vertices.Num() == 3)
			{
				Lookup.FindOrAdd(Sorted(Face.Vertices[0], Face.Vertices[1], Face.Vertices[2]), Face);
			}
			else
			{
				SplitFace(Face, SourceQuadSplit, Split);
				for (const FFace& Triangle : Split)
				{
					Lookup.FindOrAdd(Sorted(Triangle.Vertices[0], Triangle.Vertices[1], Triangle.Vertices[2]), Triangle);
				}
			}
		}
	}
	const TArray<TSharedPtr<FJsonValue>>* Correspondences = nullptr;
	double Count = 0.0;
	if (!Document->TryGetArrayField(TEXT("correspondences"), Correspondences) || !Document->TryGetNumberField(TEXT("num_correspondences"), Count)
		|| Count != Correspondences->Num() || Correspondences->Num() != Target.Vertices.Num())
	{
		return FailSamplingMap(TEXT("Correspondences must cover every FNv1 vertex."), OutError);
	}
	OutMapped.SetNumZeroed(Target.Vertices.Num());
	TSet<int32> Seen;
	for (const TSharedPtr<FJsonValue>& Value : *Correspondences)
	{
		const TSharedPtr<FJsonObject> Item = Value->AsObject();
		if (!Item.IsValid())
		{
			return FailSamplingMap(TEXT("Each correspondence must be an object."), OutError);
		}
		// Naming trap of the app's data: source_vertex is the FNv1 vertex, target_vertices are three DHI vertices.
		int32 Vertex = 0;
		if (!TryGetIndexField(*Item, TEXT("source_vertex"), Vertex))
		{
			return FailSamplingMap(TEXT("A correspondence needs a source_vertex index."), OutError);
		}
		int32 Corners[3] = {0, 0, 0};
		float Weights[3] = {0.0f, 0.0f, 0.0f};
		if (!ReadIndices(Item, TEXT("target_vertices"), Corners, OutError) || !ReadWeights(Item, TEXT("barycentric_coords"), Weights, OutError))
		{
			return false;
		}
		if (Vertex < 0 || Vertex >= Target.Vertices.Num() || Seen.Contains(Vertex) || !FirstUV.Contains(Corners[0]) || !FirstUV.Contains(Corners[1]) || !FirstUV.Contains(Corners[2]))
		{
			return FailSamplingMap(TEXT("A correspondence has invalid or duplicate vertex indices."), OutError);
		}
		if (FMath::Abs(static_cast<double>(Weights[0]) + static_cast<double>(Weights[1]) + static_cast<double>(Weights[2]) - 1.0) > CorrespondenceWeightTolerance)
		{
			return FailSamplingMap(TEXT("The barycentric coordinates of a correspondence must sum to one."), OutError);
		}
		FVector2f UV[3];
		if (const FFace* Face = Lookup.Find(Sorted(Corners[0], Corners[1], Corners[2])))
		{
			for (int32 Index = 0; Index < 3; ++Index)
			{
				UV[Index] = Source.UVs[Face->UVs[Face->Vertices.IndexOfByKey(Corners[Index])]];
			}
		}
		else
		{
			for (int32 Index = 0; Index < 3; ++Index)
			{
				UV[Index] = FirstUV[Corners[Index]];
			}
		}
		AdjustUVCorners(UV);
		OutMapped[Vertex] = Barycentric(Weights, UV);
		Seen.Add(Vertex);
	}
	for (const FVector2f& UV : OutMapped)
	{
		if (!FMath::IsFinite(UV.X) || !FMath::IsFinite(UV.Y))
		{
			return FailSamplingMap(TEXT("The correspondence produced non-finite source UV coordinates."), OutError);
		}
	}
	return true;
}

/** source_corner_overrides: explicit DHI UVs for individual FNv1 (vertex, uv) corners along the lip seam. */
bool SourceCornerOverrides(const FMesh& Source, const FMesh& Target, const TSharedPtr<FJsonObject>& Document, TMap<FCornerKey, FVector2f>& OutOverrides, FString& OutError)
{
	const TArray<TSharedPtr<FJsonValue>>* Corrections = nullptr;
	double Schema = 0.0;
	if (!Document->TryGetNumberField(TEXT("schema_version"), Schema) || Schema != 1 || !Document->TryGetArrayField(TEXT("corrections"), Corrections))
	{
		return FailSamplingMap(TEXT("The UV seam correction document has an unsupported schema."), OutError);
	}
	TSet<FCornerKey> TargetCorners;
	for (const TArray<FFace>* Faces : {&Target.Triangles, &Target.Quads})
	{
		for (const FFace& Face : *Faces)
		{
			for (int32 Corner = 0; Corner < Face.Vertices.Num(); ++Corner)
			{
				TargetCorners.Add({Face.Vertices[Corner], Face.UVs[Corner]});
			}
		}
	}
	// source_faces is keyed by the ordered vertex triple, unlike the sorted lookup of source_vertex_uvs.
	TMap<FIndexTriple, FFace> SourceFaces;
	FFace Split[2];
	for (const TArray<FFace>* Faces : {&Source.Triangles, &Source.Quads})
	{
		for (const FFace& Face : *Faces)
		{
			if (Face.Vertices.Num() == 3)
			{
				SourceFaces.FindOrAdd({Face.Vertices[0], Face.Vertices[1], Face.Vertices[2]}, Face);
			}
			else
			{
				SplitFace(Face, SourceQuadSplit, Split);
				for (const FFace& Triangle : Split)
				{
					SourceFaces.FindOrAdd({Triangle.Vertices[0], Triangle.Vertices[1], Triangle.Vertices[2]}, Triangle);
				}
			}
		}
	}
	for (const TSharedPtr<FJsonValue>& Value : *Corrections)
	{
		const TSharedPtr<FJsonObject> Item = Value->AsObject();
		if (!Item.IsValid())
		{
			return FailSamplingMap(TEXT("Each UV seam correction must be an object."), OutError);
		}
		FCornerKey Corner;
		if (!TryGetIndexField(*Item, TEXT("target_vertex"), Corner.Vertex) || !TryGetIndexField(*Item, TEXT("target_uv"), Corner.UV))
		{
			return FailSamplingMap(TEXT("A UV seam correction needs target_vertex and target_uv indices."), OutError);
		}
		int32 Vertices[3] = {0, 0, 0};
		float Weights[3] = {0.0f, 0.0f, 0.0f};
		if (!ReadIndices(Item, TEXT("source_vertices"), Vertices, OutError) || !ReadWeights(Item, TEXT("barycentric_coords"), Weights, OutError))
		{
			return false;
		}
		const FFace* Face = SourceFaces.Find({Vertices[0], Vertices[1], Vertices[2]});
		if (!TargetCorners.Contains(Corner) || OutOverrides.Contains(Corner) || !Face)
		{
			return FailSamplingMap(TEXT("A UV seam correction references an invalid or duplicate corner or face."), OutError);
		}
		const double Sum = static_cast<double>(Weights[0]) + static_cast<double>(Weights[1]) + static_cast<double>(Weights[2]);
		if (Weights[0] < 0.0f || Weights[1] < 0.0f || Weights[2] < 0.0f || FMath::Abs(Sum - 1.0) > CorrectionWeightTolerance)
		{
			return FailSamplingMap(TEXT("UV seam correction weights must be finite convex coordinates."), OutError);
		}
		const FVector2f UV[3] = {Source.UVs[Face->UVs[0]], Source.UVs[Face->UVs[1]], Source.UVs[Face->UVs[2]]};
		OutOverrides.Add(Corner, Barycentric(Weights, UV));
	}
	return true;
}

/** _norm in float32: sqrt((x x + y y) + z z). */
float Norm(const FVector3f& Vector)
{
	const float Squared = (Vector.X * Vector.X + Vector.Y * Vector.Y) + Vector.Z * Vector.Z;
	return FMath::Sqrt(Squared);
}

/** numpy.cross in float32: each component is one product minus another. */
FVector3f Cross(const FVector3f& A, const FVector3f& B)
{
	return FVector3f(A.Y * B.Z - A.Z * B.Y, A.Z * B.X - A.X * B.Z, A.X * B.Y - A.Y * B.X);
}

/** triangle_quality: circumdiameter over the shortest edge, or the float32 maximum for a degenerate triangle. */
float TriangleQuality(const FVector3f Positions[3])
{
	const FVector3f E12 = Positions[1] - Positions[0];
	const FVector3f E23 = Positions[2] - Positions[1];
	const FVector3f E31 = Positions[0] - Positions[2];
	const float L12 = Norm(E12);
	const float L23 = Norm(E23);
	const float L31 = Norm(E31);
	const float Area2 = Norm(Cross(E12, E23));
	if (Area2 <= 0.0f)
	{
		return TNumericLimits<float>::Max();
	}
	const float MinimumLength = FMath::Min(L12, FMath::Min(L23, L31));
	const float Diameter = ((L12 * L23) * L31) / Area2;
	return Diameter / MinimumLength;
}

/** target_triangles: the triangles, then each quad split the way the app chooses. */
void TargetTriangles(const FMesh& Mesh, TArray<FFace>& OutTriangles)
{
	OutTriangles = Mesh.Triangles;
	for (const FFace& Quad : Mesh.Quads)
	{
		FFace Splits[2][2];
		SplitFace(Quad, SourceQuadSplit, Splits[0]);
		SplitFace(Quad, AlternateQuadSplit, Splits[1]);
		float Qualities[2];
		bool bFlipped[2];
		for (int32 Index = 0; Index < 2; ++Index)
		{
			FVector3f Normals[2];
			Qualities[Index] = -TNumericLimits<float>::Max();
			for (int32 Triangle = 0; Triangle < 2; ++Triangle)
			{
				const FVector3f Positions[3] = {Mesh.Vertices[Splits[Index][Triangle].Vertices[0]], Mesh.Vertices[Splits[Index][Triangle].Vertices[1]], Mesh.Vertices[Splits[Index][Triangle].Vertices[2]]};
				Normals[Triangle] = Cross(Positions[1] - Positions[0], Positions[2] - Positions[0]);
				Qualities[Index] = FMath::Max(Qualities[Index], TriangleQuality(Positions));
			}
			const FVector3f Product(Normals[0].X * Normals[1].X, Normals[0].Y * Normals[1].Y, Normals[0].Z * Normals[1].Z);
			bFlipped[Index] = (Product.X + Product.Y) + Product.Z < 0.0f;
		}
		int32 Selection;
		if (bFlipped[0] != bFlipped[1])
		{
			Selection = bFlipped[0] ? 1 : 0;
		}
		else
		{
			Selection = Qualities[1] < Qualities[0] ? 1 : 0;
		}
		OutTriangles.Add(Splits[Selection][0]);
		OutTriangles.Add(Splits[Selection][1]);
	}
}

/** build_sampling_map: rasterizes every target triangle in UV space and interpolates the mapped DHI UVs. */
void BuildMap(const FMesh& Target, const TArray<FVector2f>& MappedUV, const TMap<FCornerKey, FVector2f>& Overrides, FFNv1SamplingMap& Map)
{
	const int32 Width = Map.Size.X;
	const int32 Height = Map.Size.Y;
	Map.SourceUV.SetNumZeroed(Width * Height);
	Map.Coverage.SetNumZeroed(Width * Height);
	TArray<FFace> Triangles;
	TargetTriangles(Target, Triangles);
	const FVector2f Scale(static_cast<float>(Width), static_cast<float>(Height));
	for (const FFace& Face : Triangles)
	{
		FVector2f Positions[3];
		FVector2f Low(TNumericLimits<float>::Max(), TNumericLimits<float>::Max());
		FVector2f High(-TNumericLimits<float>::Max(), -TNumericLimits<float>::Max());
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Positions[Corner] = FVector2f(Target.UVs[Face.UVs[Corner]].X * Scale.X, Target.UVs[Face.UVs[Corner]].Y * Scale.Y);
			Low = FVector2f(FMath::Min(Low.X, Positions[Corner].X), FMath::Min(Low.Y, Positions[Corner].Y));
			High = FVector2f(FMath::Max(High.X, Positions[Corner].X), FMath::Max(High.Y, Positions[Corner].Y));
		}
		const int32 LowX = FMath::Max(FMath::FloorToInt32(Low.X), 0);
		const int32 LowY = FMath::Max(FMath::FloorToInt32(Low.Y), 0);
		const int32 HighX = FMath::Min(FMath::CeilToInt32(High.X), Width - 1);
		const int32 HighY = FMath::Min(FMath::CeilToInt32(High.Y), Height - 1);
		if (HighX < LowX || HighY < LowY)
		{
			continue;
		}
		const FVector2f& A = Positions[0];
		const FVector2f& B = Positions[1];
		const FVector2f& C = Positions[2];
		const float Denominator = MultiplyAdd(C.X - B.X, A.Y - C.Y, (B.Y - C.Y) * (A.X - C.X));
		if (FMath::Abs(Denominator) < DegenerateDenominator)
		{
			continue;
		}
		const float Inverse = 1.0f / Denominator;
		FVector2f Source[3];
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const FVector2f* Override = Overrides.Find({Face.Vertices[Corner], Face.UVs[Corner]});
			Source[Corner] = Override ? *Override : MappedUV[Face.Vertices[Corner]];
		}
		AdjustUVCorners(Source);
		for (int32 Y = LowY; Y <= HighY; ++Y)
		{
			const float PY = static_cast<float>(Y) + 0.5f;
			for (int32 X = LowX; X <= HighX; ++X)
			{
				const float PX = static_cast<float>(X) + 0.5f;
				const float W0 = MultiplyAdd(C.X - B.X, PY - C.Y, (B.Y - C.Y) * (PX - C.X)) * Inverse;
				const float W1 = MultiplyAdd(C.Y - A.Y, PX - C.X, (A.X - C.X) * (PY - C.Y)) * Inverse;
				const float W2 = (1.0f - W0) - W1;
				if (W0 >= 0.0f && W1 >= 0.0f && W2 >= 0.0f)
				{
					FVector2f Interpolated = MultiplyAdd(W2, Source[2], MultiplyAdd(W0, Source[0], FVector2f(W1 * Source[1].X, W1 * Source[1].Y)));
					Interpolated.X -= FMath::Floor(Interpolated.X);
					Interpolated.Y -= FMath::Floor(Interpolated.Y);
					const int32 Index = Y * Width + X;
					Map.SourceUV[Index] = Interpolated;
					Map.Coverage[Index] = 1;
				}
			}
		}
	}
	Map.CoveredTexels = 0;
	for (const uint8 Covered : Map.Coverage)
	{
		Map.CoveredTexels += Covered;
	}
}

/** assets.py file_asset_entries: every entry's file must exist with the declared byte count and SHA-256. */
bool LoadAssetEntries(const IResourceSource& Source, const FString& AssetDirectory, TMap<FString, FString>& OutPaths, TMap<FString, FString>& OutSha256, FString& OutError)
{
	TSharedPtr<FJsonObject> Manifest;
	if (!ReadJSON(Source, CombineResourcePath(AssetDirectory, TEXT("manifest.json")), Manifest, OutError))
	{
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (GetMapManifestString(*Manifest, TEXT("asset_kind")) != TEXT("files") || !Manifest->TryGetArrayField(TEXT("entries"), Entries) || Entries->Num() == 0)
	{
		return FailSamplingMap(TEXT("The reprojection manifest must declare file assets."), OutError);
	}
	for (const TSharedPtr<FJsonValue>& Value : *Entries)
	{
		const TSharedPtr<FJsonObject> Entry = Value->AsObject();
		if (!Entry.IsValid())
		{
			return FailSamplingMap(TEXT("A file-asset entry must be a JSON object."), OutError);
		}
		const FString Id = GetMapManifestString(*Entry, TEXT("id"));
		const FString Digest = GetMapManifestString(*Entry, TEXT("sha256")).ToLower();
		const FString FileName = FPaths::GetCleanFilename(GetMapManifestString(*Entry, TEXT("path")));
		int32 Size = 0;
		const bool bHasSize = TryGetIndexField(*Entry, TEXT("bytes"), Size);
		const FString Path = CombineResourcePath(AssetDirectory, FileName);
		TArray<uint8> Bytes;
		FString ReadError;
		if (Id.IsEmpty() || Digest.Len() != 64 || !bHasSize || Size <= 0 || FileName.IsEmpty() || OutPaths.Contains(Id))
		{
			return FailSamplingMap(TEXT("A file asset must have a valid identifier, checksum and byte count."), OutError);
		}
		if (!Source.Read(Path, Bytes, ReadError) || Bytes.Num() != Size || Sha256Hex(Bytes) != Digest)
		{
			return FailSamplingMap(FString::Printf(TEXT("File-asset verification failed: %s"), *Id), OutError);
		}
		OutPaths.Add(Id, Path);
		OutSha256.Add(Id, Digest);
	}
	for (const TCHAR* Required : {TEXT("dhi_head_lod0"), TEXT("fnv1_correspondence"), TEXT("dhi_to_fnv1_correspondences"), TEXT("fnv1_uv_seam_corrections")})
	{
		if (!OutPaths.Contains(Required))
		{
			return FailSamplingMap(FString::Printf(TEXT("The reprojection manifest lacks the asset %s."), Required), OutError);
		}
	}
	return true;
}
}

bool BuildFNv1SamplingMap(const IResourceSource& Source, const FString& AssetDirectory, FIntPoint Size, FFNv1SamplingMap& OutMap, FString& OutError)
{
	using namespace Private;
	OutMap = FFNv1SamplingMap();
	if (Size.X <= 0 || Size.Y <= 0)
	{
		return FailSamplingMap(TEXT("Sampling-map dimensions must be positive integers."), OutError);
	}
	TMap<FString, FString> Paths;
	TMap<FString, FString> Sha256;
	if (!LoadAssetEntries(Source, AssetDirectory, Paths, Sha256, OutError))
	{
		return false;
	}
	FMesh SourceMesh;
	FMesh Target;
	if (!LoadObj(Source, Paths[TEXT("dhi_head_lod0")], SourceMesh, OutError) || !LoadObj(Source, Paths[TEXT("fnv1_correspondence")], Target, OutError))
	{
		return false;
	}
	TSharedPtr<FJsonObject> Correspondences;
	TSharedPtr<FJsonObject> Corrections;
	if (!ReadJSON(Source, Paths[TEXT("dhi_to_fnv1_correspondences")], Correspondences, OutError) || !ReadJSON(Source, Paths[TEXT("fnv1_uv_seam_corrections")], Corrections, OutError))
	{
		return false;
	}
	TArray<FVector2f> MappedUV;
	if (!SourceVertexUVs(SourceMesh, Target, Correspondences, MappedUV, OutError))
	{
		return false;
	}
	const TSharedPtr<FJsonObject>* BaseHashes = nullptr;
	if (!Corrections->TryGetObjectField(TEXT("base_asset_sha256"), BaseHashes) || !BaseHashes || !BaseHashes->IsValid())
	{
		return FailSamplingMap(TEXT("UV seam corrections do not name their base assets."), OutError);
	}
	for (const auto& Pair : (*BaseHashes)->Values)
	{
		const FString Key(*Pair.Key);
		FString Digest;
		if (!Pair.Value.IsValid() || !Pair.Value->TryGetString(Digest) || !Sha256.Contains(Key) || Sha256[Key] != Digest.ToLower())
		{
			return FailSamplingMap(TEXT("UV seam corrections do not match the bundled mapping assets."), OutError);
		}
	}
	// The corrections index the vertices and faces of the two meshes, so they have to name both: corrections that name
	// fewer, or none, were made for other data.
	for (const TCHAR* MeshAsset : {TEXT("dhi_head_lod0"), TEXT("fnv1_correspondence")})
	{
		if (!(*BaseHashes)->HasField(MeshAsset))
		{
			return FailSamplingMap(FString::Printf(TEXT("UV seam corrections do not name the base asset %s."), MeshAsset), OutError);
		}
	}
	TMap<FCornerKey, FVector2f> Overrides;
	if (!SourceCornerOverrides(SourceMesh, Target, Corrections, Overrides, OutError))
	{
		return false;
	}
	OutMap.Size = Size;
	OutMap.AssetSha256 = Sha256;
	OutMap.Version = ReprojectionVersion;
	BuildMap(Target, MappedUV, Overrides, OutMap);
	if (OutMap.CoveredTexels <= 0)
	{
		return FailSamplingMap(TEXT("The sampling map covers no texel of the target atlas."), OutError);
	}
	return true;
}

FString DefaultFNv1AssetDirectory()
{
	return TEXT("FNv1Reprojection");
}

namespace Private
{
/**
 * The bundled map of the process, for the default resource source Source (resolved by the caller). The lock is held
 * during a build, so a second caller waits for the first build. The map serves only the source it was built from while
 * that source lives and is current, so that a re-import of the default config asset, or another override folder, builds
 * the map of the new assets. The lock is never re-entered: a build reads Source only.
 */
TSharedPtr<const FFNv1SamplingMap> GetOrBuildDefaultMap(const TSharedPtr<const IResourceSource>& Source, FString& OutError)
{
	static UE::FMutex Lock;
	static TWeakPtr<const IResourceSource> BuiltFrom;
	static TSharedPtr<const FFNv1SamplingMap> Default;
	if (!Source.IsValid())
	{
		return nullptr;
	}
	// A source replaced meanwhile gets a map of its own, built without the lock, and does not evict the current one.
	if (!Source->IsCurrent())
	{
		TSharedPtr<FFNv1SamplingMap> Built = MakeShared<FFNv1SamplingMap>();
		return BuildFNv1SamplingMap(*Source, DefaultFNv1AssetDirectory(), FIntPoint(FNv1OutputWidth, FNv1OutputHeight), *Built, OutError) ? Built : nullptr;
	}
	UE::TUniqueLock ScopeLock(Lock);
	if (!Default.IsValid() || BuiltFrom.Pin() != Source)
	{
		TSharedPtr<FFNv1SamplingMap> Built = MakeShared<FFNv1SamplingMap>();
		if (!BuildFNv1SamplingMap(*Source, DefaultFNv1AssetDirectory(), FIntPoint(FNv1OutputWidth, FNv1OutputHeight), *Built, OutError))
		{
			return nullptr;
		}
		Default = Built;
		BuiltFrom = Source;
	}
	return Default;
}
}

TSharedPtr<const FFNv1SamplingMap> GetDefaultFNv1SamplingMap(FString& OutError)
{
	const TSharedPtr<const IResourceSource> Source = GetDefaultResourceSource(OutError);
	return Private::GetOrBuildDefaultMap(Source, OutError);
}

namespace Private
{
/** The task of StartDefaultFNv1SamplingMapBuild: set, waited for and reset on the game thread only. */
UE::Tasks::FTask& DefaultMapTask()
{
	static UE::Tasks::FTask Task;
	return Task;
}
}

void StartDefaultFNv1SamplingMapBuild()
{
	check(IsInGameThread());
	static bool bStarted = false;
	if (bStarted)
	{
		return;
	}
	bStarted = true;
	// The default source is resolved here, on the calling thread; the task reads files and computes only.
	FString Error;
	const TSharedPtr<const IResourceSource> Source = GetDefaultResourceSource(Error);
	if (!Source.IsValid())
	{
		return;
	}
	UE_LOGF(LogTextureSynthesisStylization, Log, "The background build of the default FNv1 sampling map started (%ls)", *Source->GetDescription());
	Private::DefaultMapTask() = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Source]()
	{
		const double StartSeconds = FPlatformTime::Seconds();
		FString BuildError;
		if (!Private::GetOrBuildDefaultMap(Source, BuildError).IsValid())
		{
			UE_LOGF(LogTextureSynthesisStylization, Warning, "The background build of the default FNv1 sampling map failed: %ls", *BuildError);
			return;
		}
		UE_LOGF(LogTextureSynthesisStylization, Log, "The background build of the default FNv1 sampling map finished in %.1f ms", (FPlatformTime::Seconds() - StartSeconds) * 1000.0);
	});
}

void WaitForDefaultFNv1SamplingMapBuild()
{
	check(IsInGameThread());
	UE::Tasks::FTask& Task = Private::DefaultMapTask();
	if (Task.IsValid())
	{
		Task.Wait();
		// Released, so that the static holds no completed task until the exit.
		Task = UE::Tasks::FTask();
	}
}
}

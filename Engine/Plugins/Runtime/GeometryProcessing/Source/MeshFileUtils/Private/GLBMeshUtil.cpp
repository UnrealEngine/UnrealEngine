// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GLBMeshUtil.h"

#include "Containers/StringConv.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "GeometryBase.h"
#include "Math/NumericLimits.h"

#include <fstream>

using namespace UE::Geometry;

namespace UE::Private::GLBMeshUtilLocals
{

// The asset.version the JSON chunk declares, distinct from the GLB container version below.
constexpr const TCHAR* GLTFAssetVersion = TEXT("2.0");

// glTF 2.0 enumerants, section 5
constexpr uint32 ComponentTypeFloat = 5126;
constexpr uint32 ComponentTypeUnsignedInt = 5125;
constexpr uint32 TargetArrayBuffer = 34962;
constexpr uint32 TargetElementArrayBuffer = 34963;
constexpr uint32 PrimitiveModeTriangles = 4;

// GLB container, glTF 2.0 spec section 4.4. Every field is little-endian.
constexpr uint32 GLBMagic = 0x46546C67;      // "glTF"
constexpr uint32 GLBVersion = 2;
constexpr int64 GLBHeaderSize = 12;
constexpr int64 GLBChunkHeaderSize = 8;
constexpr uint32 ChunkTypeJson = 0x4E4F534A; // "JSON"
constexpr uint32 ChunkTypeBin = 0x004E4942;  // "BIN\0"

/**
 * One position paired with one element from each overlay. glTF allows a single value per vertex, so
 * a position whose overlays disagree between corners has to be emitted once per distinct tuple.
 */
struct FVertexKey
{
	int32 VertexID = FDynamicMesh3::InvalidID;
	int32 NormalID = FDynamicMesh3::InvalidID;
	int32 TangentID = FDynamicMesh3::InvalidID;
	int32 BiTangentID = FDynamicMesh3::InvalidID;
	int32 UVID = FDynamicMesh3::InvalidID;

	bool operator==(const FVertexKey& Other) const
	{
		return VertexID == Other.VertexID
			&& NormalID == Other.NormalID
			&& TangentID == Other.TangentID
			&& BiTangentID == Other.BiTangentID
			&& UVID == Other.UVID;
	}
};

uint32 GetTypeHash(const FVertexKey& Key)
{
	return HashCombineFast(::GetTypeHash(Key.VertexID), ::GetTypeHash(Key.NormalID), ::GetTypeHash(Key.TangentID),
		::GetTypeHash(Key.BiTangentID), ::GetTypeHash(Key.UVID));
}

/** One buffer view and the one accessor that reads it. Semantic is null for the index accessor. */
struct FAccessor
{
	const TCHAR* Semantic = nullptr;
	const TCHAR* Type = nullptr;
	uint32 ComponentType = ComponentTypeFloat;
	uint32 Target = TargetArrayBuffer;
	int32 Count = 0;
	int64 ByteOffset = 0;
	int64 ByteLength = 0;
	FString Bounds;
};

/** Unreal is left-handed Z-up; glTF is right-handed Y-up, so Y and Z exchange. */
FVector3f ConvertVector(const FVector3f& Vector, bool bConvert)
{
	return bConvert ? FVector3f(Vector.X, Vector.Z, Vector.Y) : Vector;
}

/**
 * Non-finite data is corrupt rather than degenerate, so it fails the write instead of taking a
 * fallback: a NaN that reaches a renderer or a provider is far harder to trace back than a refusal.
 */
bool RejectNonFinite(const TCHAR* Attribute, int32 VertexID)
{
	UE_LOGF(LogGeometry, Warning, "WriteGLB: vertex %d carries a non-finite %ls; refusing to write.", VertexID, Attribute);
	return false;
}

FString FormatVector3(const FVector3f& Vector)
{
	return FString::Printf(TEXT("[%.9g,%.9g,%.9g]"), Vector.X, Vector.Y, Vector.Z);
}

void AppendUInt32(TArray64<uint8>& Out, uint32 Value)
{
	Out.Add(static_cast<uint8>(Value & 0xFFu));
	Out.Add(static_cast<uint8>((Value >> 8) & 0xFFu));
	Out.Add(static_cast<uint8>((Value >> 16) & 0xFFu));
	Out.Add(static_cast<uint8>((Value >> 24) & 0xFFu));
}

/** Source is released once copied, so the staged array and the buffer are never both large. */
template<typename ElementType>
void AppendAndRelease(TArray64<uint8>& Buffer, TArray<ElementType>& Source)
{
	Buffer.Append(reinterpret_cast<const uint8*>(Source.GetData()), Source.Num() * static_cast<int64>(sizeof(ElementType)));
	Source.Empty();
}

/**
 * The attribute set's constructor creates empty layers, so a pointer test reports true for no data.
 * An overlay not grown alongside its parent reads past ElementTriangles in IsSetTriangle.
 */
template<typename OverlayType>
bool HasElements(const OverlayType* Overlay)
{
	return Overlay != nullptr && Overlay->ElementCount() > 0 && Overlay->IsTriangleStorageValid();
}

} // end namespace GLBMeshUtilLocals

namespace UE::MeshFileUtils
{
	bool WriteGLB(TArray64<uint8>& OutBytes, const FDynamicMesh3& Mesh, const FWriteGLBSettings& Settings)
	{
		using namespace UE::Private::GLBMeshUtilLocals;

		OutBytes.Reset();

		if (Mesh.TriangleCount() == 0)
		{
			return false;
		}

		const FDynamicMeshAttributeSet* Attributes = Mesh.HasAttributes() ? Mesh.Attributes() : nullptr;

		const FDynamicMeshNormalOverlay* Normals = nullptr;
		const FDynamicMeshNormalOverlay* Tangents = nullptr;
		const FDynamicMeshNormalOverlay* BiTangents = nullptr;
		const FDynamicMeshUVOverlay* UVs = nullptr;

		if (Attributes != nullptr)
		{
			if (Settings.bWriteNormals && HasElements(Attributes->PrimaryNormals()))
			{
				Normals = Attributes->PrimaryNormals();
			}

			// glTF defines TANGENT only beside NORMAL, and the w component needs the bitangent.
			if (Settings.bWriteTangents && Normals != nullptr
				&& HasElements(Attributes->PrimaryTangents()) && HasElements(Attributes->PrimaryBiTangents()))
			{
				Tangents = Attributes->PrimaryTangents();
				BiTangents = Attributes->PrimaryBiTangents();
			}

			if (Settings.bWriteUVs && HasElements(Attributes->PrimaryUV()))
			{
				UVs = Attributes->PrimaryUV();
			}
		}

		const bool bHasTextures = Settings.Material != nullptr
			&& (!Settings.Material->BaseColorPNG.IsEmpty() || !Settings.Material->NormalPNG.IsEmpty() || !Settings.Material->PackedORMPNG.IsEmpty());

		if (bHasTextures && UVs == nullptr)
		{
			UE_LOGF(LogGeometry, Warning, "WriteGLB: textured mesh has no UVs; refusing to write.");
			return false;
		}

		TArray<FVector3f> Positions;
		TArray<FVector3f> OutNormals;
		TArray<FVector4f> OutTangents;
		TArray<FVector2f> OutUVs;
		TArray<uint32> Indices;

		Positions.Reserve(Mesh.VertexCount());
		Indices.Reserve(Mesh.TriangleCount() * 3);

		TMap<FVertexKey, uint32> Emitted;
		Emitted.Reserve(Mesh.VertexCount());

		FVector3f PositionMin(TNumericLimits<float>::Max());
		FVector3f PositionMax(TNumericLimits<float>::Lowest());

		// The Y/Z exchange mirrors the mesh, which turns Unreal's clockwise front faces into the
		// counter-clockwise ones glTF requires. Without it, the winding has to be reversed instead.
		static constexpr int32 SourceOrder[3] = { 0, 1, 2 };
		static constexpr int32 ReversedOrder[3] = { 0, 2, 1 };
		const int32* CornerOrder = Settings.bConvertCoordinateSystem ? SourceOrder : ReversedOrder;

		for (int32 TID : Mesh.TriangleIndicesItr())
		{
			const bool bHasUVTriangle = UVs != nullptr && UVs->IsSetTriangle(TID);
			if (bHasTextures && !bHasUVTriangle)
			{
				UE_LOGF(LogGeometry, Warning, "WriteGLB: textured mesh has an unassigned UV triangle; refusing to write.");
				return false;
			}

			const FIndex3i Triangle = Mesh.GetTriangle(TID);
			const FIndex3i NormalTriangle = (Normals != nullptr && Normals->IsSetTriangle(TID)) ? Normals->GetTriangle(TID) : FIndex3i::Invalid();
			const FIndex3i TangentTriangle = (Tangents != nullptr && Tangents->IsSetTriangle(TID)) ? Tangents->GetTriangle(TID) : FIndex3i::Invalid();
			const FIndex3i BiTangentTriangle = (BiTangents != nullptr && BiTangents->IsSetTriangle(TID)) ? BiTangents->GetTriangle(TID) : FIndex3i::Invalid();
			const FIndex3i UVTriangle = bHasUVTriangle ? UVs->GetTriangle(TID) : FIndex3i::Invalid();

			for (int32 Slot = 0; Slot < 3; ++Slot)
			{
				const int32 Corner = CornerOrder[Slot];

				FVertexKey Key;
				Key.VertexID = Triangle[Corner];
				Key.NormalID = NormalTriangle[Corner];
				Key.TangentID = TangentTriangle[Corner];
				Key.BiTangentID = BiTangentTriangle[Corner];
				Key.UVID = UVTriangle[Corner];

				if (const uint32* Existing = Emitted.Find(Key))
				{
					Indices.Add(*Existing);
					continue;
				}

				const FVector3d ScaledPosition = Mesh.GetVertex(Key.VertexID) * Settings.UnitScale;
				const FVector3f Position = ConvertVector(FVector3f(static_cast<float>(ScaledPosition.X),
					static_cast<float>(ScaledPosition.Y), static_cast<float>(ScaledPosition.Z)), Settings.bConvertCoordinateSystem);

				// The narrowing above overflows a finite double past the float range to infinity. Per
				// vertex, not on the bounds: a NaN sets min and max, then the next vertex clears both.
				if (Position.ContainsNaN())
				{
					return RejectNonFinite(TEXT("position"), Key.VertexID);
				}

				const uint32 NewIndex = static_cast<uint32>(Positions.Num());
				Positions.Add(Position);
				PositionMin = PositionMin.ComponentMin(Position);
				PositionMax = PositionMax.ComponentMax(Position);

				if (Normals != nullptr)
				{
					const FVector3f SourceNormal = (Key.NormalID != FDynamicMesh3::InvalidID) ? Normals->GetElement(Key.NormalID) : FVector3f::UnitZ();
					if (SourceNormal.ContainsNaN())
					{
						return RejectNonFinite(TEXT("normal"), Key.VertexID);
					}

					// glTF requires unit length, and GetSafeNormal returns zero for a degenerate element,
					// so the fallback covers an unset corner and a zero-length value alike.
					const FVector3f Normal = ConvertVector(SourceNormal.GetSafeNormal(UE_SMALL_NUMBER, FVector3f::UnitZ()), Settings.bConvertCoordinateSystem);
					OutNormals.Add(Normal);

					if (Tangents != nullptr)
					{
						const FVector3f SourceTangent = (Key.TangentID != FDynamicMesh3::InvalidID) ? Tangents->GetElement(Key.TangentID) : FVector3f::UnitX();
						const FVector3f SourceBiTangent = (Key.BiTangentID != FDynamicMesh3::InvalidID) ? BiTangents->GetElement(Key.BiTangentID) : FVector3f::UnitY();
						if (SourceTangent.ContainsNaN() || SourceBiTangent.ContainsNaN())
						{
							return RejectNonFinite(TEXT("tangent frame"), Key.VertexID);
						}

						const FVector3f Tangent = ConvertVector(SourceTangent.GetSafeNormal(UE_SMALL_NUMBER, FVector3f::UnitX()), Settings.bConvertCoordinateSystem);
						const FVector3f BiTangent = ConvertVector(SourceBiTangent.GetSafeNormal(UE_SMALL_NUMBER, FVector3f::UnitY()), Settings.bConvertCoordinateSystem);

						// glTF rebuilds the bitangent as cross(normal, tangent) * w, so w carries the frame's handedness.
						const float Sign = (FVector3f::DotProduct(FVector3f::CrossProduct(Normal, Tangent), BiTangent) < 0.0f) ? -1.0f : 1.0f;
						OutTangents.Add(FVector4f(Tangent.X, Tangent.Y, Tangent.Z, Settings.bNegateBitangent ? -Sign : Sign));
					}
				}

				if (UVs != nullptr)
				{
					const FVector2f UV = (Key.UVID != FDynamicMesh3::InvalidID) ? UVs->GetElement(Key.UVID) : FVector2f::ZeroVector;
					if (UV.ContainsNaN())
					{
						return RejectNonFinite(TEXT("UV"), Key.VertexID);
					}

					OutUVs.Add(UV);
				}

				Emitted.Add(Key, NewIndex);
				Indices.Add(NewIndex);
			}
		}

		TArray64<uint8> Bin;
		TArray<FAccessor> Accessors;
		Accessors.Reserve(5);

		auto AddAccessor = [&Bin, &Accessors](const TCHAR* Semantic, const TCHAR* Type, uint32 ComponentType, uint32 Target,
			int32 Count, FString Bounds, auto& Source)
		{
			FAccessor Accessor;
			Accessor.Semantic = Semantic;
			Accessor.Type = Type;
			Accessor.ComponentType = ComponentType;
			Accessor.Target = Target;
			Accessor.Count = Count;
			Accessor.Bounds = MoveTemp(Bounds);
			Accessor.ByteOffset = Bin.Num();
			AppendAndRelease(Bin, Source);
			Accessor.ByteLength = Bin.Num() - Accessor.ByteOffset;
			Accessors.Add(MoveTemp(Accessor));
		};

		// The spec requires min and max on POSITION, and readers rely on them.
		const int32 VertexCount = Positions.Num();
		AddAccessor(TEXT("POSITION"), TEXT("VEC3"), ComponentTypeFloat, TargetArrayBuffer, VertexCount,
			FString::Printf(TEXT(",\"min\":%s,\"max\":%s"), *FormatVector3(PositionMin), *FormatVector3(PositionMax)), Positions);

		if (Normals != nullptr)
		{
			AddAccessor(TEXT("NORMAL"), TEXT("VEC3"), ComponentTypeFloat, TargetArrayBuffer, VertexCount, FString(), OutNormals);
		}
		if (Tangents != nullptr)
		{
			AddAccessor(TEXT("TANGENT"), TEXT("VEC4"), ComponentTypeFloat, TargetArrayBuffer, VertexCount, FString(), OutTangents);
		}
		if (UVs != nullptr)
		{
			AddAccessor(TEXT("TEXCOORD_0"), TEXT("VEC2"), ComponentTypeFloat, TargetArrayBuffer, VertexCount, FString(), OutUVs);
		}

		// UNSIGNED_INT unconditionally: a generated mesh passes the 16-bit index range.
		AddAccessor(nullptr, TEXT("SCALAR"), ComponentTypeUnsignedInt, TargetElementArrayBuffer, Indices.Num(), FString(), Indices);

		FString BufferViewsJson;
		FString AccessorsJson;
		FString AttributesJson;
		int32 IndexAccessor = INDEX_NONE;

		for (int32 Index = 0; Index < Accessors.Num(); ++Index)
		{
			const FAccessor& Accessor = Accessors[Index];
			const TCHAR* Separator = (Index == 0) ? TEXT("") : TEXT(",");

			BufferViewsJson += FString::Printf(TEXT("%s{\"buffer\":0,\"byteOffset\":%lld,\"byteLength\":%lld,\"target\":%u}"),
				Separator, Accessor.ByteOffset, Accessor.ByteLength, Accessor.Target);

			AccessorsJson += FString::Printf(TEXT("%s{\"bufferView\":%d,\"componentType\":%u,\"count\":%d,\"type\":\"%s\"%s}"),
				Separator, Index, Accessor.ComponentType, Accessor.Count, Accessor.Type, *Accessor.Bounds);

			if (Accessor.Semantic != nullptr)
			{
				AttributesJson += FString::Printf(TEXT("%s\"%s\":%d"), AttributesJson.IsEmpty() ? TEXT("") : TEXT(","), Accessor.Semantic, Index);
			}
			else
			{
				IndexAccessor = Index;
			}
		}

		FString MaterialJson;
		if (bHasTextures)
		{
			FString ImagesJson;
			FString TexturesJson;
			int32 ImageCount = 0;
			auto AddImage = [&Bin, &BufferViewsJson, &ImagesJson, &TexturesJson, &ImageCount, &Accessors](
				const TArray64<uint8>& PNG, const TCHAR* Name) -> int32
			{
				if (PNG.IsEmpty())
				{
					return INDEX_NONE;
				}

				while (Bin.Num() % 4 != 0)
				{
					Bin.Add(0);
				}

				const int32 ImageIndex = ImageCount++;
				BufferViewsJson += FString::Printf(TEXT(",{\"buffer\":0,\"byteOffset\":%lld,\"byteLength\":%lld}"), Bin.Num(), PNG.Num());
				Bin.Append(PNG);

				const TCHAR* Separator = ImageIndex == 0 ? TEXT("") : TEXT(",");
				ImagesJson += FString::Printf(TEXT("%s{\"name\":\"%s\",\"bufferView\":%d,\"mimeType\":\"image/png\"}"), Separator, Name, Accessors.Num() + ImageIndex);
				TexturesJson += FString::Printf(TEXT("%s{\"source\":%d}"), Separator, ImageIndex);

				return ImageIndex;
			};

			const int32 ColorIndex = AddImage(Settings.Material->BaseColorPNG, TEXT("Color"));
			const int32 NormalIndex = AddImage(Settings.Material->NormalPNG, TEXT("Normal"));
			const int32 ORMIndex = AddImage(Settings.Material->PackedORMPNG, TEXT("ORM"));

			FString PBRJson = FString::Printf(TEXT("\"metallicFactor\":%d,\"roughnessFactor\":1"), ORMIndex == INDEX_NONE ? 0 : 1);

			if (ColorIndex != INDEX_NONE)
			{
				PBRJson += FString::Printf(TEXT(",\"baseColorTexture\":{\"index\":%d}"), ColorIndex);
			}

			if (ORMIndex != INDEX_NONE)
			{
				PBRJson += FString::Printf(TEXT(",\"metallicRoughnessTexture\":{\"index\":%d}"), ORMIndex);
			}

			FString AdditionalMapsJson;

			if (NormalIndex != INDEX_NONE)
			{
				AdditionalMapsJson += FString::Printf(TEXT(",\"normalTexture\":{\"index\":%d}"), NormalIndex);
			}

			if (ORMIndex != INDEX_NONE)
			{
				AdditionalMapsJson += FString::Printf(TEXT(",\"occlusionTexture\":{\"index\":%d}"), ORMIndex);
			}

			MaterialJson = FString::Printf(TEXT(",\"images\":[%s],\"textures\":[%s],\"materials\":[{\"pbrMetallicRoughness\":{%s}%s}]"),
				*ImagesJson, *TexturesJson, *PBRJson, *AdditionalMapsJson);
		}

		const FString Json = FString::Printf(
			TEXT("{\"asset\":{\"version\":\"%s\",\"generator\":\"Unreal Engine MeshFileUtils\"},")
			TEXT("\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],")
			TEXT("\"meshes\":[{\"primitives\":[{\"attributes\":{%s},\"indices\":%d,\"mode\":%u%s}]}],")
			TEXT("\"accessors\":[%s],\"bufferViews\":[%s],\"buffers\":[{\"byteLength\":%lld}]%s}"),
			GLTFAssetVersion, *AttributesJson, IndexAccessor, PrimitiveModeTriangles, bHasTextures ? TEXT(",\"material\":0") : TEXT(""),
			*AccessorsJson, *BufferViewsJson, Bin.Num(), *MaterialJson);

		const FTCHARToUTF8 JsonUtf8(*Json);
		const int64 JsonLength = JsonUtf8.Length();

		// Both chunks end on a 4-byte boundary: the JSON one pads with spaces, the binary one with zeros.
		const int64 JsonPadding = (4 - (JsonLength % 4)) % 4;
		const int64 BinPadding = (4 - (Bin.Num() % 4)) % 4;

		const int64 TotalLength = GLBHeaderSize + GLBChunkHeaderSize + JsonLength + JsonPadding + GLBChunkHeaderSize + Bin.Num() + BinPadding;
		if (TotalLength > static_cast<int64>(MAX_uint32))
		{
			// A GLB records its total length in a uint32.
			return false;
		}

		OutBytes.Reserve(TotalLength);

		AppendUInt32(OutBytes, GLBMagic);
		AppendUInt32(OutBytes, GLBVersion);
		AppendUInt32(OutBytes, static_cast<uint32>(TotalLength));

		AppendUInt32(OutBytes, static_cast<uint32>(JsonLength + JsonPadding));
		AppendUInt32(OutBytes, ChunkTypeJson);
		OutBytes.Append(reinterpret_cast<const uint8*>(JsonUtf8.Get()), JsonLength);
		for (int64 Pad = 0; Pad < JsonPadding; ++Pad)
		{
			OutBytes.Add(0x20);
		}

		AppendUInt32(OutBytes, static_cast<uint32>(Bin.Num() + BinPadding));
		AppendUInt32(OutBytes, ChunkTypeBin);
		OutBytes.Append(Bin.GetData(), Bin.Num());
		for (int64 Pad = 0; Pad < BinPadding; ++Pad)
		{
			OutBytes.Add(0);
		}

		return true;
	}

	bool WriteGLB(const char* Path, const FDynamicMesh3& Mesh, const FWriteGLBSettings& Settings)
	{
		TArray64<uint8> Bytes;
		if (!WriteGLB(Bytes, Mesh, Settings))
		{
			return false;
		}

		std::ofstream FileStream;
		FileStream.open(Path, std::ofstream::out | std::ofstream::binary | std::ofstream::trunc);
		if (!FileStream)
		{
			UE_LOGF(LogGeometry, Warning, "WriteGLB could not open '%s' for writing.", Path);
			return false;
		}

		FileStream.write(reinterpret_cast<const char*>(Bytes.GetData()), static_cast<std::streamsize>(Bytes.Num()));

		// close() flushes, so a disk-full failure only surfaces after it.
		FileStream.close();
		if (!FileStream.good())
		{
			UE_LOGF(LogGeometry, Warning, "WriteGLB wrote '%s' incompletely.", Path);
			return false;
		}

		return true;
	}
}

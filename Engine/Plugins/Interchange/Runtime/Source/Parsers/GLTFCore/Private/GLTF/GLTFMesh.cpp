// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GLTFMesh.h"

#include "ConversionUtilities.h"

namespace GLTF
{
	namespace
	{
		//Feeds a string into a running hash. The length is hashed along with it, so that "ab" followed by "c"
		//cannot hash the same as "a" followed by "bc".
		void HashString(FMD5& MD5, const FString& Value)
		{
			const int32 Len = Value.Len();
			MD5.Update(reinterpret_cast<const uint8*>(&Len), sizeof(Len));
			MD5.Update(reinterpret_cast<const uint8*>(*Value), Len * sizeof(TCHAR));
		}

		//Feeds a set of extras into a running hash. Keys are sorted, so the result depends on the content of the
		//extras and not on the order they happened to be parsed in.
		void HashExtras(FMD5& MD5, const TMap<FString, FString>& Extras)
		{
			TArray<FString> Keys;
			Extras.GetKeys(Keys);
			Keys.Sort();

			//Hashed even when there are none, so that what follows the extras can never be read as one more of them.
			const int32 KeyCount = Keys.Num();
			MD5.Update(reinterpret_cast<const uint8*>(&KeyCount), sizeof(KeyCount));

			for (const FString& Key : Keys)
			{
				HashString(MD5, Key);
				HashString(MD5, Extras[Key]);
			}
		}
	}

	FAttributeAccessors::FAttributeAccessors(const TArray<TPair<EMeshAttributeType, FAccessor&>>& InAttributeAccessors, bool bInMorphTarget)
	{
		
		for (uint8 AttributeTypeCounter = 0; AttributeTypeCounter < EMeshAttributeType::COUNT; AttributeTypeCounter++)
		{
			EMeshAttributeType AttributeType = EMeshAttributeType(AttributeTypeCounter);

			if (InAttributeAccessors.Num() <= AttributeTypeCounter)
			{
				break;
			}

			if (InAttributeAccessors[AttributeType].Key == AttributeType)
			{
				AttributeAccessors.Emplace(AttributeType, InAttributeAccessors[AttributeType].Value);
			}
			else
			{
				//Expectation mismatch, update InAttributeAccessors array based on EMeshAttributeType.
				ensure(false);

				static FAccessor EmptyAccessor;

				AttributeAccessors.Emplace(AttributeType, EmptyAccessor);
			}
		}

		bMorphTarget = bInMorphTarget;
	}

	bool FAttributeAccessors::HasAttributeAccessor(const EMeshAttributeType& Type) const
	{
		if (AttributeAccessors.Num() > Type && AttributeAccessors[Type].Key == Type)
		{
			return AttributeAccessors[Type].Value.IsValid();
		}

		return false;
	}
	
	const FAccessor& FAttributeAccessors::GetAttributeAccessor(const EMeshAttributeType& Type) const
	{
		if (AttributeAccessors.Num() > Type && AttributeAccessors[Type].Key == Type)
		{
			return AttributeAccessors[Type].Value;
		}

		static FAccessor EmptyAccessor;
		return EmptyAccessor;
	}

	bool FAttributeAccessors::AreAttributeAccessorsValid(bool& bHasData, uint32 ExpectedElementCount) const
	{
		bHasData = false;

		for (const TPair<EMeshAttributeType, const FAccessor&> AccessorPair : AttributeAccessors)
		{
			if (AccessorPair.Value.IsValid())
			{
				bHasData = true;

				if (AccessorPair.Value.Count != ExpectedElementCount)
				{
					return false;
				}
				if (!AccessorPair.Value.IsValidDataType(AccessorPair.Key, bMorphTarget))
				{
					return false;
				}
			}
		}

		return true;
	}

	void FAttributeAccessors::HashAttributes(FMD5& MD5) const
	{
		auto HashAccessor = [](FMD5& MD5, const FAccessor& Accessor)
			{
				if (!Accessor.IsValid())
				{
					return;
				}

				FMD5Hash MD5Hash = Accessor.GetHash();
				if (MD5Hash.IsValid())
				{
					MD5.Update(MD5Hash.GetBytes(), MD5Hash.GetSize());
				}
			};

		for (const TPair<EMeshAttributeType, const FAccessor&> AccessorPair : AttributeAccessors)
		{
			HashAccessor(MD5, AccessorPair.Value);
		}
	}

	void FAttributeAccessors::HashAttributeIndices(FMD5& MD5) const
	{
		for (const TPair<EMeshAttributeType, FAccessor&>& AccessorPair : AttributeAccessors)
		{
			//An attribute that is absent contributes nothing at all rather than an empty accessor's index, matching
			//what HasAttributeAccessor reports, so an owner that has an attribute can never hash the same as one
			//that lacks it.
			if (!AccessorPair.Value.IsValid())
			{
				continue;
			}

			//The type is hashed along with the index, otherwise accessor 5 taken as positions could not be told
			//apart from accessor 5 taken as normals.
			const uint8 AttributeType = static_cast<uint8>(AccessorPair.Key);
			const uint32 AccessorIndex = AccessorPair.Value.AccessorIndex;

			MD5.Update(&AttributeType, sizeof(AttributeType));
			MD5.Update(reinterpret_cast<const uint8*>(&AccessorIndex), sizeof(AccessorIndex));
		}
	}

	FMorphTarget::FMorphTarget(const TArray<TPair<EMeshAttributeType, FAccessor&>>& InAttributeAccessors)
		: FAttributeAccessors(InAttributeAccessors, true)
	{
	}

	bool FMorphTarget::IsValid(uint32 ExpectedElementCount) const
	{
		bool bHasData = false;
		if (!AreAttributeAccessorsValid(bHasData, ExpectedElementCount))
		{
			return false;
		}

		return bHasData;
	}

	FMD5Hash FMorphTarget::GetHash() const
	{
		FMD5 MD5;

		HashAttributes(MD5);

		FMD5Hash Hash;
		Hash.Set(MD5);

		return Hash;
	}

	FMD5Hash FMorphTarget::GetSignatureHash() const
	{
		FMD5 MD5;

		HashAttributeIndices(MD5);

		FMD5Hash Hash;
		Hash.Set(MD5);

		return Hash;
	}

	void FMorphTarget::GetPositionDisplacements(TArray<FVector3f>& Buffer) const
	{
		GetAttributeAccessor(EMeshAttributeType::POSITION).GetCoordArray(Buffer);
	}
	int32 FMorphTarget::GetNumberOfPositionDisplacements() const
	{
		return GetAttributeAccessor(EMeshAttributeType::POSITION).Count;
	}

	void FMorphTarget::GetNormalDisplacements(TArray<FVector3f>& Buffer) const
	{
		GetAttributeAccessor(EMeshAttributeType::NORMAL).GetCoordArray(Buffer);
	}
	int32 FMorphTarget::GetNumberOfNormalDisplacements() const
	{
		return GetAttributeAccessor(EMeshAttributeType::NORMAL).Count;
	}

	void FMorphTarget::GetTangentDisplacements(TArray<FVector4f>& Buffer) const
	{
		const FAccessor& Tangent = GetAttributeAccessor(EMeshAttributeType::TANGENT);
		
		if (!Tangent.IsValid())
		{
			return;
		}

		const int32 N = Tangent.Count;
		Buffer.Reserve(N);
		for (int32 Index = 0; Index < N; ++Index)
		{
			const FVector TangentVector = Tangent.GetVec3(Index);
			Buffer.Emplace((FVector3f)GLTF::ConvertVec3(TangentVector), 0.f);
		}
	}
	int32 FMorphTarget::GetNumberOfTangentDisplacements() const
	{
		return GetAttributeAccessor(EMeshAttributeType::TANGENT).Count;
	}

	bool FMorphTarget::HasTexCoordDisplacements(uint32 Index) const
	{
		if (Index < SupportedTexCoordNum)
		{
			const uint32 TexcoordAttributeIndex = EMeshAttributeType::TEXCOORD_0 + Index;
			return HasAttributeAccessor(EMeshAttributeType(TexcoordAttributeIndex));
		}

		return false;
	}
	void FMorphTarget::GetTexCoordDisplacements(uint32 Index, TArray<FVector2f>& Buffer) const
	{
		if (Index < SupportedTexCoordNum)
		{
			const uint32 TexcoordAttributeIndex = EMeshAttributeType::TEXCOORD_0 + Index;
			return GetAttributeAccessor(EMeshAttributeType(TexcoordAttributeIndex)).GetVec2Array(Buffer);
		}
	}
	int32 FMorphTarget::GetNumberOfTexCoordDisplacements(uint32 Index) const
	{
		if (Index < SupportedTexCoordNum)
		{
			const uint32 TexcoordAttributeIndex = EMeshAttributeType::TEXCOORD_0 + Index;
			return GetAttributeAccessor(EMeshAttributeType(TexcoordAttributeIndex)).Count;
		}

		return 0;
	}

	void FMorphTarget::GetColorDeltas(TArray<FVector4f>& Buffer) const
	{
		const FAccessor& Color0Deltas = GetAttributeAccessor(EMeshAttributeType::COLOR_0);

		if (!Color0Deltas.IsValid())
		{
			return;
		}

		if (Color0Deltas.Type == FAccessor::EType::Vec4)
		{
			Color0Deltas.GetVec4Array(Buffer);
		}
		else if (Color0Deltas.Type == FAccessor::EType::Vec3)
		{
			const int32 N = Color0Deltas.Count;
			Buffer.Reserve(N);
			for (int32 Index = 0; Index < N; ++Index)
			{
				const FVector Vec = Color0Deltas.GetVec3(Index);
				Buffer.Emplace((FVector3f)Vec, 0.f);
			}
		}
	}
	int32 FMorphTarget::GetNumberOfColorDeltas() const
	{
		return GetAttributeAccessor(EMeshAttributeType::COLOR_0).Count;
	}


	const TArray<FPrimitive::EMode> FPrimitive::SupportedModes = { FPrimitive::EMode::Triangles, FPrimitive::EMode::TriangleStrip, FPrimitive::EMode::TriangleFan };
	FString FPrimitive::ToString(const FPrimitive::EMode& Mode)
	{
		switch (Mode)
		{
			case EMode::Points:         return TEXT("POINTS");
			case EMode::Lines:          return TEXT("LINES");
			case EMode::LineLoop:       return TEXT("LINE_LOOP");
			case EMode::LineStrip:      return TEXT("LINE_STRIP");
			case EMode::Triangles:      return TEXT("TRIANGLES");
			case EMode::TriangleStrip:  return TEXT("TRIANGLE_STRIP");
			case EMode::TriangleFan:    return TEXT("TRIANGLE_FAN");

			case EMode::Unknown:
			default:                    return TEXT("UNKNOWN");
		}
	}

	FPrimitive::FPrimitive(EMode InMode, int32 InMaterial, const FAccessor& InIndices, const TArray<TPair<EMeshAttributeType, FAccessor&>>& InAttributeAccessors)
	    : FAttributeAccessors(InAttributeAccessors, false)
		, Mode(InMode)
	    , MaterialIndex(InMaterial)
	    , Indices(InIndices)
	{
		
	}

	void FPrimitive::GenerateIsValidCache()
	{
		bIsValidCache = IsValidPrivate();
	}

	bool FPrimitive::IsValid() const
	{
		if (bIsValidCache.IsSet())
		{
			return bIsValidCache.GetValue();
		}
		else
		{
			return IsValidPrivate();
		}
	}

	bool FPrimitive::IsValidPrivate() const
	{
		//Position is always required:
		if (bDracoDecodeFailed || !HasPositions())
		{
			return false;
		}

		const uint32 VertexCount = GetAttributeAccessor(EMeshAttributeType::POSITION).Count;
		
		//Validate Index Ranges:
		{
			TArray<uint32> IndicesValues;
			GetTriangleIndices(IndicesValues);
			for (uint32 Index : IndicesValues)
			{
				if (VertexCount <= Index)
				{
					return false;
				}
			}
		}

		// make sure all semantic attributes meet the spec
		bool bHasData = false;
		if (!AreAttributeAccessorsValid(bHasData, VertexCount))
		{
			return false;
		}

		//Morph Targets:
		for (const FMorphTarget& MorphTarget : MorphTargets)
		{
			if (!MorphTarget.IsValid(VertexCount))
			{
				return false;
			}
		}

		//Joint/Weight Sets (like the attribute accessors, every accessor that is present must meet the spec):
		for (const FJointWeightSet& JointWeightSet : JointWeightSets)
		{
			const FAccessor& Joints = JointWeightSet.Joints;
			const FAccessor& Weights = JointWeightSet.Weights;
			if ((Joints.IsValid() && (Joints.Count != VertexCount || !Joints.IsValidJointIndices()))
				|| (Weights.IsValid() && (Weights.Count != VertexCount || !Weights.IsValidJointWeights())))
			{
				return false;
			}
		}

		return true;
	}

	FMD5Hash FPrimitive::GetHash() const
	{
		if (!IsValid())
		{
			return FMD5Hash();
		}

		auto HashAccessor = [](FMD5& MD5, const FAccessor& Accessor)
		{
			if (!Accessor.IsValid())
			{
				return;
			}

			FMD5Hash MD5Hash = Accessor.GetHash();
			if (MD5Hash.IsValid())
			{
				MD5.Update(MD5Hash.GetBytes(), MD5Hash.GetSize());
			}
		};

		FMD5 MD5;

		uint8 ModeInt = static_cast<uint8>(Mode);
		MD5.Update(&ModeInt, sizeof(ModeInt));
		MD5.Update(reinterpret_cast<const uint8*>(&MaterialIndex), sizeof(MaterialIndex));

		HashAccessor(MD5, Indices);

		HashAttributes(MD5);

		// Hashed right after the attributes, where JOINTS_0/WEIGHTS_0 used to be, so single-set primitives keep their hash.
		for (const FJointWeightSet& JointWeightSet : JointWeightSets)
		{
			HashAccessor(MD5, JointWeightSet.Joints);
			HashAccessor(MD5, JointWeightSet.Weights);
		}

		//Morph Targets:
		for (const FMorphTarget& MorphTarget : MorphTargets)
		{
			FMD5Hash MorphTargetHash = MorphTarget.GetHash();
			if (MorphTargetHash.IsValid())
			{
				MD5.Update(MorphTargetHash.GetBytes(), MorphTargetHash.GetSize());
			}
		}

		FMD5Hash Hash;
		Hash.Set(MD5);
		return Hash;
	}

	FMD5Hash FPrimitive::GetSignatureHash() const
	{
		FMD5 MD5;

		//Note: MaterialIndex and VariantMappings are left out on purpose, the material assignment is the one
		//difference two primitives are allowed to have and still count as the same geometry.
		//Unlike GetHash() an invalid primitive is hashed as well: an identity test may not declare two meshes
		//equal just because what differs between them is invalid.

		const uint8 ModeInt = static_cast<uint8>(Mode);
		MD5.Update(&ModeInt, sizeof(ModeInt));

		const uint32 IndicesAccessorIndex = Indices.IsValid() ? Indices.AccessorIndex : MAX_uint32;
		MD5.Update(reinterpret_cast<const uint8*>(&IndicesAccessorIndex), sizeof(IndicesAccessorIndex));

		HashAttributeIndices(MD5);

		//The joint influences are part of the signature (FAsset::ResolveSharedMeshGeometry relies on it). The set
		//count goes first, like the morph target count below; then, as in HashAttributeIndices, every present
		//accessor's index along with what it is: its set index and whether it holds joints or weights.
		const int32 JointWeightSetCount = JointWeightSets.Num();
		MD5.Update(reinterpret_cast<const uint8*>(&JointWeightSetCount), sizeof(JointWeightSetCount));
		for (int32 SetIndex = 0; SetIndex < JointWeightSetCount; ++SetIndex)
		{
			const FJointWeightSet& JointWeightSet = JointWeightSets[SetIndex];
			for (const FAccessor* Accessor : { &JointWeightSet.Joints, &JointWeightSet.Weights })
			{
				if (Accessor->IsValid())
				{
					const uint32 Slot = static_cast<uint32>(SetIndex) * 2 + (Accessor == &JointWeightSet.Weights ? 1 : 0);
					MD5.Update(reinterpret_cast<const uint8*>(&Slot), sizeof(Slot));
					MD5.Update(reinterpret_cast<const uint8*>(&Accessor->AccessorIndex), sizeof(Accessor->AccessorIndex));
				}
			}
		}

		//Extras end up as user defined attributes on the mesh node, so two primitives that disagree on them are not
		//interchangeable.
		HashExtras(MD5, Extras);

		//Hashed up front, so that a morph target's signature can never be read as the start of one more of them.
		const int32 MorphTargetCount = MorphTargets.Num();
		MD5.Update(reinterpret_cast<const uint8*>(&MorphTargetCount), sizeof(MorphTargetCount));

		//Which morph target is which matters: an instantiation addresses them by name, and the names are handed out
		//in this order (see FAsset::GenerateNames), so two primitives holding the same displacements in a different
		//order are not interchangeable.
		for (const FMorphTarget& MorphTarget : MorphTargets)
		{
			const FMD5Hash MorphTargetHash = MorphTarget.GetSignatureHash();
			MD5.Update(MorphTargetHash.GetBytes(), MorphTargetHash.GetSize());
		}

		FMD5Hash Hash;
		Hash.Set(MD5);
		return Hash;
	}

	bool FPrimitive::HasTexCoords(uint32 Index) const
	{
		if (Index < SupportedTexCoordNum)
		{
			const uint32 TexcoordAttributeIndex = EMeshAttributeType::TEXCOORD_0 + Index;
			return HasAttributeAccessor(EMeshAttributeType(TexcoordAttributeIndex));
		}

		return false;
		
	}

	void FPrimitive::GetPositions(TArray<FVector3f>& Buffer) const
	{
		GetAttributeAccessor(EMeshAttributeType::POSITION).GetCoordArray(Buffer);
	}

	void FPrimitive::GetNormals(TArray<FVector3f>& Buffer) const
	{
		GetAttributeAccessor(EMeshAttributeType::NORMAL).GetCoordArray(Buffer);
	}

	void FPrimitive::GetTangents(TArray<FVector4f>& Buffer) const
	{
		const FAccessor& Accessor = GetAttributeAccessor(EMeshAttributeType::TANGENT);

		if (!Accessor.IsValid())
		{
			return;
		}

		Buffer.Reserve(Accessor.Count);
		for (uint32 Index = 0; Index < Accessor.Count; ++Index)
		{
			Buffer.Push((FVector4f)GLTF::ConvertTangent(Accessor.GetVec4(Index)));
		}
	}

	void FPrimitive::GetTexCoords(uint32 Index, TArray<FVector2f>& Buffer) const
	{
		if (Index < SupportedTexCoordNum)
		{
			const uint32 TexcoordAttributeIndex = EMeshAttributeType::TEXCOORD_0 + Index;
			return GetAttributeAccessor(EMeshAttributeType(TexcoordAttributeIndex)).GetVec2Array(Buffer);
		}
	}

	void FPrimitive::GetColors(TArray<FVector4f>& Buffer) const
	{
		const FAccessor& Accessor = GetAttributeAccessor(EMeshAttributeType::COLOR_0);

		if (!Accessor.IsValid())
		{
			return;
		}

		if (Accessor.Type == FAccessor::EType::Vec4)
		{
			Accessor.GetVec4Array(Buffer);
		}
		else if (Accessor.Type == FAccessor::EType::Vec3)
		{
			const int32 N = Accessor.Count;
			Buffer.Reserve(N);
			for (int32 Index = 0; Index < N; ++Index)
			{
				const FVector Vec = Accessor.GetVec3(Index);
				Buffer.Emplace((FVector3f)Vec, 1.f);
			}
		}
	}

	void FPrimitive::GetJointInfluences(TArray<FJointInfluence>& Buffer) const
	{
		GetJointInfluences(0, Buffer);
	}

	uint32 FPrimitive::GetNumberOfJointWeightSets() const
	{
		uint32 NumberOfSets = 0;
		for (const FJointWeightSet& JointWeightSet : JointWeightSets)
		{
			if (!JointWeightSet.Joints.IsValid() || !JointWeightSet.Weights.IsValid())
			{
				break;
			}
			++NumberOfSets;
		}
		return NumberOfSets;
	}

	void FPrimitive::GetJointInfluences(uint32 Index, TArray<FJointInfluence>& Buffer) const
	{
		const int32 SetIndex = static_cast<int32>(Index);
		if (!JointWeightSets.IsValidIndex(SetIndex))
		{
			return;
		}

		const FAccessor& Joints = JointWeightSets[SetIndex].Joints;
		const FAccessor& Weights = JointWeightSets[SetIndex].Weights;

		// Same condition as GetNumberOfJointWeightSets and validation, so this is safe to call on any set.
		if (!Joints.IsValid() || !Weights.IsValid() || Weights.Count != Joints.Count)
		{
			return;
		}

		// return a flat array that corresponds 1-to-1 with vertex positions
		const int32 N = Joints.Count;
		Buffer.Reserve(N);
		for (int32 VertexIndex = 0; VertexIndex < N; ++VertexIndex)
		{
			FJointInfluence& Joint = Buffer.Emplace_GetRef(Weights.GetVec4(VertexIndex));
			Joints.GetUnsignedInt16x4(VertexIndex, Joint.ID);
		}
	}

	FTriangle FPrimitive::TriangleVerts(uint32 T) const
	{
		FTriangle Result;
		if (T >= TriangleCount())
			return Result;

		const bool Indexed = Indices.IsValid();
		switch (Mode)
		{
		case EMode::Triangles:
			if (Indexed)
			{
				Result.A = Indices.GetUnsignedInt(3 * T);
				Result.B = Indices.GetUnsignedInt(3 * T + 1);
				Result.C = Indices.GetUnsignedInt(3 * T + 2);
			}
			else
			{
				Result.A = 3 * T;
				Result.B = 3 * T + 1;
				Result.C = 3 * T + 2;
			}
			break;
		case EMode::TriangleStrip:
			// are indexed TriangleStrip & TriangleFan valid?
			// I don't see anything in the spec that says otherwise...
			if (Indexed)
			{
				if (T % 2 == 0)
				{
					Result.A = Indices.GetUnsignedInt(T);
					Result.B = Indices.GetUnsignedInt(T + 1);
				}
				else
				{
					Result.A = Indices.GetUnsignedInt(T + 1);
					Result.B = Indices.GetUnsignedInt(T);
				}
				Result.C = Indices.GetUnsignedInt(T + 2);
			}
			else
			{
				if (T % 2 == 0)
				{
					Result.A = T;
					Result.B = T + 1;
				}
				else
				{
					Result.A = T + 1;
					Result.B = T;
				}
				Result.C = T + 2;
			}
			break;
		case EMode::TriangleFan:
			if (Indexed)
			{
				Result.A = Indices.GetUnsignedInt(0);
				Result.B = Indices.GetUnsignedInt(T + 1);
				Result.C = Indices.GetUnsignedInt(T + 2);
			}
			else
			{
				Result.A = 0;
				Result.B = T + 1;
				Result.C = T + 2;
			}
			break;
		default:
			break;
		}

		return Result;
	}

	void FPrimitive::GetTriangleIndices(TArray<uint32>& Buffer) const
	{
		if (Mode == EMode::Triangles)
		{
			if (Indices.IsValid())
			{
				return Indices.GetUnsignedIntArray(Buffer);
			}
			else
			{
				// generate indices [0 1 2][3 4 5]...
				const uint32 N = TriangleCount() * 3;
				Buffer.Reserve(N);
				for (uint32 Index = 0; Index < N; ++Index)
				{
					Buffer.Push(Index);
				}
			}
		}
		else
		{
			const uint32 N = TriangleCount() * 3;
			Buffer.Reserve(N);
			for (uint32 Index = 0; Index < TriangleCount(); ++Index)
			{
				FTriangle Tri = TriangleVerts(Index);
				Buffer.Push(Tri.A);
				Buffer.Push(Tri.B);
				Buffer.Push(Tri.C);
			}
		}
	}

	uint32 FPrimitive::VertexCount() const
	{
		if (Indices.IsValid())
			return Indices.Count;
		else
			return GetAttributeAccessor(EMeshAttributeType::POSITION).Count;
	}

	uint32 FPrimitive::TriangleCount() const
	{
		switch (Mode)
		{
		case EMode::Triangles:
			return VertexCount() / 3;
		case EMode::TriangleStrip:
		case EMode::TriangleFan:
			return VertexCount() - 2;
		default:
			return 0;
		}
	}

	FMD5Hash FMesh::GetHash() const
	{
		if (!IsValid())
		{
			return FMD5Hash();
		}

		FMD5 MD5;

		for (const GLTF::FPrimitive& Primitive : Primitives)
		{
			FMD5Hash PrimitiveHash = Primitive.GetHash();
			if (PrimitiveHash.IsValid())
			{
				MD5.Update(PrimitiveHash.GetBytes(), PrimitiveHash.GetSize());
			}
		}

		FMD5Hash Hash;
		Hash.Set(MD5);
		return Hash;
	}

	FMD5Hash FMesh::GetSignatureHash() const
	{
		FMD5 MD5;

		//Hashed up front, so that the mesh's own extras can never be read as one more primitive's signature.
		const int32 PrimitiveCount = Primitives.Num();
		MD5.Update(reinterpret_cast<const uint8*>(&PrimitiveCount), sizeof(PrimitiveCount));

		//Every primitive contributes, including the invalid ones the mesh factory will skip: an extra invalid
		//primitive only costs us a sharing opportunity, while ignoring it here could pair up two meshes whose
		//primitives no longer line up ordinal for ordinal.
		for (const FPrimitive& Primitive : Primitives)
		{
			const FMD5Hash PrimitiveHash = Primitive.GetSignatureHash();
			MD5.Update(PrimitiveHash.GetBytes(), PrimitiveHash.GetSize());
		}

		HashExtras(MD5, Extras);

		//An instantiation addresses the morph targets by name, so two meshes that name theirs differently are not
		//interchangeable. Order matters as much as the names do, it is what pairs each name with a displacement.
		//These are the names the file authored: MorphTargetNames holds generated ones by the time the grouping
		//runs, and those are unique per mesh by construction.
		const int32 MorphTargetNameCount = AuthoredMorphTargetNames.Num();
		MD5.Update(reinterpret_cast<const uint8*>(&MorphTargetNameCount), sizeof(MorphTargetNameCount));

		for (const FString& MorphTargetName : AuthoredMorphTargetNames)
		{
			HashString(MD5, MorphTargetName);
		}

		FMD5Hash Hash;
		Hash.Set(MD5);
		return Hash;
	}

	void FMesh::GetSlotOrderedMaterialIndices(TArray<int32>& OutSlotMaterialIndices) const
	{
		OutSlotMaterialIndices.Reset();

		for (const FPrimitive& Primitive : Primitives)
		{
			//FMeshFactory::FillMeshDescription only creates a polygon group for the primitives it accepts, so we
			//only end up with one slot per polygon group if we skip the same ones.
			if (Primitive.IsValid())
			{
				//In primitive order and deliberately not sorted, see the note on the declaration.
				OutSlotMaterialIndices.AddUnique(Primitive.MaterialIndex);
			}
		}
	}

	//This is a helper functions for the validators.
	//We are allowed to check only the first primitive's morph target count,
	// because if there is a incosonsitency acorss primitive targets then the mesh IsValid will report false already.
	int32 FMesh::NumberOfMorphTargetsPerPrimitive() const
	{
		int32 MorphTargetCounter = Primitives.Num() > 0 ? Primitives[0].MorphTargets.Num() : 0;

		return MorphTargetCounter;
	}

}  // namespace GLTF

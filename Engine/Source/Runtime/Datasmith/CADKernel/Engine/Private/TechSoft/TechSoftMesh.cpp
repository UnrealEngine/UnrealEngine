// Copyright Epic Games, Inc. All Rights Reserved.

#include "CADKernelEngine.h"
#include "TechSoftUtilities.h"

#ifdef WITH_HOOPS
#include "MeshUtilities.h"
#include "TechSoftUniqueObjectImpl.h"

namespace UE::CADKernel::TechSoftUtilities
{
	using namespace UE::CADKernel;

	class FRepresentationToMeshHelper
	{
	public:
		FRepresentationToMeshHelper(const A3DRiRepresentationItem* RepresentationItem, MeshUtilities::FMeshWrapperAbstract& InMeshInterface)
			: MeshInterface(InMeshInterface)
		{
			TechSoft::TUniqueObject<A3DRiRepresentationItemData> RepresentationItemData(RepresentationItem);
			if (!RepresentationItemData.IsValid())
			{
				return;
			}

			A3DEEntityType Type;
			A3DEntityGetType(RepresentationItemData->m_pTessBase, &Type);
			if (Type != kA3DTypeTess3D)
			{
				return;
			}

			TessellationBase = RepresentationItemData->m_pTessBase;

			if (TessellationBase)
			{
				A3DEntityGetType(RepresentationItem, &Type);
				if (Type == kA3DTypeRiBrepModel)
				{
					TechSoft::TUniqueObject<A3DRiBrepModelData> BRepModelData(RepresentationItem);
					if (BRepModelData.IsValid())
					{
						BRepData = BRepModelData->m_pBrepData;
					}
				}
			}
		}

		bool IsValid() const { return TessellationBase != nullptr; }

		bool Convert();

	private:
		struct FTriangleContext
		{
			int32 GroupID = 0;
			uint32 MaterialID = 0;
			FVector2f UVScale;
		};

		bool CollectBRepFaces(TArray<A3DTopoFace*>& BRepFaces, int32& TriangleCount);
		int32 GetTriangleCount(const A3DTessFaceData& FaceTessData);
		bool ParseTriangles(const TArray<A3DTopoFace*>& BRepFaces);

		void GetUVScale(const A3DTopoFace* TopoFace, FVector2f& UVScale);

		void AddFaceTriangle(const FTriangleContext& Context, const uint32 TriangleCount, uint32& StartIndexInOut);
		void AddFaceTriangleWithUniqueNormal(const FTriangleContext& Context, const uint32 TriCount, uint32& StartIndexInOut);
		void AddFaceTriangleWithUniqueNormalAndTexture(const FTriangleContext& Context, const uint32 TriCount, const uint32 TexOffset, uint32& StartIndexInOut);
		void AddFaceTriangleWithTexture(const FTriangleContext& Context, const uint32 TriCount, const uint32 TexOffset, uint32& StartIndexInOut);
		
		void AddFaceTriangleFan(const FTriangleContext& Context, const uint32 TriCount, uint32& StartIndexInOut);
		void AddFaceTriangleFanWithUniqueNormal(const FTriangleContext& Context, const uint32 TriCount, uint32& StartIndexInOut);
		void AddFaceTriangleFanWithUniqueNormalAndTexture(const FTriangleContext& Context, const uint32 TriCount, const uint32 TexOffset, uint32& StartIndexInOut);
		void AddFaceTriangleFanWithTexture(const FTriangleContext& Context, const uint32 TriCount, const uint32 TexOffset, uint32& StartIndexInOut);
		
		void AddFaceTriangleStripe(const FTriangleContext& Context, const uint32 TriCount, uint32& StartIndexInOut);
		void AddFaceTriangleStripeWithTexture(const FTriangleContext& Context, const uint32 TriCount, const uint32 TexOffset, uint32& StartIndexInOut);
		void AddFaceTriangleStripeWithUniqueNormal(const FTriangleContext& Context, const uint32 TriCount, uint32& StartIndexInOut);
		void AddFaceTriangleStripeWithUniqueNormalAndTexture(const FTriangleContext& Context, const uint32 TriCount, const uint32 TexOffset, uint32& StartIndexInOut);

		void AddTriangle(const FTriangleContext& Context, const FArray3i& VertexIndices, const FArray3i& NormalIndices, const FArray3i& TexCoordIndicies)
		{
			FVector3f Normals[3]{
				{(float)TessellationNormals[NormalIndices[0]], (float)TessellationNormals[NormalIndices[0] + 1], (float)TessellationNormals[NormalIndices[0] + 2]},
				{(float)TessellationNormals[NormalIndices[1]], (float)TessellationNormals[NormalIndices[1] + 1], (float)TessellationNormals[NormalIndices[1] + 2]},
				{(float)TessellationNormals[NormalIndices[2]], (float)TessellationNormals[NormalIndices[2] + 1], (float)TessellationNormals[NormalIndices[2] + 2]},
			};
			FVector2f TexCoords[3]{
				{(float)TessellationTexCoords[TexCoordIndicies[0]] * Context.UVScale[0], (float)TessellationTexCoords[TexCoordIndicies[0] + 1] * Context.UVScale[1]},
				{(float)TessellationTexCoords[TexCoordIndicies[1]] * Context.UVScale[0], (float)TessellationTexCoords[TexCoordIndicies[1] + 1] * Context.UVScale[1]},
				{(float)TessellationTexCoords[TexCoordIndicies[2]] * Context.UVScale[0], (float)TessellationTexCoords[TexCoordIndicies[2] + 1] * Context.UVScale[1]},
			};

			MeshInterface.AddTriangle(Context.GroupID, Context.MaterialID, VertexIndices, {Normals, 3 }, {TexCoords, 3});
		}

	private:
		MeshUtilities::FMeshWrapperAbstract& MeshInterface;
		const A3DTess3D* TessellationBase = nullptr;
		const A3DTopoBrepData* BRepData = nullptr;

		int32 LastVertexIndex = 0;
		A3DUns32* TriangulatedIndexes = nullptr;
		double* TessellationNormals = nullptr;
		double* TessellationTexCoords = nullptr;				/*!< Array of \ref A3DDouble, as texture coordinates. */
	};

	bool AddRepresentation(A3DRiRepresentationItem* RepresentationItem, MeshUtilities::FMeshWrapperAbstract& MeshInterface)
	{
		FRepresentationToMeshHelper Helper(RepresentationItem, MeshInterface);

		return Helper.IsValid() ? Helper.Convert() : false;
	}

	bool FRepresentationToMeshHelper::CollectBRepFaces(TArray<A3DTopoFace*>& BRepFaces, int32& TriangleCount)
	{
		BRepFaces.Empty();
		TriangleCount = 0;

		if (BRepData == nullptr)
		{
			return false;
		}

		// #cad_import: Check what this is all about
		//TechSoft::TUniqueObject<A3DTopoBodyData> TopoBodyData(BRepData);
		//if (TopoBodyData.IsValid())
		//{
		//	if (TopoBodyData->m_pContext)
		//	{
		//		TechSoft::TUniqueObject<A3DTopoContextData> TopoContextData(TopoBodyData->m_pContext);
		//		if (TopoContextData.IsValid())
		//		{
		//			if (TopoContextData->m_bHaveScale)
		//			{
		//				TextureUnit *= TopoContextData->m_dScale;
		//			}
		//		}
		//	}
		//}

		TechSoft::TUniqueObject<A3DTopoBrepDataData> TopoBrepData(BRepData);
		if (!TopoBrepData.IsValid())
		{
			return false;
		}

		for (A3DUns32 Index = 0; Index < TopoBrepData->m_uiConnexSize; ++Index)
		{
			TechSoft::TUniqueObject<A3DTopoConnexData> TopoConnexData(TopoBrepData->m_ppConnexes[Index]);
			if (TopoConnexData.IsValid())
			{
				for (A3DUns32 Sndex = 0; Sndex < TopoConnexData->m_uiShellSize; ++Sndex)
				{
					TechSoft::TUniqueObject<A3DTopoShellData> ShellData(TopoConnexData->m_ppShells[Sndex]);
					if (ShellData.IsValid())
					{
						for (A3DUns32 Fndex = 0; Fndex < ShellData->m_uiFaceSize; ++Fndex)
						{
							BRepFaces.Add(ShellData->m_ppFaces[Fndex]);
						}
					}
				}
			}
		}

		if (BRepFaces.IsEmpty())
		{
			return false;
		}

		TechSoft::TUniqueObject<A3DTess3DData> TessellationData(TessellationBase);

		if (!TessellationData.IsValid() || TessellationData->m_uiFaceTessSize == 0)
		{
			return false;
		}

		if (TessellationData->m_uiFaceTessSize != BRepFaces.Num())
		{
			BRepFaces.Empty();
			return false;
		}

		for (A3DUns32 Index = 0; Index < TessellationData->m_uiFaceTessSize; ++Index)
		{
			TriangleCount += GetTriangleCount(TessellationData->m_psFaceTessData[Index]);
		}

		return TriangleCount > 0;
	}

	int32 FRepresentationToMeshHelper::GetTriangleCount(const A3DTessFaceData& FaceTessData)
	{
		constexpr int32 TessellationFaceDataWithTriangle   = 0x2222;
		constexpr int32 TessellationFaceDataWithFan        = 0x4444;
		constexpr int32 TessellationFaceDataWithStripe     = 0x8888;
		constexpr int32 TessellationFaceDataWithOneNormal  = 0xE0E0;

		uint32 UsedEntitiesFlags = FaceTessData.m_usUsedEntitiesFlags;

		int32 TriangleCount = 0;
		uint32 FaceSetIndex = 0;
		
		if (UsedEntitiesFlags & TessellationFaceDataWithTriangle)
		{
			TriangleCount += FaceTessData.m_puiSizesTriangulated[FaceSetIndex];
			FaceSetIndex++;
		}

		if (FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex)
		{
			if (UsedEntitiesFlags & TessellationFaceDataWithFan)
			{
				uint32 LastFanIndex = 1 + FaceSetIndex + FaceTessData.m_puiSizesTriangulated[FaceSetIndex];
				FaceSetIndex++;
				for (; FaceSetIndex < LastFanIndex; FaceSetIndex++)
				{
					int32 FanSize = (int32)(FaceTessData.m_puiSizesTriangulated[FaceSetIndex] & kA3DTessFaceDataNormalMask);
					TriangleCount += (FanSize - 2);
				}
			}
		}

		if (FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex)
		{
			FaceSetIndex++;
			for (; FaceSetIndex < FaceTessData.m_uiSizesTriangulatedSize; FaceSetIndex++)
			{
				int32 StripeSize = (int32)(FaceTessData.m_puiSizesTriangulated[FaceSetIndex] & kA3DTessFaceDataNormalMask);
				TriangleCount += (StripeSize - 2);
			}
		}

		return TriangleCount;
	}

	void FRepresentationToMeshHelper::AddFaceTriangle(const FTriangleContext& Context, const uint32 TriCount, uint32& StartIndexInOut)
	{
		FArray3i VertexIndices;
		FArray3i NormalIndices;
		FArray3i TexCoordIndices(0, 0, 0); // #cadkernel_check Why no texture coordinates?

		// Get Triangles
		for (uint32 FArray3i = 0; FArray3i < TriCount; FArray3i++)
		{
			NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
			VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;
			NormalIndices[1] = TriangulatedIndexes[StartIndexInOut++];
			VertexIndices[1] = TriangulatedIndexes[StartIndexInOut++] / 3;
			NormalIndices[2] = TriangulatedIndexes[StartIndexInOut++];
			VertexIndices[2] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);
		}
	}

	void FRepresentationToMeshHelper::AddFaceTriangleWithUniqueNormal(const FTriangleContext& Context, const uint32 TriCount, uint32& StartIndexInOut)
	{
		FArray3i VertexIndices;
		FArray3i NormalIndices;
		FArray3i TexCoordIndices(0, 0, 0);

		// Get Triangles
		for (uint32 FArray3i = 0; FArray3i < TriCount; FArray3i++)
		{
			NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
			NormalIndices[1] = NormalIndices[0];
			NormalIndices[2] = NormalIndices[0];

			VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;
			VertexIndices[1] = TriangulatedIndexes[StartIndexInOut++] / 3;
			VertexIndices[2] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);
		}
	}

	void FRepresentationToMeshHelper::AddFaceTriangleWithUniqueNormalAndTexture(const FTriangleContext& Context, const uint32 TriCount, const uint32 TexOffset, uint32& StartIndexInOut)
	{
		FArray3i VertexIndices;
		FArray3i NormalIndices;
		FArray3i TexCoordIndices;

		// Get Triangles
		for (uint32 FArray3i = 0; FArray3i < TriCount; FArray3i++)
		{
			NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
			NormalIndices[1] = NormalIndices[0];
			NormalIndices[2] = NormalIndices[0];

			TexCoordIndices[0] = TriangulatedIndexes[StartIndexInOut];
			StartIndexInOut += TexOffset;
			VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;

			TexCoordIndices[1] = TriangulatedIndexes[StartIndexInOut];
			StartIndexInOut += TexOffset;
			VertexIndices[1] = TriangulatedIndexes[StartIndexInOut++] / 3;

			TexCoordIndices[2] = TriangulatedIndexes[StartIndexInOut];
			StartIndexInOut += TexOffset;
			VertexIndices[2] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);
		}
	}

	void FRepresentationToMeshHelper::AddFaceTriangleWithTexture(const FTriangleContext& Context, const uint32 TriCount, const uint32 TexOffset, uint32& StartIndexInOut)
	{
		FArray3i VertexIndices;
		FArray3i NormalIndices;
		FArray3i TexCoordIndices;

		// Get Triangles
		for (uint32 FArray3i = 0; FArray3i < TriCount; FArray3i++)
		{
			NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
			TexCoordIndices[0] = TriangulatedIndexes[StartIndexInOut];
			StartIndexInOut += TexOffset;
			VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;

			NormalIndices[1] = TriangulatedIndexes[StartIndexInOut++];
			TexCoordIndices[1] = TriangulatedIndexes[StartIndexInOut];
			StartIndexInOut += TexOffset;
			VertexIndices[1] = TriangulatedIndexes[StartIndexInOut++] / 3;

			NormalIndices[2] = TriangulatedIndexes[StartIndexInOut++];
			TexCoordIndices[2] = TriangulatedIndexes[StartIndexInOut];
			StartIndexInOut += TexOffset;
			VertexIndices[2] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);
		}
	}

	void FRepresentationToMeshHelper::AddFaceTriangleFan(const FTriangleContext& Context, const uint32 TriCount, uint32& StartIndexInOut)
	{
		FArray3i VertexIndices;
		FArray3i NormalIndices;
		FArray3i TexCoordIndices(0, 0, 0);

		NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
		VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;
		NormalIndices[1] = TriangulatedIndexes[StartIndexInOut++];
		VertexIndices[1] = TriangulatedIndexes[StartIndexInOut++] / 3;

		for (unsigned long FArray3i = 2; FArray3i < TriCount; FArray3i++)
		{
			NormalIndices[2] = TriangulatedIndexes[StartIndexInOut++];
			VertexIndices[2] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);

			NormalIndices[1] = NormalIndices[2];
			VertexIndices[1] = VertexIndices[2];
		}
	}
	void FRepresentationToMeshHelper::AddFaceTriangleFanWithUniqueNormal(const FTriangleContext& Context, const uint32 TriCount, uint32& StartIndexInOut)
	{
		FArray3i VertexIndices;
		FArray3i NormalIndices;
		FArray3i TexCoordIndices(0, 0, 0);


		NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
		NormalIndices[1] = NormalIndices[0];
		NormalIndices[2] = NormalIndices[0];

		VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;
		VertexIndices[1] = TriangulatedIndexes[StartIndexInOut++] / 3;

		// Get Triangles
		for (uint32 FArray3i = 2; FArray3i < TriCount; FArray3i++)
		{
			VertexIndices[2] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);

			VertexIndices[1] = VertexIndices[2];
		}
	}

	void FRepresentationToMeshHelper::AddFaceTriangleFanWithUniqueNormalAndTexture(const FTriangleContext& Context, const uint32 TriCount, const uint32 TexOffset, uint32& StartIndexInOut)
	{
		FArray3i VertexIndices;
		FArray3i NormalIndices;
		FArray3i TexCoordIndices;

		NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
		NormalIndices[1] = NormalIndices[0];
		NormalIndices[2] = NormalIndices[0];

		TexCoordIndices[0] = TriangulatedIndexes[StartIndexInOut];
		StartIndexInOut += TexOffset;
		VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;

		TexCoordIndices[1] = TriangulatedIndexes[StartIndexInOut];
		StartIndexInOut += TexOffset;
		VertexIndices[1] = TriangulatedIndexes[StartIndexInOut++] / 3;

		for (uint32 FArray3i = 2; FArray3i < TriCount; FArray3i++)
		{
			TexCoordIndices[2] = TriangulatedIndexes[StartIndexInOut];
			StartIndexInOut += TexOffset;
			VertexIndices[2] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);

			VertexIndices[1] = VertexIndices[2];
			TexCoordIndices[1] = TexCoordIndices[2];
		}
	}

	void FRepresentationToMeshHelper::AddFaceTriangleFanWithTexture(const FTriangleContext& Context, const uint32 TriCount, const uint32 TexOffset, uint32& StartIndexInOut)
	{
		FArray3i VertexIndices;
		FArray3i NormalIndices;
		FArray3i TexCoordIndices;

		NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
		TexCoordIndices[0] = TriangulatedIndexes[StartIndexInOut];
		StartIndexInOut += TexOffset;
		VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;

		NormalIndices[1] = TriangulatedIndexes[StartIndexInOut++];
		TexCoordIndices[1] = TriangulatedIndexes[StartIndexInOut];
		StartIndexInOut += TexOffset;
		VertexIndices[1] = TriangulatedIndexes[StartIndexInOut++] / 3;

		for (uint32 FArray3i = 2; FArray3i < TriCount; FArray3i++)
		{
			NormalIndices[2] = TriangulatedIndexes[StartIndexInOut++];
			TexCoordIndices[2] = TriangulatedIndexes[StartIndexInOut];
			StartIndexInOut += TexOffset;
			VertexIndices[2] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);

			NormalIndices[1] = NormalIndices[2];
			TexCoordIndices[1] = TexCoordIndices[2];
			VertexIndices[1] = VertexIndices[2];
		}
	}

	void FRepresentationToMeshHelper::AddFaceTriangleStripe(const FTriangleContext& Context, const uint32 TriCount, uint32& StartIndexInOut)
	{
		FArray3i VertexIndices;
		FArray3i NormalIndices;
		FArray3i TexCoordIndices;

		NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
		VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;
		NormalIndices[1] = TriangulatedIndexes[StartIndexInOut++];
		VertexIndices[1] = TriangulatedIndexes[StartIndexInOut++] / 3;

		for (unsigned long FArray3i = 2; FArray3i < TriCount; FArray3i++)
		{
			NormalIndices[2] = TriangulatedIndexes[StartIndexInOut++];
			VertexIndices[2] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);

			FArray3i++;
			if (FArray3i == TriCount)
			{
				break;
			}

			Swap(VertexIndices[1], VertexIndices[2]);
			Swap(NormalIndices[1], NormalIndices[2]);

			NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
			VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);

			Swap(VertexIndices[0], VertexIndices[1]);
			Swap(NormalIndices[0], NormalIndices[1]);
		}
	}

	void FRepresentationToMeshHelper::AddFaceTriangleStripeWithTexture(const FTriangleContext& Context, const uint32 TriCount, const uint32 TexOffset, uint32& StartIndexInOut)
	{
		FArray3i VertexIndices;
		FArray3i NormalIndices;
		FArray3i TexCoordIndices;

		NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
		TexCoordIndices[0] = TriangulatedIndexes[StartIndexInOut];
		StartIndexInOut += TexOffset;
		VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;
		NormalIndices[1] = TriangulatedIndexes[StartIndexInOut++];
		TexCoordIndices[1] = TriangulatedIndexes[StartIndexInOut];
		StartIndexInOut += TexOffset;
		VertexIndices[1] = TriangulatedIndexes[StartIndexInOut++] / 3;

		for (unsigned long FArray3i = 2; FArray3i < TriCount; FArray3i++)
		{
			NormalIndices[2] = TriangulatedIndexes[StartIndexInOut++];
			TexCoordIndices[2] = TriangulatedIndexes[StartIndexInOut];
			StartIndexInOut += TexOffset;
			VertexIndices[2] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);

			FArray3i++;
			if (FArray3i == TriCount)
			{
				break;
			}

			Swap(VertexIndices[1], VertexIndices[2]);
			Swap(NormalIndices[1], NormalIndices[2]);
			Swap(TexCoordIndices[1], TexCoordIndices[2]);

			NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
			VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);

			Swap(VertexIndices[0], VertexIndices[1]);
			Swap(NormalIndices[0], NormalIndices[1]);
			Swap(TexCoordIndices[0], TexCoordIndices[1]);
		}
	}

	void FRepresentationToMeshHelper::AddFaceTriangleStripeWithUniqueNormal(const FTriangleContext& Context, const uint32 TriCount, uint32& StartIndexInOut)
	{
		FArray3i VertexIndices;
		FArray3i NormalIndices;
		FArray3i TexCoordIndices;

		NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
		NormalIndices[1] = NormalIndices[0];
		NormalIndices[2] = NormalIndices[0];

		VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;
		VertexIndices[1] = TriangulatedIndexes[StartIndexInOut++] / 3;

		for (unsigned long FArray3i = 2; FArray3i < TriCount; FArray3i++)
		{
			VertexIndices[2] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);

			FArray3i++;
			if (FArray3i == TriCount)
			{
				break;
			}

			Swap(VertexIndices[1], VertexIndices[2]);

			VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);

			Swap(VertexIndices[0], VertexIndices[1]);
		}
	}

	void FRepresentationToMeshHelper::AddFaceTriangleStripeWithUniqueNormalAndTexture(const FTriangleContext& Context, const uint32 TriCount, const uint32 TexOffset, uint32& StartIndexInOut)
	{
		FArray3i VertexIndices;
		FArray3i NormalIndices;
		FArray3i TexCoordIndices;

		NormalIndices[0] = TriangulatedIndexes[StartIndexInOut++];
		NormalIndices[1] = NormalIndices[0];
		NormalIndices[2] = NormalIndices[0];

		TexCoordIndices[0] = TriangulatedIndexes[StartIndexInOut];
		StartIndexInOut += TexOffset;
		VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;

		TexCoordIndices[1] = TriangulatedIndexes[StartIndexInOut];
		StartIndexInOut += TexOffset;
		VertexIndices[1] = TriangulatedIndexes[StartIndexInOut++] / 3;

		for (unsigned long FArray3i = 2; FArray3i < TriCount; FArray3i++)
		{
			TexCoordIndices[2] = TriangulatedIndexes[StartIndexInOut];
			StartIndexInOut += TexOffset;
			VertexIndices[2] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);

			FArray3i++;
			if (FArray3i == TriCount)
			{
				break;
			}

			Swap(VertexIndices[1], VertexIndices[2]);
			Swap(TexCoordIndices[1], TexCoordIndices[2]);

			TexCoordIndices[0] = TriangulatedIndexes[StartIndexInOut];
			StartIndexInOut += TexOffset;
			VertexIndices[0] = TriangulatedIndexes[StartIndexInOut++] / 3;

			AddTriangle(Context, VertexIndices, NormalIndices, TexCoordIndices);

			Swap(VertexIndices[0], VertexIndices[1]);
			Swap(TexCoordIndices[0], TexCoordIndices[1]);
		}
	}

	void FRepresentationToMeshHelper::GetUVScale(const A3DTopoFace* TopoFace, FVector2f& UVScale)
	{
		// #cad_import: Something to solve based on how this is handle in legacy
		static FVector2f OneVector(1.f, 1.f);
		UVScale = OneVector;
	}


	bool FRepresentationToMeshHelper::ParseTriangles(const TArray<A3DTopoFace*>& BRepFaces)
	{
		TechSoft::TUniqueObject<A3DTess3DData> TessellationData(TessellationBase);

		TessellationNormals = TessellationData->m_pdNormals;
		TessellationTexCoords = TessellationData->m_pdTextureCoords;
		TriangulatedIndexes = TessellationData->m_puiTriangulatedIndexes;

		FTriangleContext Context;

		for (A3DUns32 Index = 0; Index < TessellationData->m_uiFaceTessSize; ++Index)
		{
			const A3DTessFaceData& FaceTessData = TessellationData->m_psFaceTessData[Index];

			if (FaceTessData.m_uiSizesTriangulatedSize == 0)
			{
				continue;
			}

			uint32 FaceSetIndex = 0;
			bool bMustProcess = true;

			Context.GroupID = Index;
			Context.MaterialID = 0;
			if (FaceTessData.m_uiStyleIndexesSize != 0)
			{
				// Store the StyleIndex on the MaterialName. It will be processed after tessellation
				Context.MaterialID = FaceTessData.m_puiStyleIndexes[0];
			}

			GetUVScale(BRepFaces[Index], Context.UVScale);

			uint32 UsedEntitiesFlags = FaceTessData.m_usUsedEntitiesFlags;

			uint32 LastTrianguleIndex = FaceTessData.m_uiStartTriangulated;
			LastVertexIndex = 0;

			if (bMustProcess && UsedEntitiesFlags & kA3DTessFaceDataTriangle)
			{
				AddFaceTriangle(Context, FaceTessData.m_puiSizesTriangulated[FaceSetIndex++], LastTrianguleIndex);
				bMustProcess = FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex;
			}

			if (bMustProcess && UsedEntitiesFlags & kA3DTessFaceDataTriangleOneNormal)
			{
				AddFaceTriangleWithUniqueNormal(Context, FaceTessData.m_puiSizesTriangulated[FaceSetIndex++], LastTrianguleIndex);
				bMustProcess = FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex;
			}

			if (bMustProcess && UsedEntitiesFlags & kA3DTessFaceDataTriangleTextured)
			{
				AddFaceTriangleWithTexture(Context, FaceTessData.m_puiSizesTriangulated[FaceSetIndex++], FaceTessData.m_uiTextureCoordIndexesSize, LastTrianguleIndex);
				bMustProcess = FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex;
			}

			if (bMustProcess && UsedEntitiesFlags & kA3DTessFaceDataTriangleOneNormalTextured)
			{
				AddFaceTriangleWithUniqueNormalAndTexture(Context, FaceTessData.m_puiSizesTriangulated[FaceSetIndex++], FaceTessData.m_uiTextureCoordIndexesSize, LastTrianguleIndex);
				bMustProcess = FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex;
			}

			if (bMustProcess && UsedEntitiesFlags & kA3DTessFaceDataTriangleFan)
			{
				uint32 FanCount = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++];
				for (uint32 FanIndex = 0; FanIndex < FanCount; ++FanIndex)
				{
					uint32 VertexCount = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++];
					AddFaceTriangleFan(Context, VertexCount, LastTrianguleIndex);
				}
				bMustProcess = FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex;
			}

			if (bMustProcess && UsedEntitiesFlags & kA3DTessFaceDataTriangleFanOneNormal)
			{
				uint32 FanCount = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++] & kA3DTessFaceDataNormalMask;
				for (uint32 FanIndex = 0; FanIndex < FanCount; ++FanIndex)
				{
					ensure((FaceTessData.m_puiSizesTriangulated[FaceSetIndex] & kA3DTessFaceDataNormalSingle) != 0);

					uint32 VertexCount = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++] & kA3DTessFaceDataNormalMask;
					AddFaceTriangleFanWithUniqueNormal(Context, VertexCount, LastTrianguleIndex);
				}
				bMustProcess = FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex;
			}

			if (bMustProcess && UsedEntitiesFlags & kA3DTessFaceDataTriangleFanTextured)
			{
				uint32 FanCount = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++];
				for (uint32 FanIndex = 0; FanIndex < FanCount; ++FanIndex)
				{
					uint32 VertexCount = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++];
					AddFaceTriangleFanWithTexture(Context, VertexCount, FaceTessData.m_uiTextureCoordIndexesSize, LastTrianguleIndex);
				}
				bMustProcess = FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex;
			}

			if (bMustProcess && UsedEntitiesFlags & kA3DTessFaceDataTriangleFanOneNormalTextured)
			{
				uint32 FanCount = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++] & kA3DTessFaceDataNormalMask;
				for (uint32 FanIndex = 0; FanIndex < FanCount; ++FanIndex)
				{
					ensure((FaceTessData.m_puiSizesTriangulated[FaceSetIndex] & kA3DTessFaceDataNormalSingle) != 0);

					uint32 VertexCount = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++] & kA3DTessFaceDataNormalMask;
					AddFaceTriangleFanWithUniqueNormalAndTexture(Context, VertexCount, FaceTessData.m_uiTextureCoordIndexesSize, LastTrianguleIndex);
				}
				bMustProcess = FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex;
			}

			if (bMustProcess && UsedEntitiesFlags & kA3DTessFaceDataTriangleStripe)
			{
				A3DUns32 StripeSize = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++];
				for (A3DUns32 StripeIndex = 0; StripeIndex < StripeSize; ++StripeIndex)
				{
					A3DUns32 PointCount = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++];
					AddFaceTriangleStripe(Context, PointCount, LastTrianguleIndex);
				}
				bMustProcess = FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex;
			}

			if (bMustProcess && UsedEntitiesFlags & kA3DTessFaceDataTriangleStripeOneNormal)
			{
				A3DUns32 StripeSize = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++] & kA3DTessFaceDataNormalMask;
				for (A3DUns32 StripeIndex = 0; StripeIndex < StripeSize; ++StripeIndex)
				{
					bool bIsOneNormal = (FaceTessData.m_puiSizesTriangulated[FaceSetIndex] & kA3DTessFaceDataNormalSingle) != 0;
					A3DUns32 PointCount = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++] & kA3DTessFaceDataNormalMask;

					// Is there only one normal for the entire stripe?
					if (bIsOneNormal == false)
					{
						AddFaceTriangleStripe(Context, PointCount, LastTrianguleIndex);
						continue;
					}

					AddFaceTriangleStripeWithUniqueNormal(Context, PointCount, LastTrianguleIndex);
				}
				bMustProcess = FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex;
			}

			if (bMustProcess && UsedEntitiesFlags & kA3DTessFaceDataTriangleStripeTextured)
			{
				A3DUns32 StripeSize = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++];
				for (A3DUns32 StripeIndex = 0; StripeIndex < StripeSize; ++StripeIndex)
				{
					A3DUns32 PointCount = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++];
					AddFaceTriangleStripeWithTexture(Context, PointCount, FaceTessData.m_uiTextureCoordIndexesSize, LastTrianguleIndex);
				}
				bMustProcess = FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex;
			}

			if (bMustProcess && UsedEntitiesFlags & kA3DTessFaceDataTriangleStripeOneNormalTextured)
			{
				A3DUns32 StripeSize = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++] & kA3DTessFaceDataNormalMask;
				for (A3DUns32 StripeIndex = 0; StripeIndex < StripeSize; ++StripeIndex)
				{
					A3DUns32 PointCount = FaceTessData.m_puiSizesTriangulated[FaceSetIndex++] & kA3DTessFaceDataNormalMask;
					AddFaceTriangleStripeWithUniqueNormalAndTexture(Context, PointCount, FaceTessData.m_uiTextureCoordIndexesSize, LastTrianguleIndex);
				}
				bMustProcess = FaceTessData.m_uiSizesTriangulatedSize > FaceSetIndex;
			}

			ensure(!bMustProcess);
		}

		return true;
	}

	bool FRepresentationToMeshHelper::Convert()
	{
		using namespace UE::CADKernel;

		TechSoft::TUniqueObject<A3DTessBaseData> TessellationBaseData(TessellationBase);

		if (!TessellationBaseData.IsValid() || TessellationBaseData->m_uiCoordSize == 0)
		{
			return false;
		}

		TArray<FVector> Vertices;
		const int32 VertexCount = TessellationBaseData->m_uiCoordSize / 3;
		
		Vertices.Reserve(VertexCount);

		//const double ScaleFactor = BodyUnit * FImportParameters::GUnitScale;
		const double ScaleFactor = 1.;
		double* Coordinates = TessellationBaseData->m_pdCoords;

		for (int32 Index = 0; Index < VertexCount; ++Index, Coordinates += 3)
		{
			Vertices.Emplace(Coordinates[0], Coordinates[1], Coordinates[2]);
		}

		if (!MeshInterface.AddNewVertices(MoveTemp(Vertices)))
		{
			return false;
		}

		int32 TriangleCount;
		TArray<A3DTopoFace*> BRepFaces;
		if (!CollectBRepFaces(BRepFaces, TriangleCount))
		{
			return false;
		}

		MeshInterface.ReserveNewTriangles(TriangleCount);

		return false;
	}
}
#endif
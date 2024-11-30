// Copyright Epic Games, Inc. All Rights Reserved.

#include "TechSoftUtilities.h"
#include "CADKernelEngine.h"

#ifdef WITH_HOOPS

#include "TechSoftUniqueObjectImpl.h"

#include "MeshUtilities.h"

namespace UE::CADKernel
{
	bool FTechSoftUtilities::Save(A3DRiRepresentationItem* Representation, const FString& FilePath)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return false;
		}

		return false;
	}

	bool FTechSoftUtilities::Tessellate(A3DRiRepresentationItem* Representation, const FTessellationContext& Context, FMeshDescription& Mesh)
	{
		using namespace UE::CADKernel::MeshUtilities;

		if (!FTechSoftLibrary::IsInitialized())
		{
			return false;
		}

		TSharedPtr<FMeshWrapperAbstract> MeshInterface = FMeshWrapperAbstract::MakeWrapper(Context, Mesh);
		return TechSoftUtilities::Tessellate(Representation, Context, *MeshInterface);
	}

	bool FTechSoftUtilities::Tessellate(A3DRiRepresentationItem* Representation, const FTessellationContext& Context, UE::Geometry::FDynamicMesh3& Mesh)
	{
		using namespace UE::CADKernel::MeshUtilities;

		if (!FTechSoftLibrary::IsInitialized())
		{
			return false;
		}

		TSharedPtr<FMeshWrapperAbstract> MeshInterface = FMeshWrapperAbstract::MakeWrapper(Context, Mesh);
		return TechSoftUtilities::Tessellate(Representation, Context, *MeshInterface);
	}

	A3DRiRepresentationItem* FTechSoftUtilities::CreateRIBRep(A3DTopoShell* TopoShellPtr)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return nullptr;
		}

		return nullptr;
	}

	A3DTopoEdge* FTechSoftUtilities::CreateTopoEdge()
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return nullptr;
		}

		return nullptr;
	}

	A3DTopoFace* FTechSoftUtilities::CreateTopoFaceWithNaturalLoop(A3DSurfBase* CarrierSurface)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return nullptr;
		}

		return nullptr;
	}

	A3DCrvNurbs* FTechSoftUtilities::CreateTrimNurbsCurve(A3DCrvNurbs* CurveNurbsPtr, double UMin, double UMax, bool bIs2D)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return nullptr;
		}

		return nullptr;
	}

	A3DTopoShell* FTechSoftUtilities::CreateTopoShell(const A3DTopoShellData& TopoShellData)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return nullptr;
		}

		return nullptr;
	}

	A3DSurfNurbs* FTechSoftUtilities::CreateSurfaceNurbs(const A3DSurfNurbsData& SurfaceNurbsData)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return nullptr;
		}

		return nullptr;
	}

	A3DStatus FTechSoftUtilities::SetEntityGraphicsColor(A3DEntity* InEntity, FColor Color)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return A3DStatus::A3D_NOT_AVAILABLE;
		}

		return A3DStatus::A3D_NOT_IMPLEMENTED;
	}

	A3DTopoFace* FTechSoftUtilities::CreateTopoFace(const A3DTopoFaceData& TopoFaceData)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return nullptr;
		}

		return nullptr;
	}

	A3DTopoLoop* FTechSoftUtilities::CreateTopoLoop(const A3DTopoLoopData& TopoLoopData)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return nullptr;
		}

		return nullptr;
	}

	A3DTopoEdge* FTechSoftUtilities::CreateTopoEdge(const A3DTopoEdgeData& TopoEdgeData)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return nullptr;
		}

		return nullptr;
	}

	A3DTopoCoEdge* FTechSoftUtilities::CreateTopoCoEdge(const A3DTopoCoEdgeData& TopoCoEdgeData)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return nullptr;
		}

		return nullptr;
	}

	A3DCrvNurbs* FTechSoftUtilities::CreateCurveNurbs(const A3DCrvNurbsData& CurveNurbsData)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return nullptr;
		}

		return nullptr;
	}

	A3DStatus FTechSoftUtilities::LinkCoEdges(A3DTopoCoEdge* CoEdgePtr, A3DTopoCoEdge* NeighbourCoEdgePtr)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return A3DStatus::A3D_NOT_AVAILABLE;
		}

		return A3DStatus::A3D_NOT_IMPLEMENTED;
	}

	bool TechSoftUtilities::Tessellate(A3DRiRepresentationItem* Representation, const FTessellationContext& Context, MeshUtilities::FMeshWrapperAbstract& MeshInterface)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return false;
		}

		using namespace UE::CADKernel;

		// #cad_import: Create set of helpers IsA[Whatever] in FTechSoftLibrary
		// Here it would FTechSoftLibrary::IsATriangulatedMesh
		A3DEEntityType Type;
		A3DEntityGetType(Representation, &Type);
		if (Type == kA3DTypeRiPolyBrepModel)
		{
			return AddRepresentation(Representation, MeshInterface);
		}

		TechSoft::TUniqueObject<A3DRiRepresentationItemData> RepresentationData(Representation);

		if (!RepresentationData.IsValid())
		{
			return false;
}

		TArray<A3DRiBrepModel*> NewBReps;
		const FCADKernelTessellationSettings& TessellationSettings = Context.TessellationSettings;

		if (TessellationSettings.StitchingTechnique == ECADKernelStitchingTechnique::StitchingHeal)
		{
			// cad_import: Review unit conversion - mm or cm to model unit
			const double SewingTolerance = TessellationSettings.GetStitchingTolerance() / TessellationSettings.UnitMultiplier;
			if (!SewBReps({ Representation }, SewingTolerance, NewBReps))
			{
				// Log message
			}
		}

		if (!NewBReps.IsEmpty())
		{
			for (A3DRiBrepModel* BrepModel : NewBReps)
			{
				// It is ok to use BrepModel as a A3DRiRepresentationItem.
				// TechSoft is feeling the required structure according to the data structure asked for
				if (TessellateRepresentation(BrepModel, TessellationSettings))
				{
					AddRepresentation(BrepModel, MeshInterface);
				}
			}
		}
		else
		{
			if (TessellateRepresentation(Representation, TessellationSettings))
			{
				AddRepresentation(Representation, MeshInterface);
			}
		}

		return true;
	}

	bool TechSoftUtilities::TessellateRepresentation(A3DRiRepresentationItem* Representation, const FCADKernelTessellationSettings& Settings)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return false;
		}

		// TUniqueTechSoftObj does not work in this case
		TechSoft::TUniqueObject<A3DRWParamsTessellationData> TessellationParameters;

		TessellationParameters->m_eTessellationLevelOfDetail = kA3DTessLODUserDefined; // Enum to specify predefined values for some following members.
		TessellationParameters->m_bUseHeightInsteadOfRatio = A3D_TRUE;
		TessellationParameters->m_dMaxChordHeight = Settings.GetChordTolerance(); // This is centimeters
		if (!FMath::IsNearlyZero(Settings.UnitMultiplier))
		{
			// Convert back to unit of imported data
			TessellationParameters->m_dMaxChordHeight /= Settings.UnitMultiplier;
		}

		TessellationParameters->m_dAngleToleranceDeg = Settings.NormalTolerance;
		TessellationParameters->m_dMaximalTriangleEdgeLength = 0; //Settings.MaxEdgeLength;

		TessellationParameters->m_bAccurateTessellation = A3D_FALSE;  // A3D_FALSE' indicates the tessellation is set for visualization
		TessellationParameters->m_bAccurateTessellationWithGrid = A3D_FALSE; // Enable accurate tessellation with faces inner points on a grid.
		TessellationParameters->m_dAccurateTessellationWithGridMaximumStitchLength = 0; 	// Maximal grid stitch length. Disabled if value is 0. Be careful, a too small value can generate a huge tessellation.

		TessellationParameters->m_bKeepUVPoints = A3D_TRUE; // Keep parametric points as texture points.

		// Get the tessellation
		A3DStatus Status = A3DRiRepresentationItemComputeTessellation(Representation, TessellationParameters.GetPtr());
		TechSoft::TUniqueObject<A3DRiRepresentationItemData> RepresentationItemData(Representation);
		if (!RepresentationItemData.IsValid())
		{
			return false;
		}

		A3DEEntityType Type;
		A3DEntityGetType(RepresentationItemData->m_pTessBase, &Type);

		return Type == kA3DTypeTess3D ? true : false;
	}

	bool TechSoftUtilities::SewBReps(const TArray<A3DRiBrepModel*>& BRepsIn, double Tolerance, TArray<A3DRiBrepModel*>& BRepsOut)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return false;
		}

		TechSoft::TUniqueObject<A3DSewOptionsData> SewData;
		SewData->m_bComputePreferredOpenShellOrientation = false;

		A3DUns32 NewBRepCount = 0;
		A3DRiBrepModel** NewBReps = nullptr;
		A3DRiBrepModel** BRepsToSew = const_cast<A3DRiBrepModel**>(BRepsIn.GetData());

		A3DStatus Status = A3DSewBrep(&BRepsToSew, BRepsIn.Num(), Tolerance, SewData.GetPtr(), &NewBReps, &NewBRepCount);

		if (Status == A3DStatus::A3D_SUCCESS && NewBRepCount > 0)
		{
			BRepsOut.Append(NewBReps, NewBRepCount);
		}

		return Status == A3DStatus::A3D_SUCCESS ? true : false;
	}
}
#else
namespace UE::CADKernel
{
	bool FTechSoftUtilities::Save(A3DRiRepresentationItem* Representation, const FString& FilePath)
	{
		return false;
	}

	bool FTechSoftUtilities::Tessellate(A3DRiRepresentationItem* Representation, const FTessellationContext& Settings, FMeshDescription& Mesh)
	{
		return false;
	}

	bool FTechSoftUtilities::Tessellate(A3DRiRepresentationItem* Representation, const FTessellationContext& Settings, UE::Geometry::FDynamicMesh3& Mesh)
	{
		return false;
	}
}
#endif

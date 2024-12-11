// Copyright Epic Games, Inc. All Rights Reserved.

// Required to define INITIALIZE_A3D_API in order to call A3DSDKLoadLibraryA
#define INITIALIZE_A3D_API

#include "CADKernelEngine.h"
#if PLATFORM_DESKTOP

#include "TechSoftUniqueObjectImpl.h"

#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"

// #cad_import: This is ugly :-(
#define RECTIFY_STRUTC_SIZE(Struct, StructName) \
{ \
	TechSoft::TUniqueObject<StructName> OtherStruct; \
	Struct.m_usStructSize = OtherStruct->m_usStructSize; \
}

namespace UE::CADKernel
{
	bool FTechSoftLibrary::bIsInitialized = false;

#ifdef WITH_HOOPS
	bool FTechSoftLibrary::Initialize()
	{
		if (bIsInitialized)
		{
			return true;
		}

		// #cad_import: Cover case when called in a game
		FString TechSoftDllPath = FPaths::Combine(FPaths::EngineDir(), TEXT("Binaries/ThirdParty/TechSoft"), FPlatformProcess::GetBinariesSubdirectory());
		TechSoftDllPath = FPaths::ConvertRelativePathToFull(TechSoftDllPath);

		if (A3DSDKLoadLibraryA(TCHAR_TO_UTF8(*TechSoftDllPath)))
		{
			A3DStatus Status = A3DLicPutUnifiedLicense(HOOPS_LICENSE);

			A3DInt32 iMajorVersion = 0, iMinorVersion = 0;
			Status = A3DDllGetVersion(&iMajorVersion, &iMinorVersion);
			if (Status == A3D_SUCCESS)
			{
				Status = A3DDllInitialize(A3D_DLL_MAJORVERSION, A3D_DLL_MINORVERSION);
				if (Status == A3D_SUCCESS || Status == A3D_INITIALIZE_ALREADY_CALLED)
				{
					bIsInitialized = true;
					return true;
				}
			}
		}

		return false;
	}

	const TCHAR* FTechSoftLibrary::GetVersion()
	{
		static const FString Version = TEXT("TechSoft ") + FString::FromInt(A3D_DLL_MAJORVERSION) + TEXT(".") + FString::FromInt(A3D_DLL_MINORVERSION) + TEXT(".") + FString::FromInt(A3D_DLL_UPDATEVERSION);
		return bIsInitialized ? *Version : TEXT("TechSoft uninitialized");
	}

	A3DRiRepresentationItem* FTechSoftLibrary::CreateRIBRep(const TArray<A3DTopoShell*>& TopoShells)
	{
		if (!FTechSoftLibrary::Initialize() || TopoShells.IsEmpty())
		{
			return nullptr;
		}

		A3DTopoConnex* TopoConnexPtr = nullptr;
		{
			TechSoft::TUniqueObject<A3DTopoConnexData> TopoConnexData;
			TopoConnexData->m_ppShells = (A3DTopoShell**)TopoShells.GetData();
			TopoConnexData->m_uiShellSize = TopoShells.Num();
			if (A3DTopoConnexCreate(TopoConnexData.GetPtr(), &TopoConnexPtr) != A3DStatus::A3D_SUCCESS)
			{
				return nullptr;
			}
		}

		A3DTopoBrepData* TopoBRepDataPtr = nullptr;
		{
			TechSoft::TUniqueObject<A3DTopoBrepDataData> TopoBRepData;
			TopoBRepData->m_uiConnexSize = 1;
			TopoBRepData->m_ppConnexes = &TopoConnexPtr;
			if (A3DTopoBrepDataCreate(TopoBRepData.GetPtr(), &TopoBRepDataPtr) != A3DStatus::A3D_SUCCESS)
			{
				return nullptr;
			}
		}

		TechSoft::TUniqueObject<A3DRiBrepModelData> RiBRepModelData;
		RiBRepModelData->m_pBrepData = TopoBRepDataPtr;
		RiBRepModelData->m_bSolid = false;
		A3DRiBrepModel* RiBrepModelPtr = nullptr;
		if (A3DRiBrepModelCreate(RiBRepModelData.GetPtr(), &RiBrepModelPtr) != A3DStatus::A3D_SUCCESS)
		{
			return nullptr;
		}

		return RiBrepModelPtr;
	}

	A3DTopoFace* FTechSoftLibrary::CreateTopoFaceWithNaturalLoop(A3DSurfBase* CarrierSurface)
	{
		if (!FTechSoftLibrary::Initialize())
		{
			return nullptr;
		}

		TechSoft::TUniqueObject<A3DTopoFaceData> Face;
		Face->m_pSurface = CarrierSurface;
		Face->m_bHasTrimDomain = false;
		Face->m_ppLoops = nullptr;
		Face->m_uiLoopSize = 0;
		Face->m_uiOuterLoopIndex = 0;
		Face->m_dTolerance = 0.01; //mm

		return CreateTopoFace(*Face);
	}

	A3DCrvNurbs* FTechSoftLibrary::CreateTrimNurbsCurve(A3DCrvNurbs* CurveNurbsPtr, double UMin, double UMax, bool bIs2D)
	{
		if (!FTechSoftLibrary::Initialize() || CurveNurbsPtr == nullptr)
		{
			return nullptr;
		}

		TechSoft::TUniqueObject<A3DCrvTransformData> TransformCurveData;

		TransformCurveData->m_bIs2D = bIs2D;
		TransformCurveData->m_sParam.m_sInterval.m_dMin = UMin;
		TransformCurveData->m_sParam.m_sInterval.m_dMax = UMax;
		TransformCurveData->m_sParam.m_dCoeffA = 1.;
		TransformCurveData->m_sParam.m_dCoeffB = 0.;
		TransformCurveData->m_pBasisCrv = CurveNurbsPtr;
		TransformCurveData->m_pTransfo = nullptr;

		TransformCurveData->m_sTrsf.m_sXVector.m_dX = 1.;
		TransformCurveData->m_sTrsf.m_sYVector.m_dY = 1.;
		TransformCurveData->m_sTrsf.m_sScale.m_dX = 1.;
		TransformCurveData->m_sTrsf.m_sScale.m_dY = 1.;
		TransformCurveData->m_sTrsf.m_sScale.m_dZ = 1.;

		A3DCrvTransform* CurveTransformPtr = nullptr;
		if (A3DCrvTransformCreate(TransformCurveData.GetPtr(), &CurveTransformPtr) != A3DStatus::A3D_SUCCESS)
		{
			return nullptr;
		}

		TechSoft::TUniqueObject<A3DCrvNurbsData> NurbsCurveData;
		if (A3DCrvBaseGetAsNurbs(CurveTransformPtr, 0.01 /*mm*/, /*bUseSameParameterization*/ true, NurbsCurveData.GetPtr()) != A3DStatus::A3D_SUCCESS)
		{
			return nullptr;
		}

		return CreateCurveNurbs(*NurbsCurveData);
	}

	A3DTopoShell* FTechSoftLibrary::CreateTopoShell(A3DTopoShellData& TopoShellData)
	{
		if (!FTechSoftLibrary::Initialize())
		{
			return nullptr;
		}

		RECTIFY_STRUTC_SIZE(TopoShellData, A3DTopoShellData)

		A3DTopoShell* TopoShellPtr = nullptr;
		if (A3DTopoShellCreate(&TopoShellData, &TopoShellPtr) != A3DStatus::A3D_SUCCESS)
		{
			return nullptr;
		}
		return TopoShellPtr;
	}

	A3DSurfNurbs* FTechSoftLibrary::CreateSurfaceNurbs(A3DSurfNurbsData& SurfaceNurbsData)
	{
		if (!FTechSoftLibrary::Initialize())
		{
			return nullptr;
		}

		RECTIFY_STRUTC_SIZE(SurfaceNurbsData, A3DSurfNurbsData)

		A3DSurfNurbs* SurfaceNurbsPtr = nullptr;
		if (A3DSurfNurbsCreate(&SurfaceNurbsData, &SurfaceNurbsPtr) != A3DStatus::A3D_SUCCESS)
		{
			return nullptr;
		}
		return SurfaceNurbsPtr;
	}

	A3DStatus FTechSoftLibrary::SetEntityGraphicsColor(A3DEntity* Entity, FColor Color)
	{
		if (!FTechSoftLibrary::Initialize() || Entity == nullptr)
		{
			return A3DStatus::A3D_NOT_AVAILABLE;
		}

		TechSoft::TUniqueObject<A3DRootBaseWithGraphicsData> BaseWithGraphicsData(Entity);

		//Create a style color
		TechSoft::TUniqueObjectFromIndex<A3DGraphRgbColorData> RgbColor;

		RgbColor->m_dRed = Color.R / 255.;
		RgbColor->m_dGreen = Color.G / 255.;
		RgbColor->m_dBlue = Color.B / 255.;
		
		A3DUns32 ColorIndex = A3D_DEFAULT_COLOR_INDEX;
		if (A3DGlobalInsertGraphRgbColor(RgbColor.GetPtr(), &ColorIndex) != A3DStatus::A3D_SUCCESS)
		{
			ColorIndex = A3D_DEFAULT_COLOR_INDEX;
		}

		A3DUns32 StyleIndex = 0;
		TechSoft::TUniqueObjectFromIndex<A3DGraphStyleData> StyleData;
		StyleData->m_bMaterial = false;
		StyleData->m_bVPicture = false;
		StyleData->m_dWidth = 0.1; // default
		A3DUns8 Alpha = Color.A;
		if (Alpha < 255)
		{
			StyleData->m_bIsTransparencyDefined = true;
			StyleData->m_ucTransparency = 255 - Alpha;
		}
		else
		{
			StyleData->m_bIsTransparencyDefined = false;
			StyleData->m_ucTransparency = 0;
		}

		StyleData->m_bSpecialCulling = false;
		StyleData->m_bBackCulling = false;
		StyleData->m_uiRgbColorIndex = ColorIndex;

		StyleIndex = A3D_DEFAULT_STYLE_INDEX;
		if (A3DGlobalInsertGraphStyle(StyleData.GetPtr(), &StyleIndex) != A3DStatus::A3D_SUCCESS)
		{
			StyleIndex = A3D_DEFAULT_STYLE_INDEX;
		}

		TechSoft::TUniqueObject<A3DGraphicsData> GraphicsData;

		GraphicsData->m_uiStyleIndex = StyleIndex;
		GraphicsData->m_usBehaviour = kA3DGraphicsShow;
		GraphicsData->m_usBehaviour |= kA3DGraphicsSonHeritColor;

		BaseWithGraphicsData->m_pGraphics = nullptr;
		if (A3DGraphicsCreate(GraphicsData.GetPtr(), &BaseWithGraphicsData->m_pGraphics) != A3DStatus::A3D_SUCCESS || BaseWithGraphicsData->m_pGraphics == nullptr)
		{
			return A3DStatus::A3D_ERROR;
		}

		return A3DRootBaseWithGraphicsSet(Entity, BaseWithGraphicsData.GetPtr());
	}

	A3DTopoFace* FTechSoftLibrary::CreateTopoFace(A3DTopoFaceData& TopoFaceData)
	{
		if (!FTechSoftLibrary::Initialize())
		{
			return nullptr;
		}

		RECTIFY_STRUTC_SIZE(TopoFaceData, A3DTopoFaceData)

		A3DTopoFace* TopoFacePtr = nullptr;
		if (A3DTopoFaceCreate(&TopoFaceData, &TopoFacePtr) != A3DStatus::A3D_SUCCESS)
		{
			return nullptr;
		}
		return TopoFacePtr;
	}

	A3DTopoLoop* FTechSoftLibrary::CreateTopoLoop(A3DTopoLoopData& TopoLoopData)
	{
		if (!FTechSoftLibrary::Initialize())
		{
			return nullptr;
		}

		RECTIFY_STRUTC_SIZE(TopoLoopData, A3DTopoLoopData)

		A3DTopoLoop* TopoLoopPtr = nullptr;
		if (A3DTopoLoopCreate(&TopoLoopData, &TopoLoopPtr) != A3DStatus::A3D_SUCCESS)
		{
			return nullptr;
		}
		return TopoLoopPtr;
	}

	A3DTopoEdge* FTechSoftLibrary::CreateTopoEdge()
	{
		if (!FTechSoftLibrary::Initialize())
		{
			return nullptr;
		}

		TechSoft::TUniqueObject<A3DTopoEdgeData> EdgeData;
		return CreateTopoEdge(*EdgeData);
	}

	A3DTopoEdge* FTechSoftLibrary::CreateTopoEdge(A3DTopoEdgeData& TopoEdgeData)
	{
		if (!FTechSoftLibrary::Initialize())
		{
			return nullptr;
		}

		RECTIFY_STRUTC_SIZE(TopoEdgeData, A3DTopoEdgeData)

		A3DTopoEdge* TopoEdgePtr = nullptr;
		if (A3DTopoEdgeCreate(&TopoEdgeData, &TopoEdgePtr) != A3DStatus::A3D_SUCCESS)
		{
			return nullptr;
		}
		return TopoEdgePtr;
	}

	A3DTopoCoEdge* FTechSoftLibrary::CreateTopoCoEdge(A3DTopoCoEdgeData& TopoCoEdgeData)
	{
		if (!FTechSoftLibrary::Initialize())
		{
			return nullptr;
		}

		RECTIFY_STRUTC_SIZE(TopoCoEdgeData, A3DTopoCoEdgeData)

		A3DTopoCoEdge* TopoCoEdgePtr = nullptr;
		if (A3DTopoCoEdgeCreate(&TopoCoEdgeData, &TopoCoEdgePtr) != A3DStatus::A3D_SUCCESS)
		{
			return nullptr;
		}
		return TopoCoEdgePtr;
	}

	A3DCrvNurbs* FTechSoftLibrary::CreateCurveNurbs(A3DCrvNurbsData& CurveNurbsData)
	{
		if (!FTechSoftLibrary::Initialize())
		{
			return nullptr;
		}

		RECTIFY_STRUTC_SIZE(CurveNurbsData, A3DCrvNurbsData)

		A3DCrvNurbs* CurveNurbsPtr = nullptr;
		if (A3DCrvNurbsCreate(&CurveNurbsData, &CurveNurbsPtr) != A3DStatus::A3D_SUCCESS)
		{
			return nullptr;
		}

		return CurveNurbsPtr;
	}

	A3DStatus FTechSoftLibrary::LinkCoEdges(A3DTopoCoEdge* CoEdgePtr, A3DTopoCoEdge* NeighbourCoEdgePtr)
	{
		if (!FTechSoftLibrary::Initialize())
		{
			return A3DStatus::A3D_NOT_AVAILABLE;
		}

		return A3DTopoCoEdgeSetNeighbour(CoEdgePtr, NeighbourCoEdgePtr);
	}
#else
	bool FTechSoftLibrary::Initialize()
	{
		return false;
	}

	const TCHAR* FTechSoftLibrary::GetVersion()
	{
		return TEXT("TechSoft unavailable");
	}
#endif
}
#endif
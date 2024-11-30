// Copyright Epic Games, Inc. All Rights Reserved.

#include "CADKernelEngine.h"

#include "Topo/Body.h"
#include "Topo/Model.h"
#include "Topo/Shell.h"
#include "Topo/TopologicalFace.h"

#include "CADKernelEngineLog.h"

#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY(LogCADKernelEngine);

namespace UE::CADKernel
{
	static bool GUseEngine = false;
	FAutoConsoleVariableRef GCADKernelDebugUseEngine(
		TEXT("CADKernel.Debug.UseEngine"),
		GUseEngine,
		TEXT(""),
		ECVF_Default);

	bool FCADKernelUtilities::Save(TSharedPtr<UE::CADKernel::FModel>& Model, const FString& FilePath)
	{
		return false;
	}

	bool FCADKernelUtilities::Tessellate(TSharedPtr<UE::CADKernel::FModel>& Model, const FTessellationContext& Context, FMeshDescription& Mesh)
	{
		return false;
	}

	bool FCADKernelUtilities::Tessellate(TSharedPtr<UE::CADKernel::FModel>& Model, const FTessellationContext& Context, UE::Geometry::FDynamicMesh3& Mesh)
	{
		return false;
	}

	bool FCADKernelUtilities::Tessellate(const UParametricSurfaceData& SurfaceData, UE::Geometry::FDynamicMesh3& Mesh)
	{
#if 0
		FMeshTranslationContext Context(SurfaceData);

		if (!Context.TessellationSettings.bUseCADKernel)
		{
			return false;
		}

		return Private::TessellateWithCADKernel(SurfaceData.GetRawData(false), Context, Mesh);
#else
		return false;
#endif
	}

	bool FCADKernelUtilities::Tessellate(const UParametricSurfaceData& SurfaceData, const FCADKernelRetessellationSettings& Settings, UE::Geometry::FDynamicMesh3& Mesh)
	{
#if 0
		FMeshTranslationContext Context(SurfaceData);

		if (!Context.TessellationSettings.bUseCADKernel)
		{
			return false;
		}

		return Private::TessellateWithCADKernel(SurfaceData.GetRawData(false), Context, Mesh);
#else
		return false;
#endif
	}

	bool FCADKernelUtilities::Tessellate(const UParametricSurfaceData& SurfaceData, FMeshDescription& Mesh)
	{
#if 0
		FMeshTranslationContext Context(SurfaceData);

		if (!Context.TessellationSettings.bUseCADKernel)
		{
			return false;
		}

		return Private::TessellateWithCADKernel(SurfaceData.GetRawData(false), Context, Mesh);
#else
		return false;
#endif 
	}

	bool FCADKernelUtilities::Tessellate(const UParametricSurfaceData& SurfaceData, const FCADKernelRetessellationSettings& Settings, FMeshDescription& Mesh)
	{
#if 0
		if (!Context.TessellationSettings.bUseCADKernel)
		{
			return false;
		}

		return Private::TessellateWithCADKernel(SurfaceData.GetRawData(false), Context, Mesh);
#else
		return false;
#endif
	}
}
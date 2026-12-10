// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GeometryScript/EditorMeshUVFunctions.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "ParameterizationOps/ParameterizeMeshOp.h"
#include "Polygroups/PolygroupSet.h"
#include "UDynamicMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EditorMeshUVFunctions)

using namespace UE::Geometry;

#define LOCTEXT_NAMESPACE "UGeometryScriptLibrary_EditorMeshUVFunctions"

UDynamicMesh* UGeometryScriptLibrary_EditorMeshUVFunctions::AutoGenerateUVAtlasMeshUVs(
	UDynamicMesh* TargetMesh,
	int UVSetIndex,
	FGeometryScriptUVAtlasOptions Options,
	UGeometryScriptDebug* Debug)
{
	if (TargetMesh == nullptr)
	{
		UE::Geometry::AppendError(Debug, EGeometryScriptErrorType::InvalidInputs, LOCTEXT("AutoGenerateUVAtlasMeshUVs_InvalidInput", "AutoGenerateUVAtlasMeshUVs: TargetMesh is Null"));
		return TargetMesh;
	}

	// FParameterizeMeshOp silently falls back to XAtlas when UVAtlas is not compiled in
	// (it is currently Win64-only), which a function named UVAtlas should not do, so fail
	// up front instead.
	if (FParameterizeMeshOp::IsUVAtlasAvailable() == false)
	{
		UE::Geometry::AppendError(Debug, EGeometryScriptErrorType::OperationFailed, LOCTEXT("AutoGenerateUVAtlasMeshUVs_NotAvailable", "AutoGenerateUVAtlasMeshUVs: UVAtlas is not available on this platform"));
		return TargetMesh;
	}

	bool bHasUVSet = false;
	TargetMesh->EditMesh([UVSetIndex, &Options, Debug, &bHasUVSet](FDynamicMesh3& EditMesh)
	{
		if (EditMesh.HasAttributes() == false
			|| UVSetIndex < 0
			|| UVSetIndex >= EditMesh.Attributes()->NumUVLayers())
		{
			return;
		}
		bHasUVSet = true;

		FParameterizeMeshOp ParameterizeMeshOp;
		ParameterizeMeshOp.Method = EParamOpBackend::UVAtlas;
		ParameterizeMeshOp.InputMesh = MakeShared<FDynamicMesh3, ESPMode::ThreadSafe>(EditMesh);
		ParameterizeMeshOp.UVLayer = UVSetIndex;
		ParameterizeMeshOp.Stretch = FMath::Clamp(Options.Stretch, 0.0f, 1.0f);
		ParameterizeMeshOp.NumCharts = FMath::Max(Options.NumCharts, 0);
		ParameterizeMeshOp.Width = FMath::Clamp(Options.TextureResolution, 2, 4096);
		ParameterizeMeshOp.Height = ParameterizeMeshOp.Width;
		ParameterizeMeshOp.Gutter = FMath::Max(Options.Gutter, 0.0f);
		// The UDIM-per-polygroup layout pass packs with StandardPackGutter, not Gutter
		ParameterizeMeshOp.StandardPackGutter = ParameterizeMeshOp.Gutter;

		if (Options.bRespectInputGroups)
		{
			const FPolygroupLayer InputGroupLayer{ Options.GroupLayer.bDefaultLayer, Options.GroupLayer.ExtendedLayerIndex };
			if (InputGroupLayer.CheckExists(&EditMesh))
			{
				ParameterizeMeshOp.bRespectInputGroups = true;
				ParameterizeMeshOp.InputGroups = MakeShared<FPolygroupSet, ESPMode::ThreadSafe>(ParameterizeMeshOp.InputMesh.Get(), InputGroupLayer);
				ParameterizeMeshOp.bPackToUDIMSByOriginPolygroup = Options.bLayoutUDIMPerPolygroup;
			}
			else
			{
				UE::Geometry::AppendError(Debug, EGeometryScriptErrorType::InvalidInputs, LOCTEXT("AutoGenerateUVAtlasMeshUVs_MissingGroups", "AutoGenerateUVAtlasMeshUVs: Requested PolyGroup Layer does not exist"));
			}
		}

		ParameterizeMeshOp.CalculateResult(nullptr);

		if (ParameterizeMeshOp.GetResultInfo().HasResult())
		{
			for (const FGeometryWarning& Warning : ParameterizeMeshOp.GetResultInfo().Warnings)
			{
				UE::Geometry::AppendWarning(Debug, EGeometryScriptErrorType::OperationFailed, Warning.Message);
			}
			EditMesh = MoveTemp(*ParameterizeMeshOp.ExtractResult());
		}
		else
		{
			UE::Geometry::AppendError(Debug, EGeometryScriptErrorType::OperationFailed, LOCTEXT("AutoGenerateUVAtlasMeshUVs_Failed", "AutoGenerateUVAtlasMeshUVs: UV Generation Failed"));
			for (const FGeometryError& Error : ParameterizeMeshOp.GetResultInfo().Errors)
			{
				UE::Geometry::AppendError(Debug, EGeometryScriptErrorType::OperationFailed, Error.Message);
			}
		}
	}, EDynamicMeshChangeType::AttributeEdit, EDynamicMeshAttributeChangeFlags::UVs, false);

	if (bHasUVSet == false)
	{
		UE::Geometry::AppendError(Debug, EGeometryScriptErrorType::InvalidInputs, LOCTEXT("AutoGenerateUVAtlasMeshUVs_InvalidUVSet", "AutoGenerateUVAtlasMeshUVs: UVSetIndex does not exist on TargetMesh"));
	}

	return TargetMesh;
}

#undef LOCTEXT_NAMESPACE

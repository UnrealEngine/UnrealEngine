// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasGltfExport.h"

#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Exporters/GLTFExporter.h"
#include "HAL/FileManager.h"
#include "MeshDescription.h"
#include "Options/GLTFExportOptions.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::UnrealCanvasBridge
{
namespace
{
	/**
	 * A transient copy of Source whose LOD0 source model is its Nanite hi-res
	 * source, or null when Source has none (LOD0 is then the full mesh). An
	 * import with a separate hi-res source keeps the full mesh there and a
	 * reduced one in LOD0, and the exporter reads LOD source models only. The
	 * copy is built without Nanite, lightmap UVs or a distance field: the
	 * export reads its source model, and the build is only there because the
	 * exporter picks its LOD from the render data.
	 */
	UStaticMesh* MakeHiResCopy(const UStaticMesh& Source)
	{
		const FMeshDescription* HiRes = Source.IsHiResMeshDescriptionValid() ? Source.GetHiResMeshDescription() : nullptr;
		if (!HiRes)
		{
			return nullptr;
		}
		UStaticMesh* Copy = NewObject<UStaticMesh>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UStaticMesh::StaticClass(), Source.GetFName()), RF_Transient);
		Copy->SetStaticMaterials(Source.GetStaticMaterials());
		Copy->SetNumSourceModels(1);
		FMeshBuildSettings& BuildSettings = Copy->GetSourceModel(0).BuildSettings;
		BuildSettings = Source.GetHiResSourceModel().BuildSettings;
		BuildSettings.bGenerateLightmapUVs = false;
		BuildSettings.DistanceFieldResolutionScale = 0.0f;
		Copy->CreateMeshDescription(0, *HiRes);
		Copy->CommitMeshDescription(0);
		Copy->GetNaniteSettings().bEnabled = false;
		Copy->Build(/*bInSilent*/ true);
		return Copy;
	}
}

void RunOnEditorTimer(TFunction<void()> Work, TFunction<void()> OnNoEditor)
{
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
		[Work = MoveTemp(Work), OnNoEditor = MoveTemp(OnNoEditor)](float) mutable -> bool
	{
		if (!GEditor)
		{
			OnNoEditor();
			return false;
		}
		GEditor->GetTimerManager()->SetTimerForNextTick(MoveTemp(Work));
		return false; // one-shot
	}));
}

bool ExportMeshToGlb(UObject* Mesh, const FString& OutPath, FString& OutError, bool bExportVertexColors)
{
	TStrongObjectPtr<UGLTFExportOptions> Options(NewObject<UGLTFExportOptions>());
	Options->bExportVertexSkinWeights = true;
	Options->bExportVertexColors = bExportVertexColors;
	// Render data is welded and complete for ordinary meshes, but a Nanite
	// mesh's render data is its coarse fallback. Export those from the source
	// model, which has every triangle (one vertex per corner, so the file is
	// larger): the hi-res one through a copy when the import kept one.
	const UStaticMesh* StaticMesh = Cast<UStaticMesh>(Mesh);
	Options->bExportSourceModel = StaticMesh && StaticMesh->IsNaniteEnabled();
	const TStrongObjectPtr<UStaticMesh> HiResCopy(StaticMesh && Options->bExportSourceModel ? MakeHiResCopy(*StaticMesh) : nullptr);
	UObject* Exported = HiResCopy ? HiResCopy.Get() : Mesh;

	FGLTFExportMessages Messages;
	const bool bOk = UGLTFExporter::ExportToGLTF(Exported, OutPath, Options.Get(), {}, Messages);
	if (!bOk || !IFileManager::Get().FileExists(*OutPath))
	{
		OutError = Messages.Errors.Num() > 0 ? FString::Join(Messages.Errors, TEXT("; ")) : TEXT("export produced no file");
		return false;
	}
	return true;
}
}

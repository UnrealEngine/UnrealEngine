// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UObject;

namespace UE::UnrealCanvasBridge
{
	/**
	 * Runs Work on the game thread outside FTSTicker::Tick. Anything that runs
	 * the glTF exporter needs this: its material bake pumps the core ticker
	 * (FMaterialBakingProcessor::CreateMaterialProxies), and FTSTicker::Tick is
	 * not re-entrant, so exporting from inside a ticker callback crashes. The
	 * first hop gets onto the game thread from any thread, the second runs Work
	 * from the editor timer manager, which ticks at a different point in the
	 * frame. OnNoEditor runs instead when there is no GEditor.
	 */
	void RunOnEditorTimer(TFunction<void()> Work, TFunction<void()> OnNoEditor);

	/**
	 * Exports a static or skeletal mesh to a .glb with skin weights. A Nanite
	 * static mesh exports its full geometry instead of its fallback mesh: its
	 * hi-res source model when the import kept one, else its LOD0 source
	 * model. Call from RunOnEditorTimer. Vertex colors export only with
	 * bExportVertexColors: an asset's often hold masks rather than color.
	 */
	bool ExportMeshToGlb(UObject* Mesh, const FString& OutPath, FString& OutError, bool bExportVertexColors = false);
}

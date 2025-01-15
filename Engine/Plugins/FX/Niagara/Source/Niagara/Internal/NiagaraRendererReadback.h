// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PrimitiveComponentId.h"
#include "MeshBatch.h"

class UNiagaraComponent;
class FNiagaraSceneProxy;
class FPrimitiveSceneProxy;
class FSceneView;

#ifndef WITH_NIAGARA_RENDERER_READBACK
	// Console variable CVarNiagarVertexFactoryExportEnabledMode is used to control if the permutations are generated for the taget platform
	// You will need to modify both that and this define in order to run on none editor targets
	#define WITH_NIAGARA_RENDERER_READBACK WITH_EDITOR
#endif

#if WITH_NIAGARA_RENDERER_READBACK
struct FNiagaraRendererReadbackParameters
{
	bool bExportPosition		= true;
	bool bExportTangentBasis	= true;
	bool bExportColor			= true;
	uint32 ExportNumTexCoords	= 1;

	bool bApplyWPO				= false;
};

struct FNiagaraRendererReadbackResult
{
	struct FSection
	{
		TWeakObjectPtr<UMaterialInterface>	WeakMaterialInterface;
		uint32								FirstTriangle = 0;
		uint32								NumTriangles = 0;
	};

	bool HasPosition() const { return VertexPositionOffset != INDEX_NONE; }
	bool HasColor() const { return VertexColorOffset != INDEX_NONE; }
	bool HasTangentBasis() const { return VertexTangentBasisOffset != INDEX_NONE; }
	bool HasTexCoords() const { return VertexTexCoordOffset != INDEX_NONE; }

	NIAGARA_API FVector3f GetPosition(uint32 Vertex) const;
	NIAGARA_API FLinearColor GetColor(uint32 Vertex) const;
	NIAGARA_API FVector3f GetTangentX(uint32 Vertex) const;
	NIAGARA_API FVector3f GetTangentY(uint32 Vertex) const;
	NIAGARA_API FVector3f GetTangentZ(uint32 Vertex) const;
	NIAGARA_API FVector2f GetTexCoord(uint32 Vertex, uint32 TexCoordIndex) const;

	uint32				NumVertices = 0;
	uint32				VertexStride = 0;
	uint32				VertexPositionOffset = INDEX_NONE;
	uint32				VertexColorOffset = INDEX_NONE;
	uint32				VertexTangentBasisOffset = INDEX_NONE;
	uint32				VertexTexCoordOffset = INDEX_NONE;
	uint32				VertexTexCoordNum = 0;
	TArray<uint8>		VertexData;
	TArray<FSection>	Sections;

	TArray<FString>		Errors;
};

using FNiagaraRendererReadbackComplete = TFunction<void(const FNiagaraRendererReadbackResult& Result)>;

namespace NiagaraRendererReadback
{
	extern uint32 GIsCapturing;

	// Capture the next frame's renderer data for the provided components
	// These functions are expected to be called on the Game Thread
	// The Callback will also be invoked on the GameThread once complete
	NIAGARA_API void EnqueueReadback(TConstArrayView<UNiagaraComponent*> Components, FNiagaraRendererReadbackComplete Callback, const FNiagaraRendererReadbackParameters& Parameters = FNiagaraRendererReadbackParameters());
	NIAGARA_API void EnqueueReadback(UNiagaraComponent* Component, FNiagaraRendererReadbackComplete Callback, const FNiagaraRendererReadbackParameters& Parameters = FNiagaraRendererReadbackParameters());

	inline void BeginCapture() { ++GIsCapturing; }
	inline bool IsCapturing() { return GIsCapturing != 0; }
	void CaptureMeshBatch(const FSceneView* View, const FNiagaraSceneProxy* SceneProxy, const FMeshBatch& MeshBatch, uint32 NumInstances, uint32 NumVerticesPerInstance);
	inline void EndCapture() { --GIsCapturing; }
}
#endif //WITH_NIAGARA_RENDERER_READBACK

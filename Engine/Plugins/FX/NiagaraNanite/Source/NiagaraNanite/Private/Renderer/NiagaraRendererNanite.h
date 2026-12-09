// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraRenderer.h"

class UStaticMesh;

namespace NiagaraRendererNaniteLocal { class FNiagaraNaniteMeshPrimitive; }

class FNiagaraRendererNanite : public FNiagaraRenderer
{
	struct FMeshData
	{
		TUniquePtr<NiagaraRendererNaniteLocal::FNiagaraNaniteMeshPrimitive>	Primitive;
		FVector3f									Scale = FVector3f::OneVector;
		FQuat4f										Rotation = FQuat4f::Identity;
		//FVector3f									PivotOffset = FVector3f::ZeroVector;
		TArray<uint32, TInlineAllocator<4>>			MaterialRemapTable;
	};

public:
	explicit FNiagaraRendererNanite(ERHIFeatureLevel::Type FeatureLevel, const UNiagaraRendererProperties* InProps, const FNiagaraEmitterInstance* Emitter);
	~FNiagaraRendererNanite();

	void Initialize(const UNiagaraRendererProperties* InProperties, const FNiagaraEmitterInstance* InEmitter, const FNiagaraSystemInstanceController& InController) override;

	void ReleasePrimitives();

	// FNiagaraRenderer interface BEGIN
	virtual void DestroyRenderState_Concurrent() override;
	virtual void PostSystemTick_GameThread(const UNiagaraRendererProperties* InProperties, const FNiagaraEmitterInstance* Emitter) override;
	virtual void OnSystemComplete_GameThread(const UNiagaraRendererProperties* InProperties, const FNiagaraEmitterInstance* Emitter) override;
	// FNiagaraRenderer interface END

	static int32 GetMaxCustomFloats();

private:
	int32 MeshIndexComponentOffset = INDEX_NONE;
	int32 RendererVisComponentOffset = INDEX_NONE;

	TArray<FMeshData, TInlineAllocator<4>>	MeshDatas;
};

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Data/PCGTextureData.h"

#include "RHI.h"

#include "PCGRenderTargetData.generated.h"

class UTexture;
class UTextureRenderTarget;
class UTextureRenderTarget2D;

USTRUCT(meta = (PCG_DataTypeDisplayName = "Render Target 2D"))
struct FPCGDataTypeInfoRenderTarget2D : public FPCGDataTypeInfoTexture2DSingleBase
{
	GENERATED_BODY()

	PCG_DECLARE_LEGACY_TYPE_INFO(EPCGDataType::RenderTarget)
};

//TODO: It's possible that caching the result in this class is not as efficient as it could be
// if we expect to sample in different ways (e.g. channel) in the same render target
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGRenderTargetData : public UPCGTexture2DSingleBaseData
{
	GENERATED_BODY()

public:
	// ~Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPCGDataTypeInfoRenderTarget2D);
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	virtual bool IsCacheable() const override { return Super::IsCacheable() && !bOwnsRenderTarget; }
	virtual void ReleaseTransientResources(const TCHAR* InReason = nullptr) override;
	// ~End UPCGData interface

	//~Begin UPCGTexture2DSingleBaseData interface
	virtual UTexture* GetTexture() const override;
	virtual FTextureRHIRef GetRHI() const override;
	virtual EPCGTextureResourceType GetResourceType() const override { return EPCGTextureResourceType::TextureObject; }
	virtual int GetTextureSlice() const override { return TextureIndex; }
	PCG_API virtual bool RequestCPUReadback() override;
	//~End UPCGTexture2DSingleBaseData interface

	//~Begin UPCGSpatialData interface
protected:
	virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	//~End UPCGSpatialData interface

public:
	/** Initialize from a 2D render target or one slice of a 2D render target array. InTextureIndex must be zero for a 2D target. CPU readback is deferred. */
	PCG_API void Initialize(UTextureRenderTarget* InRenderTarget, uint32 InTextureIndex, const FTransform& InTransform, bool bInTakeOwnershipOfRenderTarget = false);

	UFUNCTION(BlueprintCallable, Category = RenderTarget, meta = (DisplayName = "Initialize"))
	void K2_InitializeWithIndex(UTextureRenderTarget* InRenderTarget, int32 InTextureIndex, const FTransform& InTransform, bool bInReadbackToCPU, bool bInTakeOwnershipOfRenderTarget = false);

	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = Properties)
	TObjectPtr<UTextureRenderTarget> RenderTarget = nullptr;

	/** Array slice to sample. Zero for a 2D render target. */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = Properties)
	int32 TextureIndex = 0;

	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = Properties)
	bool bOwnsRenderTarget = false;

protected:
	PCG_API void InitializeInternal(UTextureRenderTarget* InRenderTarget, uint32 InTextureIndex, const FTransform& InTransform, bool bInReadbackToCPU, bool bInTakeOwnershipOfRenderTarget);

	// Deprecated section
public:
	UE_DEPRECATED(6.0, "Use Initialize with an explicit texture index. Pass zero for a 2D render target.")
	PCG_API void Initialize(UTextureRenderTarget2D* InRenderTarget, const FTransform& InTransform, bool bInTakeOwnershipOfRenderTarget = false);

	UE_DEPRECATED(6.0, "Use K2_InitializeWithIndex with an explicit texture index. Pass zero for a 2D render target.")
	UFUNCTION(BlueprintCallable, Category = RenderTarget, meta = (DisplayName = "Initialize", DeprecatedFunction, DeprecationMessage = "Use Initialize with an explicit texture index. Pass zero for a 2D render target."))
	void K2_Initialize(UTextureRenderTarget2D* InRenderTarget, const FTransform& InTransform, bool bInReadbackToCPU, bool bInTakeOwnershipOfRenderTarget = false);

	UE_DEPRECATED(5.8, "bSkipReadbackToCPU has been removed. Use the overload without bSkipReadbackToCPU (readback is deferred). Call RequestCPUReadback to force immediate readback.")
	UFUNCTION(BlueprintCallable, Category = RenderTarget, meta = (DeprecatedFunction, DeprecationMessage = "Use Initialize with an explicit texture index and bInReadbackToCPU instead."))
	PCG_API void Initialize(UTextureRenderTarget2D* InRenderTarget, const FTransform& InTransform, bool bInSkipReadbackToCPU, bool bInTakeOwnershipOfRenderTarget);

protected:
	UE_DEPRECATED(6.0, "Use InitializeInternal with an explicit texture index. Pass zero for a 2D render target.")
	PCG_API void InitializeInternal(UTextureRenderTarget2D* InRenderTarget, const FTransform& InTransform, bool bInReadbackToCPU, bool bInTakeOwnershipOfRenderTarget);
};

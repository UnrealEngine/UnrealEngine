// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "NNERuntime.h"
#include "NNERuntimeCPU.h"
#include "NNERuntimeNPU.h"

#include "NNERuntimeLiteRT.generated.h"

#if WITH_NNE_RUNTIME_LITERT
namespace UE::NNERuntimeLiteRT::Private
{
	struct FLiteRTEnvironment;
}
#endif

UCLASS()
class UNNERuntimeLiteRT : public UObject, public INNERuntime
{
	GENERATED_BODY()

public:
#if WITH_NNE_RUNTIME_LITERT
	//~ Begin INNERuntime Interface
	virtual FString GetRuntimeName() const override;
	virtual const TArray<FString>& GetSupportedPlatforms() const override;
	virtual ECanCreateModelDataStatus CanCreateModelData(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform) const override;
	virtual TSharedPtr<UE::NNE::FSharedModelData> CreateModelData(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform) override;
	virtual FString GetModelDataIdentifier(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform) const override;
	virtual UObject* CreateDefaultRuntimeSettings() const override;
	//~ End INNERuntime Interface
#else
	//~ Begin INNERuntime Interface
	virtual FString GetRuntimeName() const override { return FString(); }
	virtual ECanCreateModelDataStatus CanCreateModelData(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform) const override { return ECanCreateModelDataStatus::Fail; }
	virtual TSharedPtr<UE::NNE::FSharedModelData> CreateModelData(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform) override { return TSharedPtr<UE::NNE::FSharedModelData>(); }
	virtual FString GetModelDataIdentifier(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform) const override { return FString(); }
	virtual UObject* CreateDefaultRuntimeSettings() const override { return nullptr; }
	//~ End INNERuntime Interface
#endif // WITH_NNE_RUNTIME_LITERT
};

UCLASS()
class UNNERuntimeLiteRTCpu : public UNNERuntimeLiteRT, public INNERuntimeCPU
{
	GENERATED_BODY()

public:
#if WITH_NNE_RUNTIME_LITERT
	void Init(TSharedRef<UE::NNERuntimeLiteRT::Private::FLiteRTEnvironment> InEnvironment);

	//~ Begin INNERuntimeCPU Interface
	virtual ECanCreateModelCPUStatus CanCreateModelCPU(const TObjectPtr<UNNEModelData> ModelData) const override;
	virtual TSharedPtr<UE::NNE::IModelCPU> CreateModelCPU(const TObjectPtr<UNNEModelData> ModelData) override;
	//~ End INNERuntimeCPU Interface

protected:
	TSharedPtr<UE::NNERuntimeLiteRT::Private::FLiteRTEnvironment> Environment;
#else
	//~ Begin INNERuntimeCPU Interface
	virtual ECanCreateModelCPUStatus CanCreateModelCPU(const TObjectPtr<UNNEModelData> ModelData) const override { return ECanCreateModelCPUStatus::Fail; }
	virtual TSharedPtr<UE::NNE::IModelCPU> CreateModelCPU(const TObjectPtr<UNNEModelData> ModelData) override { return TSharedPtr<UE::NNE::IModelCPU>(); }
	//~ End INNERuntimeCPU Interface
#endif // WITH_NNE_RUNTIME_LITERT
};

UCLASS()
class UNNERuntimeLiteRTCpuNpu : public UNNERuntimeLiteRTCpu, public INNERuntimeNPU
{
	GENERATED_BODY()

public:
#if WITH_NNE_RUNTIME_LITERT
	//~ Begin INNERuntimeNPU Interface
	virtual ECanCreateModelNPUStatus CanCreateModelNPU(const TObjectPtr<UNNEModelData> ModelData) const override;
	virtual TSharedPtr<UE::NNE::IModelNPU> CreateModelNPU(const TObjectPtr<UNNEModelData> ModelData) override;
	//~ End INNERuntimeNPU Interface
#else
	//~ Begin INNERuntimeNPU Interface
	virtual ECanCreateModelNPUStatus CanCreateModelNPU(const TObjectPtr<UNNEModelData> ModelData) const override { return ECanCreateModelNPUStatus::Fail; }
	virtual TSharedPtr<UE::NNE::IModelNPU> CreateModelNPU(const TObjectPtr<UNNEModelData> ModelData) override { return TSharedPtr<UE::NNE::IModelNPU>(); }
	//~ End INNERuntimeNPU Interface
#endif // WITH_NNE_RUNTIME_LITERT
};

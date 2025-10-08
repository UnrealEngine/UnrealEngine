// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/EngineTypes.h"
#include "Handling/AvaMaterialInstanceHandle.h"
#include "IAvaMaskMaterialHandle.h"
#include "Materials/MaterialParameters.h"

#include "AvaMaskEmptyMaterialHandle.generated.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
struct FAvaMaskMaterialReference;

USTRUCT()
struct FAvaMaskEmptyMaterialHandleData
{
	GENERATED_BODY()
};

/**
 * This handle is used for primitive slots that have no materials "None"
 * It will allow mask to apply properly and restore material to "None" 
 */
class FAvaMaskEmptyMaterialHandle
	: public FAvaMaterialInstanceHandle
	, public TAvaMaskMaterialHandle<FAvaMaskEmptyMaterialHandleData>
{
public:
	UE_AVA_INHERITS_WITH_SUPER(FAvaMaskEmptyMaterialHandle, FAvaMaterialInstanceHandle);

	static bool IsSupported(const FAvaMaskMaterialReference& InInstance, FName InTag = NAME_None);

	explicit FAvaMaskEmptyMaterialHandle();
	virtual ~FAvaMaskEmptyMaterialHandle() override = default;

	//~ Begin IAvaMaskMaterialHandle
	virtual const EBlendMode GetBlendMode() override;
	virtual void SetBlendMode(const EBlendMode InBlendMode) override;
	virtual void SetChildMaterial(UMaterialInstanceDynamic* InChildMaterial) override;
	virtual bool SaveOriginalState(const FStructView& InHandleData) override;
	virtual bool ApplyOriginalState(
		const FStructView& InHandleData
		, TUniqueFunction<void(UMaterialInterface*)>&& InMaterialSetter) override;
	virtual bool ApplyModifiedState(
		const FAvaMask2DSubjectParameters& InModifiedParameters
		, const FStructView& InHandleData
		, TUniqueFunction<void(UMaterialInterface*)>&& InMaterialSetter) override;
	//~ End IAvaMaskMaterialHandle

	//~ Begin IAvaMaterialHandle
	virtual FString GetMaterialName() override;
	virtual UMaterialInterface* GetMaterial() override;
	virtual void CopyParametersFrom(UMaterialInstance* InSourceMaterial) override;
	virtual void SetParentMaterial(UMaterialInterface* InMaterial) override;
	virtual UMaterialInterface* GetParentMaterial() override;
	//~ End IAvaMaterialHandle

	//~ Begin IAvaObjectHandle	
	virtual bool IsValid() const override;
	//~ End IAvaObjectHandle

protected:
	virtual UMaterialInstanceDynamic* GetMaterialInstance() override;
	virtual UMaterialInstanceDynamic* GetOrCreateMaterialInstance() override;
};

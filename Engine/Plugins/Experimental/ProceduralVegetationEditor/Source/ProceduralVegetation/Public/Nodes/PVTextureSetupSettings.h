// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Params/PVTextureSetupParams.h"
#include "Nodes/PVBaseSettings.h"
#include "PVTextureSetupSettings.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVTextureSetupSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
	UPVTextureSetupSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("TextureSetup")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVTextureSetupSettings", "NodeTitle", "Texture Setup"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVTextureSetupSettings", "NodeTooltip", "Create Trim Sheet textures and also output the trim sheet UV details"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor(FColor::FromHex(TEXT("EFB441FF"))); }
	virtual FText GetCategoryOverride() const override { return NSLOCTEXT("PVNodeCategories", "CategoryInputOutputLabel", "Input Output"); }

	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::Textures }; }
	virtual void PostEditChangeChainProperty(struct FPropertyChangedChainEvent& PropertyChangedEvent) override;
	virtual void PostLoad() override;
	virtual void PostEditUndo() override;
#endif

	PROCEDURALVEGETATION_API bool GetTextureBaked() const { return bTexturesBaked; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;
	virtual FPCGElementPtr CreateElement() const override;

public:
	UFUNCTION(Category=NoCategory)
	PROCEDURALVEGETATION_API void BakeTextures();
	
	UPROPERTY(EditAnywhere, Category=TextureSetup, meta=(RelativeToGameDir, ShowOnlyInnerProperties))
	FPVTextureSetupParams TextureSetupParams;

	UPROPERTY()
	FPVTextureSetupInfo TextureSetupInfo;

	UPROPERTY()
	FString BakingErrors;

private:
	UPROPERTY()
	bool bTexturesBaked = false;
};

class FPVTextureSetupElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Renderers/CascadeRendererHelpers.h"
#include "Conversion/CascadeNiagaraRenderMappings.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraRendererProperties.h"
#include "NiagaraSpriteRendererProperties.h"
#include "Particles/ParticleModuleRequired.h"

// Build sprite renderer properties, independent of any emitter (shared by the stateful and stateless paths).
UNiagaraSpriteRendererProperties* CascadeConvRenderers::BuildSpriteRendererProperties(UParticleModuleRequired* Required, UObject* InOuter, FName& OutCustomSortBinding, TFunctionRef<void(const FString&, ENiagaraMessageSeverity)> LogFunc)
{
	OutCustomSortBinding = NAME_None;

	UNiagaraSpriteRendererProperties* Props = NewObject<UNiagaraSpriteRendererProperties>(InOuter ? InOuter : GetTransientPackage());

	Props->Material = Required->Material;

	ENiagaraSpriteAlignment Alignment;
	ENiagaraSpriteFacingMode FacingMode;
	CascadeConv::GetAlignmentAndFacingModeForScreenAlignment(Required->ScreenAlignment, Alignment, FacingMode);
	Props->Alignment = Alignment;
	Props->FacingMode = FacingMode;

	ENiagaraSortMode SortMode;
	FName SortBinding;
	CascadeConv::GetNiagaraSortModeAndBindingForSortMode(Required->SortMode, SortMode, SortBinding);
	Props->SortMode = SortMode;
	OutCustomSortBinding = SortBinding;

	Props->SubImageSize = FVector2D(Required->SubImages_Horizontal, Required->SubImages_Vertical);

	bool bSubImageBlend = false;
	FName SubImageBinding;
	CascadeConv::GetEnableSubImageBlendAndBindingForInterpolationMethod(Required->InterpolationMethod, bSubImageBlend, SubImageBinding);
	Props->bSubImageBlend = bSubImageBlend;
	if (SubImageBinding != NAME_None)
	{
		// TODO(Phase 1): custom sub-image index binding is not yet supported.
		LogFunc(TEXT("Sprite renderer custom sub-image index binding conversion is not supported."), ENiagaraMessageSeverity::Warning);
	}

	Props->bRemoveHMDRollInVR = Required->bRemoveHMDRoll;
	Props->MinFacingCameraBlendDistance = Required->MinFacingCameraBlendDistance;
	Props->MaxFacingCameraBlendDistance = Required->MaxFacingCameraBlendDistance;

	if (Required->CutoutTexture != nullptr)
	{
		Props->CutoutTexture = Required->CutoutTexture;
	}

	Props->BoundingMode = Required->BoundingMode;
	Props->OpacitySourceMode = Required->OpacitySourceMode;
	Props->AlphaThreshold = Required->AlphaThreshold;

	if (Required->EmitterNormalsMode != ENM_CameraFacing)
	{
		LogFunc(TEXT("Failed to copy sprite renderer \"Emitter Normal Mode\": Niagara sprite renderer does not support this."), ENiagaraMessageSeverity::Error);
	}

	return Props;
}

// The default sprite renderer (nullptr typedata).
void CascadeConvRenderers::BuildSpriteRenderer(UParticleModuleRequired* Required, UCascadeConvEmitterContext* EmitterContext)
{
	FName CustomSortBinding;
	auto Log = [EmitterContext](const FString& Message, ENiagaraMessageSeverity Severity) { EmitterContext->Log(Message, Severity); };
	UNiagaraSpriteRendererProperties* Props = BuildSpriteRendererProperties(Required, EmitterContext, CustomSortBinding, Log);

	if (CustomSortBinding != NAME_None)
	{
		EmitterContext->SetRendererBinding(Props, TEXT("CustomSortingBinding"), CustomSortBinding, ENiagaraRendererSourceDataMode::Particles);
	}

	EmitterContext->AddRenderer(TEXT("SpriteRenderer"), Props);
}

// The default sprite renderer converter (nullptr typedata).
class FCascadeSpriteRendererConverter : public IFXRendererConverter
{
public:
	virtual UClass* GetInputTypeDataClass() const override { return nullptr; }
	virtual const TCHAR* GetConverterName() const override { return TEXT("SpriteConverter"); }

	virtual void Convert(UParticleModuleTypeDataBase* /*TypeDataModule*/, UParticleModuleRequired* Required, UCascadeConvEmitterContext* EmitterContext) override
	{
		CascadeConvRenderers::BuildSpriteRenderer(Required, EmitterContext);
	}
};

TUniquePtr<IFXRendererConverter> CascadeConvFactories::MakeSpriteRendererConverter()
{
	return MakeUnique<FCascadeSpriteRendererConverter>();
}

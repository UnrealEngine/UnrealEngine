// Copyright Epic Games, Inc. All Rights Reserved.

#include "CascadeNiagaraConverterV2Module.h"
#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeMeshRotationRateShared.h"
#include "Converters/Renderers/CascadeRendererHelpers.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraRenderMappings.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraMeshRendererProperties.h"
#include "NiagaraMeshRendererMeshProperties.h"
#include "Engine/StaticMesh.h"
#include "MaterialCachedData.h"
#include "Materials/MaterialInterface.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/TypeData/ParticleModuleTypeDataMesh.h"
#include "SceneTypes.h"

namespace
{
	// Niagara normalizes the mesh-particle tangent basis (FNiagaraMeshVertexFactory uses the unscaled rotation);
	// Cascade folds particle scale into it. Tangent-space World Position Offset therefore renders at a different
	// scale in Niagara than Cascade, with no faithful fix inside the converted stack. Flag it so it is obvious.
	void WarnIfMaterialUsesWorldPositionOffset(UParticleModuleTypeDataMesh* Mesh, UParticleModuleRequired* Required, TFunctionRef<void(const FString&, ENiagaraMessageSeverity)> LogFunc)
	{
		TArray<UMaterialInterface*> Materials;
		if (Mesh->bOverrideMaterial && Required->Material != nullptr)
		{
			Materials.Add(Required->Material);
		}
		if (Mesh->Mesh != nullptr)
		{
			for (const FStaticMaterial& StaticMaterial : Mesh->Mesh->GetStaticMaterials())
			{
				if (StaticMaterial.MaterialInterface != nullptr)
				{
					Materials.Add(StaticMaterial.MaterialInterface);
				}
			}
		}

		for (UMaterialInterface* Material : Materials)
		{
			if (Material->GetCachedExpressionData().IsPropertyConnected(MP_WorldPositionOffset))
			{
				const FString Warning = FString::Printf(
					TEXT("Mesh renderer material \"%s\" uses World Position Offset. Niagara normalizes the mesh-particle tangent basis (Cascade bakes in particle scale), so tangent-space WPO renders at a different scale than Cascade and cannot be corrected within the converted stack. Verify visually; compensating requires multiplying the WPO by particle/object scale in the material. See the Cascade<->Niagara differences reference."),
					*Material->GetName());
				LogFunc(Warning, ENiagaraMessageSeverity::Warning);
				UE_LOG(LogFXConverterV2, Warning, TEXT("%s"), *Warning);
				return;
			}
		}
	}
}

// Build mesh renderer properties, independent of any emitter (shared by the stateful and stateless paths).
UNiagaraMeshRendererProperties* CascadeConvRenderers::BuildMeshRendererProperties(UParticleModuleTypeDataBase* TypeDataModule, UParticleModuleRequired* Required, UObject* InOuter, FName& OutCustomSortBinding, TFunctionRef<void(const FString&, ENiagaraMessageSeverity)> LogFunc)
{
	OutCustomSortBinding = NAME_None;

	UParticleModuleTypeDataMesh* Mesh = CastChecked<UParticleModuleTypeDataMesh>(TypeDataModule);
	UNiagaraMeshRendererProperties* Props = NewObject<UNiagaraMeshRendererProperties>(InOuter ? InOuter : GetTransientPackage());

	// NewObject seeds Meshes with one default (empty) entry via InitBindings; replace the array rather than
	// appending, or that empty slot survives as a dead entry that stops the renderer from drawing.
	Props->Meshes.Reset();
	if (Mesh->Mesh != nullptr)
	{
		FNiagaraMeshRendererMeshProperties MeshEntry;
		MeshEntry.Mesh = Mesh->Mesh;
		Props->Meshes.Add(MeshEntry);
	}
	else
	{
		LogFunc(TEXT("Cascade mesh typedata has no mesh set; mesh renderer has no mesh slot."), ENiagaraMessageSeverity::Warning);
	}

	if (Mesh->bOverrideMaterial)
	{
		Props->bOverrideMaterials = true;
		FNiagaraMeshMaterialOverride Override;
		Override.ExplicitMat = Required->Material;
		Props->OverrideMaterials.Add(Override);
	}

	ENiagaraSortMode SortMode;
	FName SortBinding;
	CascadeConv::GetNiagaraSortModeAndBindingForSortMode(Required->SortMode, SortMode, SortBinding);
	Props->SortMode = SortMode;
	Props->bSortOnlyWhenTranslucent = true;
	OutCustomSortBinding = SortBinding;

	Props->SubImageSize = FVector2D(Required->SubImages_Horizontal, Required->SubImages_Vertical);

	bool bSubImageBlend = false;
	FName SubImageBinding;
	CascadeConv::GetEnableSubImageBlendAndBindingForInterpolationMethod(Required->InterpolationMethod, bSubImageBlend, SubImageBinding);
	Props->bSubImageBlend = bSubImageBlend;

	Props->bEnableFrustumCulling = false;
	Props->bEnableCameraDistanceCulling = false;

	// Cascade mesh facing is gated by bCameraFacing: when it's false the mesh keeps its authored orientation and
	// must NOT be billboarded. (ScreenAlignment's sprite modes like PSA_Square don't camera-face a mesh on their
	// own.) So only face the camera when bCameraFacing is set, the alignment is type-specific (MeshAlignment is
	// always a face-camera variant), or an explicit velocity alignment is requested.
	ENiagaraMeshFacingMode FacingMode = ENiagaraMeshFacingMode::Default;
	if (Mesh->bCameraFacing)
	{
		const EMeshCameraFacingOptions FacingOption = Mesh->CameraFacingOption.GetValue();
		const bool bVelocityAligned =
			FacingOption == VelocityAligned_ZAxisFacing || FacingOption == VelocityAligned_NegativeZAxisFacing ||
			FacingOption == VelocityAligned_YAxisFacing || FacingOption == VelocityAligned_NegativeYAxisFacing;
		FacingMode = bVelocityAligned ? ENiagaraMeshFacingMode::Velocity : ENiagaraMeshFacingMode::CameraPlane;
	}
	else if (Required->ScreenAlignment == PSA_Velocity)
	{
		FacingMode = ENiagaraMeshFacingMode::Velocity;
	}
	else if (Required->ScreenAlignment == PSA_TypeSpecific)
	{
		FacingMode = ENiagaraMeshFacingMode::CameraPlane;
	}
	// else: Default — the mesh keeps its authored orientation (fixes non-camera-facing meshes being billboarded).
	Props->FacingMode = FacingMode;

	// Surface the alignment mapping so the report shows exactly what facing each mesh emitter received.
	const UEnum* ScreenAlignEnum = StaticEnum<EParticleScreenAlignment>();
	const UEnum* MeshAlignEnum = StaticEnum<EMeshScreenAlignment>();
	const UEnum* FacingOptEnum = StaticEnum<EMeshCameraFacingOptions>();
	const UEnum* FacingEnum = StaticEnum<ENiagaraMeshFacingMode>();
	LogFunc(FString::Printf(TEXT("Mesh facing: bCameraFacing=%d, ScreenAlignment=%ls, MeshAlignment=%ls, CameraFacingOption=%ls -> FacingMode=%ls."),
		Mesh->bCameraFacing,
		*ScreenAlignEnum->GetNameStringByValue(static_cast<int64>(Required->ScreenAlignment.GetValue())),
		*MeshAlignEnum->GetNameStringByValue(static_cast<int64>(Mesh->MeshAlignment.GetValue())),
		*FacingOptEnum->GetNameStringByValue(static_cast<int64>(Mesh->CameraFacingOption.GetValue())),
		*FacingEnum->GetNameStringByValue(static_cast<int64>(FacingMode))), ENiagaraMessageSeverity::Info);

	WarnIfMaterialUsesWorldPositionOffset(Mesh, Required, LogFunc);

	return Props;
}

class FCascadeMeshRendererConverter : public IFXRendererConverter
{
public:
	virtual UClass* GetInputTypeDataClass() const override { return UParticleModuleTypeDataMesh::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeMeshTypeDataConverter"); }

	virtual void Convert(UParticleModuleTypeDataBase* TypeDataModule, UParticleModuleRequired* Required, UCascadeConvEmitterContext* EmitterContext) override
	{
		FName CustomSortBinding;
		auto Log = [EmitterContext](const FString& Message, ENiagaraMessageSeverity Severity) { EmitterContext->Log(Message, Severity); };
		UNiagaraMeshRendererProperties* Props = CascadeConvRenderers::BuildMeshRendererProperties(TypeDataModule, Required, EmitterContext, CustomSortBinding, Log);

		if (CustomSortBinding != NAME_None)
		{
			EmitterContext->SetRendererBinding(Props, TEXT("CustomSortingBinding"), CustomSortBinding, ENiagaraRendererSourceDataMode::Particles);
		}

		EmitterContext->AddRenderer(TEXT("MeshRenderer"), Props);

		// Cascade bakes a mesh-local orientation (RollPitchYawRange, in degrees) into the mesh data itself; reproduce it
		// as an initial MeshOrientation on spawn so it survives (and composes with any MeshRotation module). It can be a
		// range, so this can't be a single constant on the renderer.
		UParticleModuleTypeDataMesh* Mesh = CastChecked<UParticleModuleTypeDataMesh>(TypeDataModule);
		if (!CascadeConv::DistributionAlwaysEqualsFloat(Mesh->RollPitchYawRange.Distribution, 0.0f))
		{
			CascadeConvMeshRotation::ApplyInitialMeshOrientation(EmitterContext, Mesh->RollPitchYawRange.Distribution, /*bNormalizedAngle*/ false, /*bInheritParent*/ false);
		}
	}
};

TUniquePtr<IFXRendererConverter> CascadeConvFactories::MakeMeshRendererConverter()
{
	return MakeUnique<FCascadeMeshRendererConverter>();
}

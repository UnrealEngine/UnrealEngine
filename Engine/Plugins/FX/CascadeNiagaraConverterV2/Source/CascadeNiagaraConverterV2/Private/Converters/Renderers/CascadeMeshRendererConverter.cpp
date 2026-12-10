// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CascadeNiagaraConverterV2Module.h"
#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeMeshRotationRateShared.h"
#include "Converters/Renderers/CascadeRendererHelpers.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraRenderMappings.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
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

// Build mesh renderer properties, independent of any emitter (shared by the stateful and stateless paths).
UNiagaraMeshRendererProperties* CascadeConvRenderers::BuildMeshRendererProperties(UParticleModuleTypeDataBase* TypeDataModule, UParticleModuleRequired* Required, UObject* InOuter, FName& OutCustomSortBinding, TFunctionRef<void(const FString&, ENiagaraMessageSeverity)> LogFunc)
{
	OutCustomSortBinding = NAME_None;

	UParticleModuleTypeDataMesh* Mesh = CastChecked<UParticleModuleTypeDataMesh>(TypeDataModule);
	UNiagaraMeshRendererProperties* Props = NewObject<UNiagaraMeshRendererProperties>(InOuter ? InOuter : GetTransientPackage());
	Props->bUseScaleWithTangentBasis = true;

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
		// The non-velocity options point the mesh at the per-particle camera POSITION by default; only at the camera
		// plane (view direction) when bFaceCameraDirectionRatherThanPosition is set. (The stateful path replaces the
		// velocity-aligned Velocity mode below with the MeshCameraFacingOption emulation module.)
		if (bVelocityAligned)
		{
			FacingMode = ENiagaraMeshFacingMode::Velocity;
		}
		else
		{
			FacingMode = Mesh->bFaceCameraDirectionRatherThanPosition ? ENiagaraMeshFacingMode::CameraPlane : ENiagaraMeshFacingMode::CameraPosition;
		}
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

	return Props;
}

bool CascadeConvRenderers::GetMeshPreRotationScaleAxes(UParticleModuleTypeDataBase* TypeDataModule, FIntVector& OutAxes)
{
	OutAxes = FIntVector(0, 1, 2);
	const UParticleModuleTypeDataMesh* Mesh = Cast<UParticleModuleTypeDataMesh>(TypeDataModule);
	if (Mesh == nullptr || Mesh->RollPitchYawRange.Distribution == nullptr)
	{
		return false;
	}
	FVector Min;
	FVector Max;
	Mesh->RollPitchYawRange.Distribution->GetRange(Min, Max);
	if (!Min.Equals(Max) || Min.IsNearlyZero())
	{
		return false;
	}
	// GetRange reads the raw bounds; locked axes or a parameter can still draw a different rotation.
	using EComp = CascadeConv::FDistributionConversionOptions::EVectorComponent;
	UDistribution* RollPitchYaw = Mesh->RollPitchYawRange.Distribution;
	if (!CascadeConv::DistributionComponentAlwaysEquals(RollPitchYaw, Min.X, EComp::X) || !CascadeConv::DistributionComponentAlwaysEquals(RollPitchYaw, Min.Y, EComp::Y) || !CascadeConv::DistributionComponentAlwaysEquals(RollPitchYaw, Min.Z, EComp::Z))
	{
		return false;
	}
	// A swizzle only matches a rotation made of whole quarter turns; anything else leaves an off-axis residue.
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const double QuarterTurns = Min[Axis] / 90.0;
		if (!FMath::IsNearlyEqual(QuarterTurns, FMath::RoundToDouble(QuarterTurns), 1.0e-4))
		{
			return false;
		}
	}

	// Cascade draws vertex * PreRotation * Scale (row vectors), so mesh axis I ends up along, and scaled by, the particle scale axis row I points down.
	const FMatrix PreRotation = FRotationMatrix(FRotator::MakeFromEuler(Min));
	FIntVector Axes;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const FVector Row = PreRotation.GetUnitAxis(static_cast<EAxis::Type>(EAxis::X + Axis));
		const int32 Dominant = FMath::Abs(Row.X) >= FMath::Abs(Row.Y) ? (FMath::Abs(Row.X) >= FMath::Abs(Row.Z) ? 0 : 2) : (FMath::Abs(Row.Y) >= FMath::Abs(Row.Z) ? 1 : 2);
		if (!FMath::IsNearlyEqual(FMath::Abs(Row[Dominant]), 1.0, UE_KINDA_SMALL_NUMBER))
		{
			return false;
		}
		Axes[Axis] = Dominant;
	}
	OutAxes = Axes;
	return true;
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

		UParticleModuleTypeDataMesh* Mesh = CastChecked<UParticleModuleTypeDataMesh>(TypeDataModule);
		const EMeshCameraFacingOptions FacingOption = Mesh->CameraFacingOption.GetValue();
		const bool bVelocityAligned = Mesh->bCameraFacing &&
			(FacingOption == VelocityAligned_ZAxisFacing || FacingOption == VelocityAligned_NegativeZAxisFacing ||
			 FacingOption == VelocityAligned_YAxisFacing || FacingOption == VelocityAligned_NegativeYAxisFacing);

		// Cascade's velocity-aligned facing (align X to velocity, roll the ±Y/±Z axis toward the camera, plus the
		// zero-velocity fallback) has no native Niagara facing mode, so emulate it with the MeshCameraFacingOption
		// module writing MeshOrientation directly and leave the renderer un-facing.
		if (bVelocityAligned)
		{
			Props->FacingMode = ENiagaraMeshFacingMode::Default;
		}

		if (CustomSortBinding != NAME_None)
		{
			EmitterContext->SetRendererBinding(Props, TEXT("CustomSortingBinding"), CustomSortBinding, ENiagaraRendererSourceDataMode::Particles);
		}

		EmitterContext->AddRenderer(TEXT("MeshRenderer"), Props);

		// Cascade bakes a mesh-local orientation (RollPitchYawRange, in degrees) into the mesh data itself; reproduce it
		// as an initial MeshOrientation on spawn so it survives (and composes with any MeshRotation module). It can be a
		// range, so this can't be a single constant on the renderer. Cascade reads an unset distribution as zero.
		const bool bPreRotation = Mesh->RollPitchYawRange.Distribution != nullptr && !CascadeConv::DistributionAlwaysEqualsFloat(Mesh->RollPitchYawRange.Distribution, 0.0f);
		if (bPreRotation)
		{
			CascadeConvMeshRotation::ApplyInitialMeshOrientation(EmitterContext, Mesh->RollPitchYawRange.Distribution, /*bNormalizedAngle*/ false, /*bInheritParent*/ false);

			FIntVector ScaleAxes;
			if (CascadeConvRenderers::GetMeshPreRotationScaleAxes(Mesh, ScaleAxes))
			{
				EmitterContext->SetMeshScaleAxes(ScaleAxes);
			}
			else
			{
				EmitterContext->Log(TEXT("Cascade scales a mesh after its RollPitchYaw pre-rotation and Niagara before it; only a constant pre-rotation in 90 degree steps keeps a non-uniform scale on the same mesh axes."), ENiagaraMessageSeverity::Info);
			}
		}

		// Cascade's locked axis overrides the screen alignment, so a velocity-aligned locked mesh must not face its velocity.
		FVector LockedAxis;
		if (CascadeConvMeshRotation::GetLockedAxis(Mesh, LockedAxis))
		{
			Props->FacingMode = ENiagaraMeshFacingMode::Default;
			CascadeConvMeshRotation::ApplyLockedAxisOrientation(EmitterContext, LockedAxis, bPreRotation);
		}

		if (bVelocityAligned)
		{
			using namespace CascadeConv;
			UCascadeConvScriptContext* FacingScript = EmitterContext->FindOrAddModuleScript(
				TEXT("MeshCameraFacingOptionToNiagara"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_MeshCameraFacingOption)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);

			FacingScript->SetParameter(TEXT("CameraFacingOption"), CreateScriptInputInt(static_cast<int32>(FacingOption)));
			FacingScript->SetParameter(TEXT("bFaceCameraDirectionRatherThanPosition"), CreateScriptInputBool(Mesh->bFaceCameraDirectionRatherThanPosition));
			FacingScript->SetParameter(TEXT("bApplyParticleRotationAsSpin"), CreateScriptInputBool(Mesh->bApplyParticleRotationAsSpin));

			// The module writes its facing quat to its own output attribute, not Particles.MeshOrientation, so point the
			// renderer's orientation binding at it (Props is staged by pointer, so this applies before the deferred paste).
			const FString FacingAttr = FacingScript->MakeModuleOutputParameter(TEXT("Particles"), TEXT("Facing"));
			EmitterContext->SetRendererBinding(Props, TEXT("MeshOrientationBinding"), FName(FacingAttr), ENiagaraRendererSourceDataMode::Particles);

			FacingScript->Log(TEXT("Mesh CameraFacingOption is emulated with the Camera data interface, which may not behave correctly in split screen."), ENiagaraMessageSeverity::Warning);
		}
	}
};

TUniquePtr<IFXRendererConverter> CascadeConvFactories::MakeMeshRendererConverter()
{
	return MakeUnique<FCascadeMeshRendererConverter>();
}

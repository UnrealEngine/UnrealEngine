// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

enum class ENiagaraMessageSeverity : uint8;
class UNiagaraMeshRendererProperties;
class UNiagaraSpriteRendererProperties;
class UObject;
class UParticleModuleRequired;
class UParticleModuleTypeDataBase;
class UCascadeConvEmitterContext;
class UCascadeConvScriptInput;

namespace CascadeConvRenderers
{
	/**
	 * Build sprite renderer properties from the Cascade required module (material, alignment/facing, sort, sub-UV, cutout).
	 * Props are outer'd to InOuter; warnings are routed to LogFunc. When the sort mode needs a custom sorting binding the
	 * variable name is returned in OutCustomSortBinding (NAME_None otherwise) — applying it needs an emitter source, so the
	 * caller does that. Shared by the stateful stack renderer converter and the stateless emitter builder.
	 * TypeDataModule is null for CPU sprites; GPU sprite emitters must pass their UParticleModuleTypeDataGpu, which disables
	 * the cutout and EmitterNormalsMode copies (Cascade GPU sprites ignore both).
	 */
	UNiagaraSpriteRendererProperties* BuildSpriteRendererProperties(UParticleModuleTypeDataBase* TypeDataModule, UParticleModuleRequired* Required, UObject* InOuter, FName& OutCustomSortBinding, TFunctionRef<void(const FString&, ENiagaraMessageSeverity)> LogFunc);

	/** Build a Niagara sprite renderer from the Cascade required module and add it to the emitter. */
	void BuildSpriteRenderer(UParticleModuleTypeDataBase* TypeDataModule, UParticleModuleRequired* Required, UCascadeConvEmitterContext* EmitterContext);

	/**
	 * Build mesh renderer properties from the Cascade mesh type data + required module (mesh, override material, facing,
	 * sort, sub-UV, culling). Props are outer'd to InOuter; warnings (incl. the WPO scale caveat) route to LogFunc. A
	 * required custom sorting binding is returned in OutCustomSortBinding (applied by the caller). Shared by the stateful
	 * stack renderer converter and the stateless emitter builder. Does not apply the RollPitchYaw initial orientation.
	 */
	UNiagaraMeshRendererProperties* BuildMeshRendererProperties(UParticleModuleTypeDataBase* TypeDataModule, UParticleModuleRequired* Required, UObject* InOuter, FName& OutCustomSortBinding, TFunctionRef<void(const FString&, ENiagaraMessageSeverity)> LogFunc);

	/**
	 * Cascade scales a mesh after its RollPitchYaw pre-rotation, Niagara before every rotation. A constant pre-rotation in
	 * 90 degree steps maps each mesh axis onto one particle scale axis, returned in OutAxes, so scaling those axes first
	 * draws the same mesh. False, with OutAxes (0, 1, 2), for no pre-rotation or one that a scale swap cannot match.
	 */
	bool GetMeshPreRotationScaleAxes(UParticleModuleTypeDataBase* TypeDataModule, FIntVector& OutAxes);

	/**
	 * Cascade multiplies a tapered beam's width by TaperFactor(u) * TaperScale(u), u running 0 to 1 from source to target. Returns
	 * that for each converted beam point, from its place along the beam, or null when the beam type data does not taper.
	 */
	UCascadeConvScriptInput* MakeBeamTaper(const UParticleModuleTypeDataBase* TypeDataModule);
}

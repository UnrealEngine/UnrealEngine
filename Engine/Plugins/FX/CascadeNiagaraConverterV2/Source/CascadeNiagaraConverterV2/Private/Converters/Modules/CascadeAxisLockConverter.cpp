// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraSpriteRendererProperties.h"
#include "Particles/Orientation/ParticleModuleOrientationAxisLock.h"

class FCascadeAxisLockConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleOrientationAxisLock::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeAxisLockConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleOrientationAxisLock* Module = CastChecked<UParticleModuleOrientationAxisLock>(Args.CascadeModule);

		// Lock axis is only valid for a sprite renderer.
		UNiagaraSpriteRendererProperties* SpriteProps = Cast<UNiagaraSpriteRendererProperties>(Args.EmitterContext->FindRenderer(TEXT("SpriteRenderer")));
		if (SpriteProps == nullptr)
		{
			return;
		}

		// EPAL_X/Y/Z lock the sprite's facing (normal) to a world axis; EPAL_ROTATE_X/Y/Z lock the
		// sprite's alignment (up) axis while it continues to face the camera.
		FVector AxisVector = FVector::ZeroVector;
		bool bWriteFacing = false;
		bool bWriteAlignment = false;
		switch (Module->LockAxisFlags)
		{
		case EPAL_X: AxisVector = FVector(1.0, 0.0, 0.0); bWriteFacing = true; break;
		case EPAL_Y: AxisVector = FVector(0.0, 1.0, 0.0); bWriteFacing = true; break;
		case EPAL_Z: AxisVector = FVector(0.0, 0.0, 1.0); bWriteFacing = true; break;
		case EPAL_NEGATIVE_X: AxisVector = FVector(-1.0, 0.0, 0.0); bWriteFacing = true; break;
		case EPAL_NEGATIVE_Y: AxisVector = FVector(0.0, -1.0, 0.0); bWriteFacing = true; break;
		case EPAL_NEGATIVE_Z: AxisVector = FVector(0.0, 0.0, -1.0); bWriteFacing = true; break;
		case EPAL_ROTATE_X: AxisVector = FVector(1.0, 0.0, 0.0); bWriteAlignment = true; break;
		case EPAL_ROTATE_Y: AxisVector = FVector(0.0, 1.0, 0.0); bWriteAlignment = true; break;
		case EPAL_ROTATE_Z: AxisVector = FVector(0.0, 0.0, 1.0); bWriteAlignment = true; break;
		case EPAL_NONE:
			// No axis lock: nothing to convert (not an error).
			return;
		default:
			Args.EmitterContext->Log(TEXT("Encountered invalid particle axis lock when converting cascade lock axis module!"), ENiagaraMessageSeverity::Error);
			return;
		}

		UCascadeConvScriptContext* FacingScript = Args.EmitterContext->FindOrAddModuleScript(
			TEXT("SpriteFacingAndAlignment"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SpriteFacingAndAlignment)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);

		SpriteProps->Alignment = ENiagaraSpriteAlignment::Automatic;
		SpriteProps->FacingMode = ENiagaraSpriteFacingMode::Automatic;

		FacingScript->SetParameter(TEXT("WriteFacing"), CreateScriptInputBool(bWriteFacing));
		FacingScript->SetParameter(TEXT("WriteAlignment"), CreateScriptInputBool(bWriteAlignment));
		if (bWriteFacing)
		{
			FacingScript->SetParameter(TEXT("Sprite Facing"), CreateScriptInputVector(AxisVector));
		}
		if (bWriteAlignment)
		{
			FacingScript->SetParameter(TEXT("Sprite Alignment"), CreateScriptInputVector(AxisVector));
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAxisLockConverter()
{
	return MakeUnique<FCascadeAxisLockConverter>();
}

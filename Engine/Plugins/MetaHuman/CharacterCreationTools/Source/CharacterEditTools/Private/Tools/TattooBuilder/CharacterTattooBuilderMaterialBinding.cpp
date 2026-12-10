// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CharacterTattooBuilderMaterialBinding.h"

#include "CharacterEditToolsLog.h"
#include "Engine/Texture.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/GarbageCollection.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"

namespace UE::CharacterEditTools::Tattoo::Private
{
	bool HasTextureParameter(TNotNull<const UMaterialInstanceDynamic*> InMaterial, FName InName)
	{
		UTexture* Value = nullptr;
		return InMaterial->GetTextureParameterValue(FHashedMaterialParameterInfo(InName), Value);
	}

	bool HasScalarParameter(TNotNull<const UMaterialInstanceDynamic*> InMaterial, FName InName)
	{
		float Value = 0.f;
		return InMaterial->GetScalarParameterValue(FHashedMaterialParameterInfo(InName), Value);
	}

	/** Writes InValue when the material has the parameter; otherwise records it as missing. Null values are skipped. */
	void SetTexture(TNotNull<UMaterialInstanceDynamic*> InMaterial, FName InName, UTexture* InValue, TArray<FName>& OutMissing)
	{
		if (InName.IsNone())
		{
			return;
		}
		if (!HasTextureParameter(InMaterial, InName))
		{
			OutMissing.Add(InName);
			return;
		}
		if (InValue)
		{
			InMaterial->SetTextureParameterValue(InName, InValue);
		}
	}

	void SetScalars(TNotNull<UMaterialInstanceDynamic*> InMaterial, const TMap<FName, float>& InScalars, TArray<FName>* OutMissing)
	{
		for (const TPair<FName, float>& Scalar : InScalars)
		{
			if (!HasScalarParameter(InMaterial, Scalar.Key))
			{
				if (OutMissing)
				{
					OutMissing->Add(Scalar.Key);
				}
				continue;
			}
			InMaterial->SetScalarParameterValue(Scalar.Key, Scalar.Value);
		}
	}

	/**
	 * Removes an override that has no parent value or fallback, so the MID stops referencing the tool's render target. Only the
	 * global parameter BindSurface wrote (SetTextureParameterValue by name) is removed; layer parameters sharing the name stay.
	 */
	void RemoveTextureParameterOverride(TNotNull<UMaterialInstanceDynamic*> InMaterial, FName InName)
	{
		const FMaterialParameterInfo GlobalInfo(InName);
		InMaterial->TextureParameterValues.RemoveAll([&GlobalInfo](const FTextureParameterValue& Parameter)
		{
			return Parameter.ParameterInfo == GlobalInfo;
		});
	}

	/**
	 * Gives a texture parameter BindSurface wrote the parent chain's value back, so the MID shows (and references) what it
	 * did before the tool bound it. UMaterialInstance ignores a null value (the override would keep the tool's render
	 * target), so a parent without a value gets InFallback (the binding's ClearTexture, else the engine's black texture).
	 * When no fallback is available, the override is removed instead. Parameters the MID lacks are skipped.
	 */
	void RestoreParentTexture(TNotNull<UMaterialInstanceDynamic*> InMaterial, FName InName, UTexture* InFallback)
	{
		if (InName.IsNone() || !HasTextureParameter(InMaterial, InName))
		{
			return;
		}
		UTexture* Value = nullptr;
		if (const UMaterialInterface* Parent = InMaterial->Parent.Get())
		{
			Parent->GetTextureParameterValue(FHashedMaterialParameterInfo(InName), Value);
		}
		if (!Value)
		{
			UE_LOGF(LogCharacterEditTools, Verbose, "Tattoo builder: the parent of '%ls' has no value for '%ls'; unbinding sets '%ls'",
				*InMaterial->GetPathName(), *InName.ToString(), *GetPathNameSafe(InFallback));
			Value = InFallback;
		}
		if (Value)
		{
			InMaterial->SetTextureParameterValue(InName, Value);
		}
		else
		{
			RemoveTextureParameterOverride(InMaterial, InName);
		}
	}

	/** The parent chain's value of a scalar parameter the MID has. */
	void RestoreParentScalar(TNotNull<UMaterialInstanceDynamic*> InMaterial, FName InName)
	{
		float Value = 0.f;
		const UMaterialInterface* Parent = InMaterial->Parent.Get();
		if (!InName.IsNone() && HasScalarParameter(InMaterial, InName) && Parent && Parent->GetScalarParameterValue(FHashedMaterialParameterInfo(InName), Value))
		{
			InMaterial->SetScalarParameterValue(InName, Value);
		}
	}
}

namespace UE::CharacterEditTools::Tattoo
{
	void BindSurface(TConstArrayView<UMaterialInstanceDynamic*> InMaterials, const FCharacterTattooBuilderSurfaceOutput& InOutput,
		const FCharacterTattooBuilderMaterialBinding& InBinding, TSet<FString>& InOutLoggedMaterials)
	{
		using namespace Private;

		UTexture* ClearTexture = InBinding.ClearTexture.LoadSynchronous();
		if (!InOutput.bHasContent && !ClearTexture)
		{
			// A null texture write is ignored by a MID, so use black rather than leave the prior coverage map bound.
			ClearTexture = LoadObject<UTexture>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
		}
		for (UMaterialInstanceDynamic* Material : InMaterials)
		{
			if (!IsValid(Material))
			{
				continue;
			}

			TArray<FName> Missing;
			SetTexture(Material, InBinding.ColorTextureParameter, InOutput.Color, Missing);
			SetTexture(Material, InBinding.AlphaTextureParameter, InOutput.bHasContent ? ImplicitConv<UTexture*>(InOutput.Alpha.Get()) : ClearTexture, Missing);
			for (const TPair<FName, TSoftObjectPtr<UTexture>>& Constant : InBinding.ConstantTextures)
			{
				SetTexture(Material, Constant.Key, Constant.Value.LoadSynchronous(), Missing);
			}
			const TMap<FName, float>& CurrentScalars = InOutput.bHasContent ? InBinding.ScalarsWhenActive : InBinding.ScalarsWhenInactive;
			const TMap<FName, float>& PreviousStateScalars = InOutput.bHasContent ? InBinding.ScalarsWhenInactive : InBinding.ScalarsWhenActive;
			for (const TPair<FName, float>& PreviousStateScalar : PreviousStateScalars)
			{
				if (!CurrentScalars.Contains(PreviousStateScalar.Key))
				{
					RestoreParentScalar(Material, PreviousStateScalar.Key);
				}
			}
			SetScalars(Material, CurrentScalars, &Missing);

			if (!Missing.IsEmpty())
			{
				bool bAlreadyLogged = false;
				InOutLoggedMaterials.Add(Material->GetPathName(), &bAlreadyLogged);
				if (!bAlreadyLogged)
				{
					UE_LOGF(LogCharacterEditTools, Verbose, "Tattoo builder: material '%ls' of surface '%ls' lacks the tattoo parameter(s) %ls; they are not bound",
						*Material->GetPathName(), *InOutput.Surface.ToString(),
						*FString::JoinBy(Missing, TEXT(", "), [](const FName InName) { return InName.ToString(); }));
				}
			}
		}
	}

	void UnbindSurface(TConstArrayView<UMaterialInstanceDynamic*> InMaterials, const FCharacterTattooBuilderMaterialBinding& InBinding)
	{
		using namespace Private;

		// BindSurface loaded ClearTexture; nothing is loaded here while garbage is collected.
		UTexture* Fallback = InBinding.ClearTexture.Get();
		if (!Fallback && !InMaterials.IsEmpty() && !IsGarbageCollecting())
		{
			Fallback = InBinding.ClearTexture.LoadSynchronous();
			if (!Fallback)
			{
				Fallback = LoadObject<UTexture>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
			}
		}

		for (UMaterialInstanceDynamic* Material : InMaterials)
		{
			if (!IsValid(Material))
			{
				continue;
			}

			// Every texture BindSurface writes: the outputs (or ClearTexture) and the constant textures.
			RestoreParentTexture(Material, InBinding.ColorTextureParameter, Fallback);
			RestoreParentTexture(Material, InBinding.AlphaTextureParameter, Fallback);
			for (const TPair<FName, TSoftObjectPtr<UTexture>>& Constant : InBinding.ConstantTextures)
			{
				RestoreParentTexture(Material, Constant.Key, Fallback);
			}

			// The scalars get the inactive binding ("Shutdown unbinds and applies the inactive scalars"), the
			// config's "tattoo branch off" state. A scalar only the active binding writes goes back to the parent's value,
			// so an unbound MID never keeps an active value.
			for (const TPair<FName, float>& Scalar : InBinding.ScalarsWhenActive)
			{
				if (!InBinding.ScalarsWhenInactive.Contains(Scalar.Key))
				{
					RestoreParentScalar(Material, Scalar.Key);
				}
			}
			SetScalars(Material, InBinding.ScalarsWhenInactive, nullptr);
		}
	}
}

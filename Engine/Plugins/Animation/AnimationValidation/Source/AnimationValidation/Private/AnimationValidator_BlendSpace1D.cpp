// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidator_BlendSpace1D.h"

#include "AnimationValidationRule.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendSpace1D.h"
#include "BlendSpace1D.catalogue.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimationValidator_BlendSpace1D)

#define LOCTEXT_NAMESPACE "AnimationValidator_BlendSpace1D"

using namespace UE::AnimationValidation;
using namespace UE::AnimationValidation::Rules;

void UAnimationValidator_BlendSpace1D::ValidateSettingsFor1D(const UBlendSpace1D& BlendSpace, UAnimationValidatorBase& Validator)
{
	if (BlendSpace.AxisToScaleAnimation != BSA_None)
	{
		Report(Validator, BlendSpace, BlendSpace1D_0001, LOCTEXT("AxisToScaleOn1D", "Axis To Scale Animation is set on a 1D blend space, which only reads Scale Animation; the setting has no effect."));
	}

	// Compare the setting with its class default so subclasses keep their own valid value.
	const UBlendSpace* Defaults = GetDefault<UBlendSpace>(BlendSpace.GetClass());
	if (BlendSpace.PreferredTriangulationDirection != Defaults->PreferredTriangulationDirection)
	{
		Report(Validator, BlendSpace, BlendSpace1D_0001, LOCTEXT("TriangulationDirectionOn1D", "Preferred Triangulation Direction is set on a 1D blend space, which never triangulates; the setting has no effect."));
	}
}

const UClass* UAnimationValidator_BlendSpace1D::GetValidatedClass() const
{
	return UBlendSpace1D::StaticClass();
}

void UAnimationValidator_BlendSpace1D::ValidateAnimationAsset(UObject& InAsset, FDataValidationContext& InContext)
{
	Super::ValidateAnimationAsset(InAsset, InContext);

	ValidateSettingsFor1D(*CastChecked<UBlendSpace1D>(&InAsset), *this);
}

#undef LOCTEXT_NAMESPACE

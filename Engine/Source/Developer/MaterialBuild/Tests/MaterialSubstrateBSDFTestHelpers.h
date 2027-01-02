// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "MaterialShared.h"
#include "MaterialSubstrateExpressionTestTypes.h"
#include "MaterialTranslationTestHelpers.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/Translation/MaterialEmitter.h"
#include "Materials/Translation/MaterialSubstrateBSDF.h"
#include "MIR/MIRValues.h"
#include "Misc/ScopeExit.h"
#include "TestHarness.h"

namespace UE::MaterialBuild::Tests::Translation
{

using FInspectBSDF = TFunctionRef<void(FMaterialEmitter& Em, const FSubstrateBSDFExtern& BSDF, TConstArrayView<MIR::FValue*> Arguments)>;

// Translates the material with Expression as its front material and calls Inspect with the BSDF the expression emitted.
// Substrate is off, so the translation doesn't read the front material: a probe connected to a customized UV reads it. Every
// domain and shading model has those, and no expression here reads them from the root node, which would be a loop.
inline void InspectBSDF(UMaterial& Material, UMaterialExpression* Expression, FInspectBSDF Inspect,
	UMaterialInstance* Instance = nullptr, EMaterialShaderMapUsage::Type Usage = EMaterialShaderMapUsage::Default, bool bPreview = false)
{
	Material.GetEditorOnlyData()->FrontMaterial.Connect(0, Expression);

	int32 NumInspected = 0;
	UMaterialBuildTestProbeExpression* Probe = AddExpression<UMaterialBuildTestProbeExpression>(Material);
	Probe->Input.Connect(0, Expression);
	Probe->Inspect = [&NumInspected, Inspect](FMaterialEmitter& Em, MIR::FValueRef Value)
	{
		if (const FSubstrateBSDFExtern* BSDF = Value.IsValid() ? Value->AsExternDefinition<FSubstrateBSDFExtern>() : nullptr)
		{
			++NumInspected;
			Inspect(Em, *BSDF, Value->As<MIR::FExtern>()->GetArguments());
		}
	};
	// The probe outlives this call in the material, and what it captures doesn't.
	ON_SCOPE_EXIT { Probe->Inspect.Reset(); };
	Material.NumCustomizedUVs = 1;
	Material.GetEditorOnlyData()->CustomizedUVs[0].Connect(0, Probe);

	const FTranslation Translation = Translate(Material, Instance, Usage, bPreview ? Probe : nullptr);
	INFO(Translation.AllErrors());
	// Water and thin translucency need an output node, which Material lacks. The translator looks for it after it emitted the BSDF.
	for (const FString& Error : Translation.Errors)
	{
		CHECK(((Material.GetShadingModels().HasShadingModel(MSM_SingleLayerWater) && Error.Contains(TEXT("SingleLayerWater materials")))
			|| (Material.GetShadingModels().HasShadingModel(MSM_ThinTranslucent) && Error.Contains(TEXT("ThinTranslucent materials")))));
	}
	REQUIRE(NumInspected == 1);
}

} // namespace UE::MaterialBuild::Tests::Translation

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

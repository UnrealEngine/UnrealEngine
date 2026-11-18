// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialTranslatorProfile.h"
#include "MIR/MIRModule.h"
#include "RHIShaderPlatform.h"
#include "StaticParameterSet.h"
#include "Templates/Function.h"
#include "UObject/StrongObjectPtr.h"

class FMaterialEmitter;
struct FMaterialInsights;

// Helpers for tests that build a material expression graph by hand, translate it with the MIR translator and check
// the module or the HLSL it generates.
namespace UE::MaterialTranslationTests
{
	// Returns a new transient material, translated with the given profile.
	TStrongObjectPtr<UMaterial> NewTestMaterial(EMaterialTranslatorProfile Profile = EMaterialTranslatorProfile::Compatibility);

	// Adds a new expression of the given type to the graph of a material or a material function.
	template<typename ExpressionType>
	ExpressionType* AddExpression(UMaterial& Material)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(&Material);
		Material.GetExpressionCollection().AddExpression(Expression);
		Expression->Material = &Material;
		return Expression;
	}

	template<typename ExpressionType>
	ExpressionType* AddExpression(UMaterialFunction& Function)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(&Function);
		Function.GetExpressionCollection().AddExpression(Expression);
		Expression->Function = &Function;
		return Expression;
	}

	// Adds a custom output expression to the material that calls BuildFunction when built, letting a test emit values no
	// material expression emits, such as tuples.
	void AddTestOutput(UMaterial& Material, TFunction<void(FMaterialEmitter&)> BuildFunction);

	// The MIR translation of a material at high quality, without the translation DDC, and its HLSL lowering on request.
	struct FTranslation
	{
		explicit FTranslation(EShaderPlatform InShaderPlatform = GMaxRHIShaderPlatform)
			: ShaderPlatform(InShaderPlatform)
		{
		}

		UE_NONCOPYABLE(FTranslation);

		// The shader platform translated for.
		const EShaderPlatform ShaderPlatform;

		// Optional settings, read by Translate.
		UMaterialExpression* PreviewExpression = nullptr;
		FMaterialInsights* Insights = nullptr;

		// The translated material, kept alive as long as Resource refers to it.
		TStrongObjectPtr<UMaterialInterface> MaterialInterface;

		FMaterialResource Resource;
		FStaticParameterSet StaticParameters;
		MIR::FModule Module;

		// Set when the translation succeeds.
		FMaterialCompilationOutput CompilationOutput;

		// The errors of a failed translation as the material editor shows them, and the expression each is attributed to,
		// null if none.
		TArray<FString> Errors;
		TArray<TObjectPtr<UMaterialExpression>> ErrorExpressions;

		// The HLSL snippets TranslateToHLSL substitutes into the material template, keyed by template parameter name (for
		// instance "calc_pixel_material_inputs_other_inputs").
		TMap<FString, FString> ShaderParameters;

		// Translates the material with TranslateMaterialToMIR. Returns whether the translation succeeded, Errors is never
		// empty otherwise.
		bool Translate(UMaterialInterface& Material);

		// Translates, reporting a failure as a test error.
		bool TranslateOrError(FAutomationTestBase& Test, UMaterialInterface& Material);

		// Lowers the translated module to HLSL into ShaderParameters, and returns the snippets concatenated, one per line.
		FString TranslateToHLSL();

		// Returns whether an error contains Text.
		bool HasError(const TCHAR* Text) const;
	};

	// Checks that the template parameter Name the HLSL lowering generated is exactly Expected, reporting the actual value
	// on mismatch. Returns whether it is.
	bool TestShaderParameter(FAutomationTestBase& Test, const FTranslation& Translation, const TCHAR* Name, const TCHAR* Expected);
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

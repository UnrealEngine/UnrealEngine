// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "MaterialEditor.h"
#include "MaterialEditorSubsystem.h"
#include "UObject/ObjectPtr.h"

class UMaterialExpression;
class UMaterialInterface;

/** Evaluation of one expression in UV space, behind UMaterialEditorSubsystem::EvaluateExpressionAsync. */
namespace UE::MaterialEditor::Evaluation
{
	/**
	 * The Material Editor's node preview of one expression output, compiled with the static permutation of
	 * InShaderMapOwner (a material instance's static switches and layers), drawn with InMaterial's parameter values and
	 * then InOverrides, and written raw: linear and unclamped.
	 */
	class FMaterialEvaluationResource : public FMatExpressionPreview
	{
	public:
		FMaterialEvaluationResource(UMaterialInterface* InMaterial, UMaterialInterface* InShaderMapOwner, EMaterialQualityLevel::Type InQualityLevel, UMaterialExpression* InExpression, int32 InOutputIndex, const FMaterialParameterOverrides& InOverrides);

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual bool IsMaterialGraphPreviewLinear() const override { return true; }
		/** The base pass otherwise clamps a negative emissive value, which the evaluation must keep. */
		virtual bool AllowNegativeEmissiveColor() const override { return true; }
		virtual void GetStaticParameterSet(FStaticParameterSet& OutSet) const override;
		virtual bool GetParameterValue(EMaterialParameterType Type, const FHashedMaterialParameterInfo& ParameterInfo, FMaterialParameterValue& OutValue, const FMaterialRenderContext& Context) const override;
		virtual UMaterialInterface* GetMaterialInterface() const override;

		/**
		 * Streams the textures the graph references, draws the compiled preview on a Size x Size tile spanning UV 0-1 at
		 * Time, and writes ExrPath (RGBA float32, uncompressed, linear) and the PNG beside it (8-bit sRGB). Alpha is written
		 * as 1. Returns false, with the reason in OutError, if the textures do not finish streaming, or the draw or a file
		 * fails.
		 */
		bool RenderToFiles(int32 Size, float Time, const FString& ExrPath, FString& OutError);

	private:
		TObjectPtr<UMaterialInterface> Material;
		TObjectPtr<UMaterialInterface> ShaderMapOwner;
		/** Material's own render proxy, made for it if it had none; read on the rendering thread while the preview draws. */
		const FMaterialRenderProxy* MaterialProxy = nullptr;
		FMaterialParameterOverrides Overrides;
	};
}

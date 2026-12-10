// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Materials/MaterialExpressionUMSL.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "MaterialUMSLToolset.generated.h"

/**
 * Edits UMSL material expressions: their code, inputs, outputs, parameters and material cache tags. The other edits of
 * materials, e.g. adding the expression and recompiling, are the tools of MaterialToolset.
 */
UCLASS(BlueprintType)
class UMaterialUMSLToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Returns the UMSL code of a UMSL expression.
	 *
	 * UMSL expressions (class MaterialExpressionUMSL, added with AddExpression of MaterialToolset) compute their outputs with UMSL
	 * code.
	 * @param Expression The UMSL expression to query.
	 * @return The UMSL code.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MaterialUMSLToolset")
	static FString GetUMSLCode(UMaterialExpressionUMSL* Expression);

	/**
	 * Replaces the UMSL code of a UMSL expression.
	 *
	 * Note: triggers no recompile - call Recompile of MaterialToolset afterwards to build the material. Recompile reports UMSL errors with
	 * their line and column, e.g. "at 3:17: Unknown identifier 'Colour'.".
	 * @param Expression The UMSL expression to modify.
	 * @param Code The new UMSL code.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MaterialUMSLToolset")
	static void SetUMSLCode(UMaterialExpressionUMSL* Expression, const FString& Code);

	/**
	 * Adds an input pin to a UMSL expression, after the others. The code reads its value by its name, or as in[i].
	 *
	 * Note: triggers no recompile - call Recompile afterwards.
	 * @param Expression The UMSL expression to modify.
	 * @param Name The name of the input, or empty for an input the code reads as in[i] only.
	 * @param Type The type of the input: Unknown takes the type of the value connected.
	 * @return The index of the input.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MaterialUMSLToolset")
	static int32 AddUMSLInput(UMaterialExpressionUMSL* Expression, const FString& Name, EMaterialExpressionUMSLType Type);

	/**
	 * Renames an input pin of a UMSL expression and declares its type. The pin stays connected. Renaming it does
	 * not rename its uses in the code.
	 *
	 * Note: triggers no recompile - call Recompile afterwards.
	 * @param Expression The UMSL expression to modify.
	 * @param Index The index of the input, as in[i] reads it.
	 * @param Name The new name of the input, or empty for an input the code reads as in[i] only.
	 * @param Type The type of the input: Unknown takes the type of the value connected.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MaterialUMSLToolset")
	static void SetUMSLInput(UMaterialExpressionUMSL* Expression, int32 Index, const FString& Name, EMaterialExpressionUMSLType Type);

	/**
	 * Removes an input pin from a UMSL expression, disconnecting it.
	 *
	 * Note: triggers no recompile - call Recompile afterwards.
	 * @param Expression The UMSL expression to modify.
	 * @param Index The index of the input, as in[i] reads it.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MaterialUMSLToolset")
	static void RemoveUMSLInput(UMaterialExpressionUMSL* Expression, int32 Index);

	/**
	 * Sets the number of output pins of a UMSL expression. The code assigns output i as out[i], or as out alone
	 * when there is a single one.
	 *
	 * Note: triggers no recompile - call Recompile afterwards.
	 * @param Expression The UMSL expression to modify.
	 * @param NumOutputs The number of outputs, at least 1.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MaterialUMSLToolset")
	static void SetUMSLNumOutputs(UMaterialExpressionUMSL* Expression, int32 NumOutputs);

	/**
	 * Returns the material parameters of a UMSL expression, in the order material instances list them. The code
	 * reads the value of each parameter by its name.
	 * @param Expression The UMSL expression to query.
	 * @return The parameters.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MaterialUMSLToolset")
	static TArray<FMaterialExpressionUMSLParameter> GetUMSLParameters(UMaterialExpressionUMSL* Expression);

	/**
	 * Adds a parameter to a UMSL expression, or replaces the parameter with the same Name.
	 *
	 * Name is the identifier the UMSL code reads the value by, and the name of the material parameter MaterialInstances
	 * override. Type chooses the material parameter and what the code reads, and each field of the parameter applies to
	 * the types its description names.
	 *
	 * A texture parameter whose SamplerType doesn't suit its texture takes the one of the texture. The parameters of a
	 * Group are kept together, a parameter joining a group going after its other parameters.
	 *
	 * Note: triggers no recompile - call Recompile afterwards.
	 * @param Expression The UMSL expression to modify.
	 * @param Parameter The parameter to add or replace.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MaterialUMSLToolset")
	static void SetUMSLParameter(UMaterialExpressionUMSL* Expression, const FMaterialExpressionUMSLParameter& Parameter);

	/**
	 * Renames a parameter of a UMSL expression, not its uses in the code.
	 *
	 * Note: triggers no recompile - call Recompile afterwards.
	 * @param Expression The UMSL expression to modify.
	 * @param OldName The current name of the parameter.
	 * @param NewName The new name of the parameter.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MaterialUMSLToolset")
	static void RenameUMSLParameter(UMaterialExpressionUMSL* Expression, const FString& OldName, const FString& NewName);

	/**
	 * Moves a parameter of a UMSL expression to a new position in its parameter list, which is the order material
	 * instances list it in. The parameters of a group are kept together, so a parameter only moves within its group,
	 * or between groups when it has none.
	 *
	 * Note: triggers no recompile - call Recompile afterwards.
	 * @param Expression The UMSL expression to modify.
	 * @param Name The name of the parameter to move.
	 * @param NewIndex The new index of the parameter in the list.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MaterialUMSLToolset")
	static void MoveUMSLParameter(UMaterialExpressionUMSL* Expression, const FString& Name, int32 NewIndex);

	/**
	 * Moves the parameters of a group of a UMSL expression together, so the first is at NewIndex in its parameter
	 * list, between the other groups.
	 *
	 * Note: triggers no recompile - call Recompile afterwards.
	 * @param Expression The UMSL expression to modify.
	 * @param Group The name of the group to move.
	 * @param NewIndex The new index of the first parameter of the group, among the parameters of the other groups.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MaterialUMSLToolset")
	static void MoveUMSLParameterGroup(UMaterialExpressionUMSL* Expression, const FString& Group, int32 NewIndex);

	/**
	 * Removes a parameter from a UMSL expression.
	 *
	 * Note: triggers no recompile - call Recompile afterwards.
	 * @param Expression The UMSL expression to modify.
	 * @param Name The name of the parameter to remove.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MaterialUMSLToolset")
	static void DeleteUMSLParameter(UMaterialExpressionUMSL* Expression, const FString& Name);

	/**
	 * Returns the material cache tags of a UMSL expression, which its code samples material caches with.
	 * @param Expression The UMSL expression to read.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MaterialUMSLToolset")
	static TArray<FMaterialExpressionUMSLMaterialCacheTag> GetUMSLMaterialCacheTags(UMaterialExpressionUMSL* Expression);

	/**
	 * Adds a material cache tag to a UMSL expression, or replaces the tag with the same Name. The code samples the
	 * caches of the tag by Name. Name follows the rules of parameter names. Tag is a MaterialCacheVirtualTextureTag asset, whose attributes the samples
	 * read, or null for the default attributes.
	 *
	 * Note: triggers no recompile - call Recompile afterwards.
	 * @param Expression The UMSL expression to modify.
	 * @param Tag The tag to add or replace.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MaterialUMSLToolset")
	static void SetUMSLMaterialCacheTag(UMaterialExpressionUMSL* Expression, const FMaterialExpressionUMSLMaterialCacheTag& Tag);

	/**
	 * Removes a material cache tag from a UMSL expression.
	 *
	 * Note: triggers no recompile - call Recompile afterwards.
	 * @param Expression The UMSL expression to modify.
	 * @param Name The name of the tag to remove.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "MaterialUMSLToolset")
	static void DeleteUMSLMaterialCacheTag(UMaterialExpressionUMSL* Expression, const FString& Name);

private:
	/**
	 * Makes Edit, an edit of Expression made with UE::MaterialUMSLEditing returning its error: raises the error if it failed,
	 * otherwise refreshes the open editor of its material or function like the edits of MaterialToolset, if it changed
	 * something.
	 */
	static void FinishUMSLEdit(UMaterialExpressionUMSL* Expression, TFunctionRef<FString()> Edit);
};

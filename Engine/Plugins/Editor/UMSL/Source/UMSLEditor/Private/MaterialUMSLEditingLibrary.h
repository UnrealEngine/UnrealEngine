// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "Materials/MaterialExpressionUMSL.h"

#include "MaterialUMSLEditingLibrary.generated.h"

/**
 * The edits of UMaterialUMSLEditingLibrary for native callers that report failures themselves, e.g. the material
 * editor, which shows them next to what was edited. Each makes the edit of the library function of its name, and
 * returns why it failed, or an empty string, instead of raising a script error.
 */
namespace UE::MaterialUMSLEditing
{
	FString SetCode(UMaterialExpressionUMSL* Expression, const FString& Code);
	FString SetCodeVisibleOnNode(UMaterialExpressionUMSL* Expression, bool bVisible);

	/** OutIndex, if set, is given the index of the input added. */
	FString AddInput(UMaterialExpressionUMSL* Expression, FName Name, EMaterialExpressionUMSLType Type, int32* OutIndex = nullptr);
	FString SetInput(UMaterialExpressionUMSL* Expression, int32 Index, FName Name, EMaterialExpressionUMSLType Type);
	FString RemoveInput(UMaterialExpressionUMSL* Expression, int32 Index);
	FString SetNumOutputs(UMaterialExpressionUMSL* Expression, int32 NumOutputs);

	FString AddParameter(UMaterialExpressionUMSL* Expression, const FMaterialExpressionUMSLParameter& Parameter);
	FString SetParameter(UMaterialExpressionUMSL* Expression, FName Name, const FMaterialExpressionUMSLParameter& Parameter);
	FString RemoveParameter(UMaterialExpressionUMSL* Expression, FName Name);
	FString MoveParameter(UMaterialExpressionUMSL* Expression, FName Name, int32 NewIndex);
	FString RenameParameterGroup(UMaterialExpressionUMSL* Expression, FName Group, FName NewGroup);
	FString MoveParameterGroup(UMaterialExpressionUMSL* Expression, FName Group, int32 NewIndex);

	FString SetMaterialCacheTag(UMaterialExpressionUMSL* Expression, const FMaterialExpressionUMSLMaterialCacheTag& Tag);
	FString RenameMaterialCacheTag(UMaterialExpressionUMSL* Expression, FName OldName, FName NewName);
	FString RemoveMaterialCacheTag(UMaterialExpressionUMSL* Expression, FName Name);
}

/**
 * Edits UMSL expressions: their code, inputs, outputs, parameters and material cache tags. The material editor makes
 * its edits through UE::MaterialUMSLEditing, like these functions, so scripts can do whatever a user can.
 *
 * Each edit is validated and undoable. An edit that fails changes nothing, returns false and raises a script error
 * saying why. An edit of an expression shown in a material editor updates the editor and its preview. Like the edits of
 * UMaterialEditingLibrary, an edit of an expression of an asset neither compiles the asset nor refreshes the editors
 * that have it open: recompile it after the edits, e.g. with RecompileMaterial.
 */
UCLASS()
class UMaterialUMSLEditingLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Returns the UMSL code of Expression. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static FString GetCode(const UMaterialExpressionUMSL* Expression);

	/**
	 * Replaces the UMSL code of Expression, its lines ended by a line feed. Errors in the code are reported when the
	 * material compiles.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool SetCode(UMaterialExpressionUMSL* Expression, const FString& Code);

	/** Returns whether the node of Expression shows the code in the material graph. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool IsCodeVisibleOnNode(const UMaterialExpressionUMSL* Expression);

	/** Shows or hides the code on the node of Expression in the material graph. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool SetCodeVisibleOnNode(UMaterialExpressionUMSL* Expression, bool bVisible);

	/** Returns the input pins of Expression, in order: the code reads input i by its name, or as in[i]. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static TArray<FMaterialExpressionUMSLInput> GetInputs(const UMaterialExpressionUMSL* Expression);

	/**
	 * Adds an input pin to Expression, after the others. Name may be None, for an input the code reads as in[i] only.
	 * Type Unknown takes the type of the value connected. Returns the index of the input, or INDEX_NONE on failure.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static int32 AddInput(UMaterialExpressionUMSL* Expression, FName Name, EMaterialExpressionUMSLType Type);

	/** Renames the input pin at Index of Expression to Name, and declares it of Type. It stays connected. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool SetInput(UMaterialExpressionUMSL* Expression, int32 Index, FName Name, EMaterialExpressionUMSLType Type);

	/** Removes the input pin at Index from Expression, disconnecting it. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool RemoveInput(UMaterialExpressionUMSL* Expression, int32 Index);

	/** Sets the number of output pins of Expression, at least 1. The code assigns output i as out[i], or as out alone. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool SetNumOutputs(UMaterialExpressionUMSL* Expression, int32 NumOutputs);

	/** Returns the material parameters of Expression, in the order material instances list them. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static TArray<FMaterialExpressionUMSLParameter> GetParameters(const UMaterialExpressionUMSL* Expression);

	/**
	 * Adds Parameter to Expression, after the other parameters of its group, or after all of them if it has no group.
	 * Its name must be an identifier the code can read, used by no input, tag nor other parameter, its default asset
	 * must be of its type, its curve must be in its atlas, and its custom primitive data must be in range (see
	 * UMaterialExpressionUMSL::ValidateParameter). A texture parameter whose sampler type doesn't suit its texture
	 * takes the one of the texture, and the default mesh paint texture flag, of Texture2D parameters, is cleared on the
	 * other textures of the material when set.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool AddParameter(UMaterialExpressionUMSL* Expression, const FMaterialExpressionUMSLParameter& Parameter);

	/**
	 * Replaces the parameter named Name with Parameter, validated and completed like by AddParameter, which may rename
	 * it, or change its type, default value or group. Renaming it doesn't change the code: update its uses of the
	 * parameter with SetCode. A parameter changing group moves after the other parameters of its new group or, when no
	 * other parameter is in its new group, after the parameters of its former group.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool SetParameter(UMaterialExpressionUMSL* Expression, FName Name, const FMaterialExpressionUMSLParameter& Parameter);

	/** Removes the parameter named Name from Expression. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool RemoveParameter(UMaterialExpressionUMSL* Expression, FName Name);

	/**
	 * Moves the parameter named Name to NewIndex in the parameters of Expression. The parameters of a group stay
	 * contiguous, so a parameter only moves within its group, or between groups when it has none.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool MoveParameter(UMaterialExpressionUMSL* Expression, FName Name, int32 NewIndex);

	/** Moves the parameters of group Group to group NewGroup, merging them with its parameters, or ungroups them if NewGroup is None. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool RenameParameterGroup(UMaterialExpressionUMSL* Expression, FName Group, FName NewGroup);

	/** Moves the parameters of group Group so the first is at NewIndex in the parameters of Expression, between the other groups. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool MoveParameterGroup(UMaterialExpressionUMSL* Expression, FName Group, int32 NewIndex);

	/** Returns the material cache tags of Expression, which the code samples caches with by their names. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static TArray<FMaterialExpressionUMSLMaterialCacheTag> GetMaterialCacheTags(const UMaterialExpressionUMSL* Expression);

	/**
	 * Adds the material cache tag Tag to Expression, or replaces the tag of the same name. Its name must be an identifier
	 * the code can read, used by no input nor parameter. A null tag asset stands for the default attributes.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool SetMaterialCacheTag(UMaterialExpressionUMSL* Expression, const FMaterialExpressionUMSLMaterialCacheTag& Tag);

	/**
	 * Renames the material cache tag named OldName of Expression to NewName, keeping its place. NewName must be an
	 * identifier the code can read, used by no input, parameter nor other tag.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool RenameMaterialCacheTag(UMaterialExpressionUMSL* Expression, FName OldName, FName NewName);

	/** Removes the material cache tag named Name from Expression. */
	UFUNCTION(meta = (PythonCallable), Category = "MaterialEditing|UMSL")
	static bool RemoveMaterialCacheTag(UMaterialExpressionUMSL* Expression, FName Name);
};


// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshBasicEditFunctions.h"
#include "MeshAttachedAttributeFunctions.generated.h"

#define UE_API GEOMETRYSCRIPTINGCORE_API

class UDynamicMesh;

UENUM(BlueprintType)
enum class EGeometryScriptAttachedAttributeValuesOutcome : uint8
{
	Success,
	NotFound,
	/** ComponentIndex is neither -1 nor a valid component index for the attribute */
	ComponentIndexOutOfRange,
	/** The Values list length does not match the attribute and the Target Mesh */
	ListSizeMismatch
};

/**
 * Functions to read and write the values of attached attributes, as created by AddAttachedAttribute.
 *
 * Values are indexed by vertex or triangle ID, depending on the attribute's ElementType. With bSkipGaps, values are
 * instead listed in order of the valid vertex or triangle IDs.
 *
 * Setting values never changes an attribute's ElementType or DataType; values are converted to its DataType.
 * A call that fails reports an error and its Outcome, leaves the mesh unchanged, and returns no values.
 */
UCLASS(MinimalAPI, meta = (ScriptName = "GeometryScript_AttachedAttributes"))
class UGeometryScriptLibrary_MeshAttachedAttributeFunctions : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:

	/** Get the ElementType, DataType, and Dimension (number of values per element) of an attached attribute. They are only set if Outcome is Found. */
	UFUNCTION(BlueprintCallable, Category = "GeometryScript|AttachedAttributes", meta = (ScriptMethod, ExpandEnumAsExecs = "Outcome"))
	static UE_API UPARAM(DisplayName = "Target Mesh") const UDynamicMesh*
	GetAttachedAttributeInfo(
		const UDynamicMesh* TargetMesh,
		FName AttributeName,
		EGeometryScriptAttributeElementType& ElementType,
		EGeometryScriptAttributeDataType& DataType,
		int32& Dimension,
		EGeometryScriptSearchOutcomePins& Outcome);

	/**
	 * Get the values of an attached attribute of any DataType. Bool values are 0 or 1.
	 * @param Values Set to Dimension consecutive values per element, or one value per element if ComponentIndex is not -1
	 * @param Dimension Set to the number of values per element, or 0 if the attribute was not found
	 * @param bSkipGaps Whether to skip invalid element IDs in a non-compact mesh. If false, their values are 0.
	 * @param bHasElementIDGaps Whether any values correspond to skipped elements. Only true if bSkipGaps is false and the mesh is non-compact.
	 * @param ComponentIndex If not -1, get only this component of each value
	 */
	UFUNCTION(BlueprintCallable, Category = "GeometryScript|AttachedAttributes", meta = (ScriptMethod, HidePin = "Debug"))
	static UE_API UPARAM(DisplayName = "Target Mesh") const UDynamicMesh*
	GetAttachedAttributeValues(const UDynamicMesh* TargetMesh, FName AttributeName, FGeometryScriptScalarList& Values, int32& Dimension,
		EGeometryScriptAttachedAttributeValuesOutcome& Outcome, bool bSkipGaps, bool& bHasElementIDGaps, int32 ComponentIndex = -1,
		UGeometryScriptDebug* Debug = nullptr);

	/**
	 * Set the values of an attached attribute of any DataType. Int32 values are truncated, and any nonzero value sets a Bool to true.
	 * @param Values Dimension consecutive values per element, or one value per element if ComponentIndex is not -1.
	 *	Must cover every element ID, or every valid element if bSkipGaps is true.
	 * @param ComponentIndex If not -1, set only this component of each value, leaving the other components unchanged
	 */
	UFUNCTION(BlueprintCallable, Category = "GeometryScript|AttachedAttributes", meta = (ScriptMethod, HidePin = "Debug"))
	static UE_API UPARAM(DisplayName = "Target Mesh") UDynamicMesh*
	SetAttachedAttributeValues(UDynamicMesh* TargetMesh, FName AttributeName, FGeometryScriptScalarList Values,
		EGeometryScriptAttachedAttributeValuesOutcome& Outcome, bool bSkipGaps, int32 ComponentIndex = -1,
		UGeometryScriptDebug* Debug = nullptr);
};

#undef UE_API

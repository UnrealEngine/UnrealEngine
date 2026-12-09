// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/PimplPtr.h"
#include "UObject/NameTypes.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class FProperty;
class FResetToDefaultOverride;
class IDetailChildrenBuilder;
class IDetailGroup;
class IDetailPropertyRow;
class IPropertyHandle;
class UCharacterMaterialEditConfig;
struct FCharacterMaterialEditTextureSelectionMapping;

/** Config-driven material controls and property-handle editing shared by details builders. */
class FCharacterMaterialEditParameterDetails
{
public:
	struct FMaterialParameterProperty
	{
		FName Path;
		TSharedPtr<IPropertyHandle> Handle;
	};

	/** Invoked during row creation. Returned reset delegates must not capture transient bag memory. */
	using FMakeUVReset = TFunction<FResetToDefaultOverride(const FMaterialParameterProperty&, const FMaterialParameterProperty&)>;

	/** Optional host defaults for the typed-state header and child rows. Delegates must resolve values through handles. */
	using FMakePropertyReset = TFunction<FResetToDefaultOverride(const TSharedRef<IPropertyHandle>&)>;

	UE_API FCharacterMaterialEditParameterDetails();
	UE_API ~FCharacterMaterialEditParameterDetails();

	/** Snapshot mappings and plan complete, eligible visible pairs before either host creates groups. */
	UE_API void Prepare(const UCharacterMaterialEditConfig* Config, const TArray<FMaterialParameterProperty>& VisibleLeaves);
	UE_API void Reset();
	UE_API bool IsMerged(FName Path) const;
	UE_API FName GetPairedPath(FName Path) const;

	/**
	 * Returns false for unmapped/invalid controls, leaving the host's ordinary row intact.
	 * UV reset defaults to resetting both handles. Optional UI-range clamping uses UIMin/UIMax (default 0..1).
	 */
	UE_API bool CustomizeRow(IDetailPropertyRow& Row, FName Path, const FMakeUVReset& MakeUVReset = {},
		bool bClampUVToUIRange = false) const;
	/**
	 * Adds a leaf struct value's rows through its registered row builder (see FCharacterMaterialEditLeafStructRowRegistry;
	 * texture synthesis inputs register through FCharacterTextureSynthesisInputsRowRegistry). Returns false for structs
	 * without a builder and for values the builder leaves on the ordinary path (e.g. unmapped ones).
	 */
	UE_API bool AddLeafStructRows(IDetailChildrenBuilder& ChildBuilder, IDetailGroup* ParentGroup,
		TSharedRef<IPropertyHandle> StateHandle, FName Path, const FMakePropertyReset& MakePropertyReset = {}) const;

	/** The config Prepare() read, so leaf struct row builders can find the mappings of their own kind; null before. */
	UE_API const UCharacterMaterialEditConfig* GetConfig() const;

	/** The prepared texture selection mapping that reads Path, or null. */
	UE_API const FCharacterMaterialEditTextureSelectionMapping* FindTextureSelectionMapping(FName Path) const;

	/** Matches tool struct descent, excluding leaf-value structs and static arrays. Does not descend into array/map/set properties. */
	UE_API static bool IsGroupingProperty(const FProperty* Property);
	UE_API static FName MakePath(FName ParentPath, const FProperty* Property);
	UE_API static void CollectVisibleParameterProperties(const TArray<TSharedPtr<IPropertyHandle>>& Properties, TArray<FMaterialParameterProperty>& OutLeaves,
		const TFunction<bool(FName)>& IsVisible = {}, FName ParentPath = NAME_None);
	UE_API static float ReadScalar(const TSharedPtr<IPropertyHandle>& Handle);
	UE_API static void WriteScalar(const TSharedPtr<IPropertyHandle>& Handle, float Value, bool bIsDragging);

private:
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};

#undef UE_API
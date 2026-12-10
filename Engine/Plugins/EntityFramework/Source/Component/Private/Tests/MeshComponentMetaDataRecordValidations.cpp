// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The record validations of the mesh component's entity metadata, which SceneGraph.EditorWorkflows.EntityMetaData.RecordValidations runs
// (RunRecordValidations): the record rules' drift check (property bundles of material wrappers included) and the visualization mapping's
// review checks. A friend of mesh_component, so the
// properties named here are checked at compile time. Compiled only with the automation tests.

#include "MetaData/Tests/MeshComponentMetaDataRecordValidations.h"
#include "MetaData/MeshComponentMetaData.h"
#include "MetaData/MeshComponentMetaDataInternal.h"

#if WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "MeshEntityComponent.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/MeshMaterialSlots.h"
#include "MetaData/Rules/EntityMetaDataPayloadMapping.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/MeshComponentMetaDataMaterialsInternal.h"
#include "MetaData/Tests/EntityMetaDataRecordValidations.h"
#include "UObject/UObjectIterator.h"

namespace verse
{
	/** The mesh component's record validations, a friend of the component (it names the component's private properties). */
	struct FMeshComponentMetaDataTestAccess
	{
		/**
		 * Source-side drift check for the mesh component's record rule: every property it would record, on every mesh and material class Verse
		 * has generated, can be held by a record. A new parameter type the record cannot hold then fails
		 * SceneGraph.EditorWorkflows.EntityMetaData.RecordValidations instead of silently dropping that override.
		 *
		 * Also fails for a material class with a field holding a property bundle (MaterialReflectionMirror::GetPropertyBundleFields): the
		 * runtime sets the bundle's members on the MID, and a record holds none of them (KEB_MaterialBundleMembersNotRecorded). The mesh
		 * materials reader reads Unavailable for such a slot, so no wrong value is read; the failure says that content now uses bundles, which
		 * the record would have to hold.
		 */
		static void ValidateRecordRules(TArray<FString>& OutErrors)
		{
			// The visibility is recorded by name, outside any mapping, so nothing else checks it.
			const FName VisibilityProperty = GET_MEMBER_NAME_CHECKED(mesh_component, VisibleInternal);
			const FProperty* Visibility = UE::EntityMetaData::Rules::FindPropertyByVerseName(*mesh_component::StaticClass(), VisibilityProperty);
			if (Visibility == nullptr || !UE::EntityMetaData::Generated::CanHoldProperty(*mesh_component::StaticClass(), *Visibility))
			{
				OutErrors.Add(FString::Printf(TEXT("mesh_component visibility property '%s' is %s"), *VisibilityProperty.ToString(), Visibility == nullptr ? TEXT("not found") : TEXT("not recordable")));
			}

			for (TObjectIterator<UClass> It; It; ++It)
			{
				// A class a Verse build or a reinstancing replaced is checked through its newer version
				if (It->HasAnyClassFlags(CLASS_NewerVersionExists | CLASS_Deprecated) || It->GetName().StartsWith(TEXT("SKEL_")) || It->GetName().StartsWith(TEXT("REINST_")))
				{
					continue;
				}
				const bool bMeshClass = It->IsChildOf<mesh_component>();
				const bool bMaterialClass = It->IsChildOf<material>();
				if (!bMeshClass && !bMaterialClass)
				{
					continue;
				}

				for (TFieldIterator<FProperty> PropertyIt(*It, EFieldIteratorFlags::ExcludeSuper); PropertyIt; ++PropertyIt)
				{
					const bool bSelected = bMeshClass ? UE::SceneGraph::MeshMaterialSlots::IsSlotField(**PropertyIt) : UE::EntityMetaData::MaterialReflectionMirror::IsMaterialParameterProperty(**PropertyIt);
					if (bSelected && !UE::EntityMetaData::Generated::CanHoldProperty(**It, **PropertyIt))
					{
						OutErrors.Add(FString::Printf(TEXT("%s.%s (%s) is selected by the material record rule but cannot be recorded"), *It->GetName(), *PropertyIt->GetName(), *PropertyIt->GetCPPType()));
					}
				}
				if (bMaterialClass)
				{
					TArray<FName> BundleFields;
					UE::EntityMetaData::MaterialReflectionMirror::GetPropertyBundleFields(**It, BundleFields);
					for (const FName BundleField : BundleFields)
					{
						OutErrors.Add(FString::Printf(TEXT("%s.%s holds a property bundle, whose members set material parameters the record does not hold (KEB_MaterialBundleMembersNotRecorded)"), *It->GetName(), *BundleField.ToString()));
					}
				}
			}
		}
	};

	namespace OverrideRecordMetaData
	{
		// Registered when the module loads and never removed, as the record rules they check (MeshComponentMetaData.cpp)
		static const bool bRecordValidationsRegistered = []()
		{
			UE::EntityMetaData::Rules::RegisterRecordValidation(UE::EntityMetaData::Rules::GetMeshComponentRecordValidationName(), &FMeshComponentMetaDataTestAccess::ValidateRecordRules);
			// The visualization mapping's own validation (FPayloadMapping::Validate), under the mapping's name
			UE::EntityMetaData::Rules::RegisterRecordValidation(UE::EntityMetaData::Rules::GetMeshVisualizationMappingName(), [](TArray<FString>& OutErrors)
			{
				if (const UE::EntityMetaData::Rules::FPayloadMapping* Mapping = UE::EntityMetaData::Rules::FindPayloadMapping(UE::EntityMetaData::Rules::GetMeshVisualizationMappingName()))
				{
					Mapping->Validate(OutErrors);
				}
			});
			return true;
		}();
	} // namespace OverrideRecordMetaData
} // namespace verse

FName UE::EntityMetaData::Rules::GetMeshComponentRecordValidationName()
{
	static const FName Name(TEXT("MeshComponentRecordRules"));
	return Name;
}

#endif // WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS

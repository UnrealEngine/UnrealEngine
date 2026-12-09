// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseFields/VerseFieldsRelations.h"

#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "UObject/NameTypes.h"
#include "VerseFields/VerseFieldsAPI.h"

namespace UE::EntityEditor::VerseFields
{
	const FName FieldTableName(TEXT("VerseEntityFields.FieldTable"));
	const FName EntityFieldTableName(TEXT("VerseEntityFields.EntityFieldTable"));
	const FName ComponentFieldTableName(TEXT("VerseEntityFields.ComponentFieldTable"));

	const FName VerseFieldOfRelationName(TEXT("VerseEntityFields.VerseFieldOf"));
	const FName VerseFieldValueOfRelationName(TEXT("VerseEntityFields.VerseFieldValueOf"));

	FFieldRelationTypes RegisterFieldRelationTypes(UE::Editor::DataStorage::ICoreProvider& Storage)
	{
		using namespace UE::Editor::DataStorage;

		FFieldRelationTypes Result;

		Result.VerseFieldOf = Storage.FindRelationType(VerseFieldOfRelationName);
		if (Result.VerseFieldOf == InvalidRelationTypeHandle)
		{
			FRelationRegistrationParams Params;
			Params.Name = VerseFieldOfRelationName;
			Params.Traits.Subject.bExclusive = false;
			Params.Traits.Subject.DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::CleanUp;
			Params.Traits.Object.bExclusive = false;
			Params.Traits.Object.DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::Cascade;
			Params.Traits.HierarchyMode = EHierarchyMode::Disabled;
			Result.VerseFieldOf = Storage.RegisterRelationType(Params);
		}

		// VerseFieldValueOf: one value row per field row. The adopt path manually severs any
		// pre-existing link before creating a new one to uphold this invariant.
		Result.VerseFieldValueOf = Storage.FindRelationType(VerseFieldValueOfRelationName);
		if (Result.VerseFieldValueOf == InvalidRelationTypeHandle)
		{
			FRelationRegistrationParams Params;
			Params.Name = VerseFieldValueOfRelationName;
			Params.Traits.Subject.bExclusive = false;
			Params.Traits.Subject.DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::CleanUp;
			Params.Traits.Object.bExclusive = false;
			Params.Traits.Object.DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::CleanUp;
			Params.Traits.HierarchyMode = EHierarchyMode::Disabled;
			Result.VerseFieldValueOf = Storage.RegisterRelationType(Params);
		}

		return Result;
	}
} // namespace UE::EntityEditor::VerseFields

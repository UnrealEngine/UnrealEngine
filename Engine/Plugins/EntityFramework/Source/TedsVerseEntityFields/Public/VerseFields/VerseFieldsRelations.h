// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"

#define UE_API TEDSVERSEENTITYFIELDS_API

namespace UE::EntityEditor::VerseFields
{
	/** Name of the stable FieldTable registered by UVerseEntityFieldsFactory. */
	UE_API extern const FName FieldTableName;

	/**
	 * Relation: Field row (Subject) is a dynamic field owned by a parent entity row (Object).
	 * Object destruction policy is Cascade: destroying the parent destroys all owned Field rows.
	 * Enables SubjectChangedColumn for propagation processors.
	 */
	UE_API extern const FName VerseFieldOfRelationName;

	/**
	 * Relation: Value row (Subject) provides the value for a Field row (Object).
	 * Enables SubjectChangedColumn for propagation processors.
	 */
	UE_API extern const FName VerseFieldValueOfRelationName;

} // namespace UE::EntityEditor::VerseFields

#undef UE_API
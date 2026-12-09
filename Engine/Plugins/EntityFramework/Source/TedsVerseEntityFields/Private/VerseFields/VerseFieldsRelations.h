// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"

namespace UE::EntityEditor::VerseFields
{
	/**
	 * Name of the base FieldTable registered by UVerseEntityFieldsFactory. It holds no rows itself: Field rows live in
	 * the two tables derived from it, one per role, so a row is created with its role tag instead of gaining it afterwards.
	 */
	extern const FName FieldTableName;

	/** Name of the table derived from FieldTable for Field rows of verse entity sub-entities (FTedsEntityFieldTag). */
	extern const FName EntityFieldTableName;

	/** Name of the table derived from FieldTable for Field rows of verse components (FTedsComponentFieldTag). */
	extern const FName ComponentFieldTableName;

	/**
	 * Relation: Field row (Subject) is a dynamic field owned by a parent entity row (Object).
	 * Object destruction policy is Cascade: destroying the parent destroys all owned Field rows.
	 * The change columns are off, as nothing reads them and stamping one moves the participant row.
	 */
	extern const FName VerseFieldOfRelationName;

	/**
	 * Relation: Value row (Subject) provides the value for a Field row (Object).
	 * The change columns are off, for the same reason as VerseFieldOf.
	 */
	extern const FName VerseFieldValueOfRelationName;

} // namespace UE::EntityEditor::VerseFields

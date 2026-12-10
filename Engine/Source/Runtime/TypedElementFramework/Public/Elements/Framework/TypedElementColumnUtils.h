// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"

class UScriptStruct;

namespace UE::Editor::DataStorage::ColumnUtils
{
	struct Argument
	{
		FName Name;
		FString Value;
	};

	/** 
	 * If found in the column, the variable under the provided name will be updated to the target value. 
	 * The target variable must be convertable from string. Any incompatible or missing variables will
	 * be silently ignored.
	 */
	TYPEDELEMENTFRAMEWORK_API void SetColumnValue(
		void* ColumnData, const UScriptStruct* ColumnType, FName ArgumentName, const FString& ArgumentValue);
	/**
	 * If found in the column, the variables under the provided names will be updated to the target values.
	 * The target variables must be convertable from string. Any incompatible or missing variables will
	 * be silently ignored.
	 */
	TYPEDELEMENTFRAMEWORK_API void SetColumnValues(void* ColumnData, const UScriptStruct* ColumnType, TConstArrayView<Argument> Arguments);

	/** Utility function for SetColumnValue that automatically detects the type of the column. */
	template<typename ColumnType>
	void SetColumnValue(ColumnType& Column, FName ArgumentName, const FString& ArgumentValue)
	{
		SetColumnValue(&Column, ColumnType::StaticStruct(), ArgumentName, ArgumentValue);
	}

	/** Utility function for SetColumnValues that automatically detects the type of the column. */
	template<typename ColumnType>
	void SetColumnValues(ColumnType& Column, TConstArrayView<Argument> Arguments)
	{
		SetColumnValues(&Column, ColumnType::StaticStruct(), Arguments);
	}

	/** Utility function to check if a column type is a dynamic template. */
	TYPEDELEMENTFRAMEWORK_API bool IsDynamicTemplate(const UScriptStruct* InColumn);

	/** Utility function to check if a column type is derived from a dynamic template. */
	TYPEDELEMENTFRAMEWORK_API bool IsDerivedFromDynamicTemplate(const UScriptStruct* InColumn);

	/** Utility function to get the identifier for a dynamic column, NAME_None if invalid */
	TYPEDELEMENTFRAMEWORK_API FName GetDynamicColumnIdentifier(const UScriptStruct* InColumn);

	/** What to do with the line breaks a doc comment picked up from the way its source file was formatted. */
	enum class EDescriptionLineBreaks : uint8
	{
		/** Collapse them into spaces, so the text can be wrapped to whatever width it ends up being shown at. */
		Collapse,
		/** Leave the comment exactly as it was written. */
		Preserve
	};

	/**
	 * The description a column carries in its doc comment. A comment arrives wrapped to the column limit of the file it was
	 * written in, which is rarely the width it ends up being shown at, so LineBreaks says whether those breaks are collapsed.
	 * A blank line is the author separating paragraphs and is kept either way. A column generated from a dynamic template is
	 * described by that template, since a generated type has no comment of its own. Empty text for a column without one.
	 */
	TYPEDELEMENTFRAMEWORK_API FText GetColumnDescription(const UScriptStruct* InColumn, EDescriptionLineBreaks LineBreaks);

	/**
	 * Copies the column at Source into Destination, which is uninitialized memory, using only the reflected type. Intended as the
	 * copy constructor when adding column data whose C++ type isn't known, such as data held as a type and a pointer.
	 */
	TYPEDELEMENTFRAMEWORK_API void CopyConstructColumn(const UScriptStruct& ColumnType, void* Destination, void* Source);
}

// Deprecated old namespace with an alias to the new namespace
namespace TypedElement
{
	namespace UE_DEPRECATED(5.6, "Use UE::Editor::DataStorage::ColumnUtils instead") ColumnUtils
	{
		using namespace UE::Editor::DataStorage::ColumnUtils;
	}
}

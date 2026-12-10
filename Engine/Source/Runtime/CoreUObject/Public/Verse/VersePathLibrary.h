// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Containers/VersePath.h"
#include "CoreTypes.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "VersePathLibrary.generated.h"

#define UE_API COREUOBJECT_API

/** The reflected struct of UE::Core::FVersePath, mirrored in NoExportTypes.h */
template<> struct TBaseStructure<UE::Core::FVersePath>
{
	static UE_API UScriptStruct* Get();
};

/**
 * Script functions of Verse paths (UE::Core::FVersePath). In Python, the functions that take a Verse path first are
 * methods of unreal.VersePath, and unreal.VersePath(path) makes one from a string.
 */
UCLASS(MinimalAPI, Abstract, meta = (PythonType))
class UVersePathLibrary : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Make a Verse path from a string.
	 * @param Path A string following the Verse path grammar, such as /username@domain.com/MyModule/MyClass, where
	 *             the "username@" part is optional, or an empty string for a Verse path that holds no path.
	 * @return The Verse path, keeping the case of the input path.
	 *         Raises an error giving the reason when Path is not empty and does not follow the grammar.
	 */
	UFUNCTION(meta = (PythonCallable))
	static UE_API UE::Core::FVersePath MakeVersePath(const FString& Path);

	/**
	 * Break a Verse path into its string.
	 * @param Path The Verse path as a string, empty when VersePath holds no path.
	 */
	UFUNCTION(meta = (PythonCallable))
	static UE_API void BreakVersePath(const UE::Core::FVersePath& VersePath, FString& Path);

	/** Returns whether a Verse path holds a path; a default constructed one does not. */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "IsValid"))
	static UE_API bool IsValid(const UE::Core::FVersePath& VersePath);

	/** Returns a Verse path as a string, empty when it holds no path. */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "ToString"))
	static UE_API FString ToString(const UE::Core::FVersePath& VersePath);

	/** Returns whether two Verse paths are the same path. */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "Equals", ScriptOperator = "=="))
	static UE_API bool Equals(const UE::Core::FVersePath& VersePath, const UE::Core::FVersePath& Other);

	/** Returns whether two Verse paths are different paths. */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "NotEqual", ScriptOperator = "!="))
	static UE_API bool NotEqual(const UE::Core::FVersePath& VersePath, const UE::Core::FVersePath& Other);

	/** Returns the domain of a Verse path, without its leading slash, such as username@domain.com or domain.com. */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "GetVerseDomain"))
	static UE_API FString GetVerseDomain(const UE::Core::FVersePath& VersePath);

	/** Returns the part of a Verse path after its domain, such as /MyModule/MyClass; empty when it is only a domain. */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "GetPathExceptVerseDomain"))
	static UE_API FString GetPathExceptVerseDomain(const UE::Core::FVersePath& VersePath);

	/** Returns whether a Verse path is Other or one of its parents, such as the domain of Other. */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "IsBaseOf"))
	static UE_API bool IsBaseOf(const UE::Core::FVersePath& VersePath, const UE::Core::FVersePath& Other);

	/**
	 * Returns a Verse path with segments appended, such as a module name appended to a domain.
	 * @param Subpath One or more identifiers separated by slashes, such as MyModule/MyClass.
	 * @return The longer Verse path. Raises an error giving the reason when VersePath holds no path or Subpath does not
	 *         follow the grammar.
	 */
	UFUNCTION(meta = (PythonCallable, ScriptMethod = "Append"))
	static UE_API UE::Core::FVersePath Append(const UE::Core::FVersePath& VersePath, const FString& Subpath);

	/** Returns why a string does not follow the Verse path grammar, or an empty string when it does. */
	UFUNCTION(meta = (PythonCallable))
	static UE_API FString ValidateFullPath(const FString& String);

	/**
	 * Returns why a string is not a valid Verse path domain, such as username@domain.com or domain.com, or an empty
	 * string when it is.
	 */
	UFUNCTION(meta = (PythonCallable))
	static UE_API FString ValidateDomain(const FString& String);

	/**
	 * Returns why a string is not a valid part of a Verse path after its domain, or an empty string when it is: one or
	 * more identifiers separated by slashes, such as MyModule/MyClass.
	 */
	UFUNCTION(meta = (PythonCallable))
	static UE_API FString ValidateSubpath(const FString& String);

	/**
	 * Returns why a string is not a valid Verse identifier, or an empty string when it is: a letter or underscore
	 * followed by letters, digits or underscores.
	 */
	UFUNCTION(meta = (PythonCallable))
	static UE_API FString ValidateIdentifier(const FString& String);

	/**
	 * Returns a valid Verse identifier made from a string, such as a module name: other characters are dropped,
	 * whitespace becomes underscores, and an underscore is added in front of a leading digit.
	 */
	UFUNCTION(meta = (PythonCallable))
	static UE_API FString MakeValidIdentifier(const FString& String);
};

#undef UE_API

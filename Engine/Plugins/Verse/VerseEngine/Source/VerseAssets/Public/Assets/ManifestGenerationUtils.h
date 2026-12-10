// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Utf8String.h"
#include "HAL/IConsoleManager.h"
#include "VerseAssetReflection.h"

struct FAssetData;
struct FPropertyInterface_VariableTag;

namespace verse::VerseAssetsReflection
{
#if WITH_VERSE_COMPILER
	// A property type (viewmodel) whose class lives in a different Verse module than the class embedding
	// it. A cross-package submodule qualifier cannot be written directly, so the module is bound to a
	// module-import alias: the caller emits `Alias := import(ModuleVersePath)` as a module-scope sibling
	// before the class, references the type as `Alias.Class`, and adds DependencyPackage to
	// Output.DependencyPackages so the import links.
	struct FCrossModuleImport
	{
		uLang::CUTF8String ModuleVersePath;
		uLang::CUTF8String Alias;
		uLang::CUTF8String DependencyPackage;
	};

	struct FDependencies
	{
		bool bReplication = false;
		bool bColor = false;
		bool bInputAction = false;
		bool bMessage = false;
		bool bSpatialMath = false;
		bool bSpatialMathLUF = false;
		bool bTemporaryUI = false;
		bool bSubscribable = false;
		bool bDocumentation = false;
		bool bTooltip = false;
		TArray<FCrossModuleImport> CrossModuleImports;
	};

	using FGenerateVariablesGetterSetterFunc = TFunction<void(Verse::FIndent/*Indent*/, bool/*bIsGetter*/, const uLang::CUTF8String& /*ShadowVarName*/, uLang::CUTF8StringBuilder& /*ClassStringBuilder*/)>;

	struct FGenerateVariableParams
	{
		FGenerateVariableParams(FPropertyInterface_VariableTag& InTag) : Tag(InTag) {} 
		FPropertyInterface_VariableTag& Tag;
		FGenerateVariablesGetterSetterFunc GetterSetterImpl;
	};

	// Accessor args carry the mangled internal name so they can't be ambiguous with a same-named reflected variable
	VERSEASSETS_API uLang::CUTF8String MakeAccessorArgName(const ANSICHAR* ArgName, const uLang::CUTF8String& UniqueVarName);

	VERSEASSETS_API void AddDependencies(const FDependencies& Dependencies, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output, const uint32 VerseUploadedAtFNVersion);
	VERSEASSETS_API void GenerateVariables(const TCHAR*& VariableBuffer, const Verse::AssetReflection::FInstancedAssetReflectionInput& Input, uLang::CUTF8StringBuilder& ClassStringBuilder, FDependencies& Dependencies, uLang::CUTF8String SubscribablePropertyChangedEventTypeName, bool bUseGettersSetters);
	VERSEASSETS_API void GenerateVariable(FGenerateVariableParams& Params, const Verse::AssetReflection::FInstancedAssetReflectionInput& Input, uLang::CUTF8StringBuilder& ClassStringBuilder, FDependencies& Dependencies, uLang::CUTF8String SubscribablePropertyChangedEventTypeName, bool bUseGettersSetters);

	/**
	 * Parse the asset registry's "Dimensions" tag (format "{WIDTH}x{HEIGHT}") for a texture.
	 */
	VERSEASSETS_API bool TryParseTextureDimensions(const FAssetData& AssetData, int32& OutWidth, int32& OutHeight);

	/**
	 * Format a Verse `MakeTextureAsset("/path", W, H)` call site for manifest emission.
	 * Converts Width and Height from pixels to centimetres.
	 */
	VERSEASSETS_API uLang::CUTF8String FormatMakeTextureAssetCall(const FString& AssetPath, int32 Width, int32 Height);

#endif

	VERSEASSETS_API FString MangleNameForGetterSetterShadowVar(const FString& Name);
	VERSEASSETS_API FString UnmangleGetterSetterShadowVarName(const FString& MangledName);

	VERSEASSETS_API extern TAutoConsoleVariable<int32> CVarMaxEventParametersNumber;

} // namespace verse::VerseAssetsReflection

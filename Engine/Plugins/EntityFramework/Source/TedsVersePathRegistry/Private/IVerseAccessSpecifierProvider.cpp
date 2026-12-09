// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IVerseAccessSpecifierProvider.h"
#include "DataStorage/Features.h"
#include "VersePathRowUtils.h"

namespace UE::Editor::DataStorage
{
	const FName VerseAccessSpecifierFeatureName = "EditorDataStorageVerseAccessSpecifier";

	const FName VersePathMappingDomain = "VersePathDomain";
	const FName VersePathTableName = "VersePathTable";
	const FName VersePathDomainTableName = "VersePathDomainTable";
	const FName VersePathModuleTableName = "VersePathModuleTable";
	const FName VersePathClassTableName = "VersePathClassTable";
	const FName VersePathInterfaceTableName = "VersePathInterfaceTable";
	const FName VersePathFunctionTableName = "VersePathFunctionTable";
	const FName VersePathFieldTableName = "VersePathFieldTable";
	const FName VersePathAliasTableName = "VersePathAliasTable";
	const FName VersePathChildOfRelationName = "VersePathChildOf";
	const FName VersePathSubClassRelationName = "VersePathSubClass";
	const FName VersePathImplementsRelationName = "VersePathImplements";
	const FName VersePathGrantsReadAccessRelationName = "VersePathGrantsReadAccess";
	const FName VersePathGrantsWriteAccessRelationName = "VersePathGrantsWriteAccess";
	const FName VersePathGrantsConstructionAccessRelationName = "VersePathGrantsConstructionAccess";
	const FName VersePathTypeInfoOfRelationName = "VersePathTypeInfoOf";

	IVerseAccessSpecifierProvider* GetVerseAccessSpecifierProvider()
	{
		return GetMutableDataStorageFeature<IVerseAccessSpecifierProvider>(VerseAccessSpecifierFeatureName);
	}
} // namespace UE::Editor::DataStorage

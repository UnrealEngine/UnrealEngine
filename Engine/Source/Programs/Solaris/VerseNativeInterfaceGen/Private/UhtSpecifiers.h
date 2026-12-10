// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Templates/Function.h"
#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Containers/Map.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Common/Text/UTF8String.h"
#include "VerseVM/VVMCustomAttributeHandler.h"


struct FDefinitionInfo;
struct FVniBlockWriter;

namespace uLang
{
	class CAttributable;
	class CClass;
	class CDataDefinition;
	class CDefinition;
	class CEnumeration;
	class CExpressionBase;
	class CModulePart;
	class CNominalType;
	class CScope;
	class CSemanticProgram;
}

struct FUhtSpecifiers
{
	FUhtSpecifiers() = default;
	FUhtSpecifiers(const uLang::CSemanticProgram& SemanticProgram, const FDefinitionInfo& Info, const uLang::CModulePart& ModulePart);
	FUhtSpecifiers(const uLang::CSemanticProgram& SemanticProgram, const FDefinitionInfo& Info, const uLang::CClass& Class);
	FUhtSpecifiers(const uLang::CSemanticProgram& SemanticProgram, const FDefinitionInfo& Info, const uLang::CEnumeration& Enumeration);
	FUhtSpecifiers(const uLang::CSemanticProgram& SemanticProgram, const uLang::CDataDefinition& DataMember);

	void Write(const char* Name, bool bIncludeEndLine, FVniBlockWriter& Writer);

	using SpecifierMap = uLang::TMap<uLang::CUTF8String, uLang::TOptional<uLang::CUTF8String>>;

	SpecifierMap Specifiers;
	SpecifierMap VerseSpecifiers;
	SpecifierMap MetaSpecifiers;
	uLang::TArray<uLang::CUTF8String> Comments;

private:

	void HandleAttributes(const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const uLang::CAttributable& Attributes);

	static bool AddSpecifier(uLang::CUTF8String&& Name, const Verse::CAttributeValue& AttributeValue, SpecifierMap& Specifiers);
	static bool AddSpecifier(uLang::CUTF8String&& Name, SpecifierMap& Specifiers);
	static bool AddSpecifier(uLang::CUTF8String&& Name, uLang::CUTF8String&& Value, SpecifierMap& Specifiers);

	void AddName(const FDefinitionInfo& Info);
	void AddModule(const uLang::CScope* ParentScope);

	static void Write(const char* BlockName, bool NeedComma, const SpecifierMap& Specifiers, FVniBlockWriter& Writer);

	using SpecifierDispatch = TFunction<bool(FUhtSpecifiers&, const uLang::CSemanticProgram&, const uLang::CNominalType*, const uLang::CDataDefinition*, const Verse::CAttributeValue&)>;
	using SpecifierDispatchMap = uLang::TMap<FName, SpecifierDispatch>;
	const SpecifierDispatchMap& GetSpecifierDispatchMap();
};


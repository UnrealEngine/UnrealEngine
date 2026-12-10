// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UhtSpecifiers.h"
#include "VniBlockWriter.h"
#include "DefinitionInfo.h"
#include "uLang/Semantics/Attributable.h"
#include "uLang/Semantics/SemanticClass.h"
#include "uLang/Semantics/SemanticEnumeration.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/SemanticScope.h"
#include "ULangCustomAttributes.h"

namespace Verse
{
}

FUhtSpecifiers::FUhtSpecifiers(const uLang::CSemanticProgram& SemanticProgram, const FDefinitionInfo& Info, const uLang::CModulePart& ModulePart)
{
	AddName(Info);
	if (!Info.bIsRootModule)
	{
		AddModule(ModulePart.GetParentScope());
	}
	else
	{
		VerseSpecifiers.Insert("is_root", {});
	}
}

FUhtSpecifiers::FUhtSpecifiers(const uLang::CSemanticProgram& SemanticProgram, const FDefinitionInfo& Info, const uLang::CClass& Class)
{
	AddName(Info);
	AddModule(Class.GetParametricTypeScope().GetParentScope());
	if (Class.IsStruct() && Class.IsPersonaConstructible())
	{
		VerseSpecifiers.Insert("persona_constructible", {});
	}
	if (Class.IsAbstract())
	{
		Specifiers.Insert("abstract", {});
	}
	HandleAttributes(SemanticProgram, &Class, nullptr, Class.GetAttributes());
}

FUhtSpecifiers::FUhtSpecifiers(const uLang::CSemanticProgram& SemanticProgram, const FDefinitionInfo& Info, const uLang::CEnumeration& Enumeration)
{
	AddName(Info);
	AddModule(Enumeration.GetParentScope());
	HandleAttributes(SemanticProgram, &Enumeration, nullptr, Enumeration.GetAttributes());
}

FUhtSpecifiers::FUhtSpecifiers(const uLang::CSemanticProgram& SemanticProgram, const uLang::CDataDefinition& DataMember)
{
	HandleAttributes(SemanticProgram, nullptr, &DataMember, DataMember.GetAttributes());
}

void FUhtSpecifiers::HandleAttributes(const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const uLang::CAttributable& Attributes)
{
	const SpecifierDispatchMap& DispatchMap = GetSpecifierDispatchMap();
	uLang::TArray<const uLang::CExpressionBase*> CustomAttribs = Attributes.GetAttributesWithAttribute(SemanticProgram._customAttributeHandler, SemanticProgram);
	for (const uLang::CExpressionBase* Attrib : CustomAttribs)
	{
		TSharedPtr<Verse::CAttributeValue> AttributeValue = Verse::ExtractCustomAttributeInfo(&SemanticProgram, Attrib);
		FString AttributeName = AttributeValue->GetName();

		bool bHandled = false;
		const SpecifierDispatch* Dispatch = DispatchMap.Find(FName(*AttributeName));
		if (Dispatch != nullptr)
		{
			bHandled = (*Dispatch)(*this, SemanticProgram, Type, Data, *AttributeValue);
		}

		if (!bHandled)
		{
			Comments.Add(TCHAR_TO_UTF8(*FString::Printf(TEXT("The attribute/specifier \"%s\" isn't currently coded in the VNI compiler"), *AttributeName)));
		}
	}
	return;
}

bool FUhtSpecifiers::AddSpecifier(uLang::CUTF8String&& Name, const Verse::CAttributeValue& AttributeValue, FUhtSpecifiers::SpecifierMap& Specifiers)
{
	TOptional<FString> Value = AttributeValue.ToString();
	if (!Value)
	{
		return false;
	}
	Specifiers.Insert(uLang::Move(Name), uLang::CUTF8String(TCHAR_TO_UTF8(*Value.GetValue())));
	return true;
}

bool FUhtSpecifiers::AddSpecifier(uLang::CUTF8String&& Name, FUhtSpecifiers::SpecifierMap& Specifiers)
{
	Specifiers.Insert(Move(Name), uLang::CUTF8String());
	return true;
}

bool FUhtSpecifiers::AddSpecifier(uLang::CUTF8String&& Name, uLang::CUTF8String&& Value, FUhtSpecifiers::SpecifierMap& Specifiers)
{
	Specifiers.Insert(Move(Name), uLang::Move(Value));
	return true;
}

void FUhtSpecifiers::AddName(const FDefinitionInfo& Info)
{
	VerseSpecifiers.Insert("name", uLang::CUTF8String("\"%s\"", Info.VerseName.AsCString()));
}

void FUhtSpecifiers::AddModule(const uLang::CScope* ParentScope)
{
	if (ParentScope != nullptr)
	{
		uLang::CUTF8String ModuleName = ParentScope->GetScopePath('_', uLang::CScope::EPathMode::PackageRelative);
		if (ModuleName.IsFilled())
		{
			VerseSpecifiers.Insert("module", uLang::CUTF8String("\"%s\"", ModuleName.AsCString()));
		}
	}
}

void FUhtSpecifiers::Write(const char* Name, bool bIncludeEndLine, FVniBlockWriter& Writer)
{
	if (bIncludeEndLine)
	{
		for (const uLang::CUTF8String& Comment : Comments)
		{
			Writer << FVniBlockWriter::Indent << "// " << Comment << FVniBlockWriter::EndLine;
		}
		Writer << FVniBlockWriter::Indent;
	}
	Writer << Name << "(";
	int StartLength = Writer.ByteLen();
	Write(nullptr, StartLength != Writer.ByteLen(), Specifiers, Writer);
	Write("Verse", StartLength != Writer.ByteLen(), VerseSpecifiers, Writer);
	Write("Meta", StartLength != Writer.ByteLen(), MetaSpecifiers, Writer);
	Writer << ")";
	if (bIncludeEndLine)
	{
		Writer << FVniBlockWriter::EndLine;
	}
}

void FUhtSpecifiers::Write(const char* BlockName, bool NeedComma, const SpecifierMap& Specifiers, FVniBlockWriter& Writer)
{
	if (Specifiers.Num() == 0)
	{
		return;
	}

	if (NeedComma)
	{
		Writer << ", ";
	}
	if (BlockName != nullptr)
	{
		Writer << BlockName << " = (";
	}

	int StartLength = Writer.ByteLen();
	for (const uLang::TKeyValuePair<uLang::CUTF8String, uLang::TOptional<uLang::CUTF8String>>& Kvp : Specifiers)
	{
		if (StartLength != Writer.ByteLen())
		{
			Writer << ", ";
		}
		Writer << Kvp._Key;
		if (Kvp._Value.IsSet())
		{
			Writer << " = " << *Kvp._Value;
		}
	}

	if (BlockName != nullptr)
	{
		Writer << ")";
	}
}

const FUhtSpecifiers::SpecifierDispatchMap& FUhtSpecifiers::GetSpecifierDispatchMap()
{
	static SpecifierDispatchMap Map;
	if (Map.Num() == 0) // not thread safe, doesn't really matter
	{
		Map.Insert("category_attribute",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("Category", AttributeValue, Specifiers.MetaSpecifiers);
			});
		Map.Insert("class_and_subclass_group_names_attribute",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("ClassGroupNames", AttributeValue, Specifiers.MetaSpecifiers);
			});
		Map.Insert("display_name_attribute",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("DisplayName", AttributeValue, Specifiers.MetaSpecifiers);
			});
		Map.Insert("display_priority_attribute",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("DisplayPriority", AttributeValue, Specifiers.MetaSpecifiers);
			});
		Map.Insert("short_tool_tip_attribute",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("ShortToolTip", AttributeValue, Specifiers.MetaSpecifiers);
			});
		Map.Insert("tool_tip_attribute",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("ToolTip", AttributeValue, Specifiers.MetaSpecifiers);
			});
		Map.Insert("asset_proxy_attribute",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("AssetProxy", AttributeValue, Specifiers.MetaSpecifiers);
			});
		Map.Insert("experimental_always_overridden",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("ExperimentalAlwaysOverriden", Specifiers.Specifiers);
			});
		Map.Insert("allow_self_reference",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("AllowSelfReference", Specifiers.Specifiers);
			});
		Map.Insert("transient",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("Transient", Specifiers.Specifiers);
			});
		Map.Insert("ui_min_attribute",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("UIMin", AttributeValue, Specifiers.MetaSpecifiers);
			});
		Map.Insert("ui_max_attribute",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("UIMax", AttributeValue, Specifiers.MetaSpecifiers);
			});
		Map.Insert("clamp_min_attribute",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("ClampMin", AttributeValue, Specifiers.MetaSpecifiers);
			});
		Map.Insert("clamp_max_attribute",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("ClampMax", AttributeValue, Specifiers.MetaSpecifiers);
			});
		Map.Insert("units_attribute",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("Units", AttributeValue, Specifiers.MetaSpecifiers);
			});
		Map.Insert("editor_type",
			[](FUhtSpecifiers& Specifiers, const uLang::CSemanticProgram& SemanticProgram, const uLang::CNominalType* Type, const uLang::CDataDefinition* Data, const Verse::CAttributeValue& AttributeValue)
			{
				return AddSpecifier("VerseEditorType", "true", Specifiers.MetaSpecifiers);
			});
	}
	return Map;
}
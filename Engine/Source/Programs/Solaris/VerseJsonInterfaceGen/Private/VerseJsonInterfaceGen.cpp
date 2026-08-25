// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseJsonInterfaceGen.h"

#include "uLang/Common/Algo/Cases.h"
#include "uLang/Common/Algo/FindIf.h"
#include "uLang/Common/Templates/Storage.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Diagnostics/Diagnostics.h"
#include "uLang/Diagnostics/Glitch.h"
#include "uLang/Digests/DigestUtils.h"
#include "uLang/HostServices/CmdLineUtils.h"
#include "uLang/HostServices/FileSystem.h"
#include "uLang/Semantics/ModuleAlias.h"
#include "uLang/Semantics/SemanticEnumeration.h"
#include "uLang/Semantics/SemanticUnion.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/TypeAlias.h"
#include "uLang/Semantics/TypeVariable.h"
#include "uLang/Syntax/VstNode.h"
#include "uLang/Toolchain/CommandLine.h"

#include "rapidjson/writer.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <chrono>

namespace {
namespace Private {
// Returns true if CommentText is the digest boilerplate header.
static bool IsEpicCopyrightHeaderComment(const char* CommentText)
{
	static const char* const Format = EPIC_COPYRIGHT_HEADER_COMMENT;

	const char* FormatSpecifier = std::strstr(Format, "%s");

	if (FormatSpecifier == nullptr)
	{
		return std::strcmp(CommentText, Format) == 0;
	}

	const size_t PrefixLen = static_cast<size_t>(FormatSpecifier - Format);

	return std::strncmp(CommentText, Format, PrefixLen) == 0;
}

struct CUTF8StringOutputStream
{
	using Ch = uLang::UTF8Char;


	explicit CUTF8StringOutputStream(uLang::CUTF8StringBuilder& Buffer)
		: Buffer(Buffer)
	{
	}

	void Put(Ch C)
	{
		Buffer.Append(C);
	}

	void Flush()
	{
	}

private:
	uLang::CUTF8StringBuilder& Buffer;
};

template <typename TWriter>
struct FManifestImpl
{
	explicit FManifestImpl(TWriter& Writer)
		: Writer(Writer)
	{}

	/**
	* @brief Writes the manifest used by documentation tools to generate the Verse API reference.
	* @param GeneratedJsonFilePath The absolute path of the Verse JSON interface file.
	*/
	void WriteManifest(uLang::CUTF8String GeneratedJsonFilePath)
	{
		// Get the current date and time to add to the manifest. UTC time because the timezone may not be available.
		std::string datetimeStr = std::format("{:%Y-%m-%d %T}", std::chrono::system_clock::now());

		Writer.StartObject();
		Writer.Key("cl");
		Writer.String(BUILD_VERSION);
		Writer.Key("data");
		Writer.StartArray();
		Writer.StartObject();
		Writer.Key("ingest_path");
		Writer.String(GeneratedJsonFilePath.AsCString());
		Writer.EndObject();
		Writer.EndArray();
		Writer.Key("product");
		Writer.String("UEFN");
		Writer.Key("language");
		Writer.String("Verse");
		Writer.Key("ingest_format");
		Writer.String("JSON");
		Writer.Key("datetime_generated");
		Writer.String(datetimeStr.c_str());
		Writer.EndObject();
	}

private:
	TWriter& Writer;
};

template <typename TWriter>
struct FImpl
{
	explicit FImpl(const uLang::CSemanticProgram& Program, uLang::CDiagnostics& Diagnostics, bool bEpicInternal, bool bWriteQualifiers, TWriter& Writer)
		: Program(Program)
		, Diagnostics(Diagnostics)
		, bEpicInternal(bEpicInternal)
		, bWriteQualifiers(bWriteQualifiers)
		, Writer(Writer)
	{
	}

	void WriteProgram()
	{
		uLang::TGuard CurrentIDGuard([&] { CurrentID = 0; });
		uLang::TGuard IdentifiablesGuard([&] { Identifiables.Empty(); });
		Writer.StartObject();
		Writer.Key("id");
		Writer.Uint(GetID(Program, true));
		Writer.Key("tag");
		Writer.String("program");
		Writer.Key("kind");
		Writer.String("program");
		Writer.Key("version");
		Writer.String(BUILD_VERSION);
		Writer.Key("definitions");
		Writer.StartArray();
		WriteGlobalType(Program._falseType);
		WriteGlobalType(Program._trueType);
		WriteGlobalType(Program._voidType);
		WriteGlobalType(Program._anyType);
		WriteGlobalType(Program._comparableType);
		WriteGlobalType(Program._logicType);
		WriteGlobalType(Program._rationalType);
		WriteGlobalType(Program._char32Type);
		WriteGlobalType(Program._pathType);
		WriteGlobalType(Program._char8Type);
		WriteGlobalType(Program._rangeType);
		WriteLogicalScope(Program);
		Writer.EndArray();
		Writer.EndObject();
		if (bEpicInternal)
		{
			for (const SIdentifiable& Identifiable : Identifiables)
			{
				if (!Identifiable.Defined)
				{
					Diagnostics.AppendGlitch(uLang::SGlitchResult(
						uLang::EDiagnostic::ErrToolchain_Injection,
						uLang::CUTF8String("Reference to undefined id %d", Identifiable.Value)));
				}
			}
		}
	}

private:
	void WriteLogicalScope(const uLang::CLogicalScope& LogicalScope)
	{
		for (const uLang::TSRef<uLang::CDefinition>& Definition : LogicalScope.GetDefinitions())
		{
			if (ShouldWrite(*Definition))
			{
				switch(Definition->GetKind())
				{
				case uLang::CDefinition::EKind::Class: WriteClass(Definition->AsChecked<uLang::CClass>()); break;
				case uLang::CDefinition::EKind::Data: WriteData(Definition->AsChecked<uLang::CDataDefinition>()); break;
				case uLang::CDefinition::EKind::Enumeration: WriteEnumeration(Definition->AsChecked<uLang::CEnumeration>()); break;
				case uLang::CDefinition::EKind::Enumerator: WriteEnumerator(Definition->AsChecked<uLang::CEnumerator>()); break;
				case uLang::CDefinition::EKind::Function: WriteFunction(Definition->AsChecked<uLang::CFunction>()); break;
				case uLang::CDefinition::EKind::Module: WriteModule(Definition->AsChecked<uLang::CModule>()); break;
				case uLang::CDefinition::EKind::ModuleAlias: WriteModuleAlias(Definition->AsChecked<uLang::CModuleAlias>()); break;
				case uLang::CDefinition::EKind::TypeAlias: WriteTypeAlias(Definition->AsChecked<uLang::CTypeAlias>()); break;
				case uLang::CDefinition::EKind::TypeVariable: WriteTypeVariable(Definition->AsChecked<uLang::CTypeVariable>()); break;
				case uLang::CDefinition::EKind::Union: WriteUnion(Definition->AsChecked<uLang::CUnion>()); break;
				case uLang::CDefinition::EKind::UnionVariant: WriteUnionVariant(Definition->AsChecked<uLang::CUnionVariant>()); break;
				default: ULANG_UNREACHABLE();
				}
			}
		}
	}

	bool ShouldWrite(const uLang::CDefinition& Definition)
	{
		if (bEpicInternal)
		{
			return true;
		}
		if (Definition.DerivedAccessLevel()._Kind == uLang::Cases<
			uLang::SAccessLevel::EKind::EpicInternal,
			uLang::SAccessLevel::EKind::Internal,
			uLang::SAccessLevel::EKind::Private>)
		{
			return false;
		}
		if (const uLang::CLogicalScope* Scope = Definition.DefinitionAsLogicalScopeNullable())
		{
			if (const uLang::CAstPackage* Package = Scope->GetPackage())
			{
				if (Package->_VerseScope == uLang::EVerseScope::InternalAPI)
				{
					return false;
				}
			}
		}
		return true;
	}

	void WriteClass(const uLang::CClass& Class)
	{
		Writer.StartObject();
		Writer.Key("id");
		Writer.Uint(GetID(Class, true));
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("comments");
		WriteMacroDefinitionComments(Class);
		Writer.Key("tag");
		switch (Class.GetClassKind())
		{
		case uLang::EClassKind::Struct:
			Writer.String("struct");
			Writer.Key("_struct");
			break;
		case uLang::EClassKind::Interface:
			Writer.String("interface");
			Writer.Key("_interface");
			break;
		case uLang::EClassKind::Class:
			if (uLang::SemanticTypeUtils::IsAttributeType(&Class))
			{
				Writer.String("attribute");
				Writer.Key("attribute");
			}
			else
			{
				Writer.String("class");
				Writer.Key("_class");
			}
			break;
		default:
			ULANG_UNREACHABLE();
		};
		Writer.StartObject();
		Writer.Key("name");
		Writer.String(Class.AsNameCString());
		Writer.Key("constructor_access_level");
		WriteAccessLevel(Class.DerivedConstructorAccessLevel());
		uLang::SEffectSet Effects = Class._ConstructorEffects;
		Writer.Key("constructor_effects");
		WriteFunctionEffectsStringsArray(Effects);
		WriteAttributes(Class.GetAttributes());
		WriteEffectAttributes(Class);
		Writer.Key("enclosing");
		Writer.Uint(GetID(Class._EnclosingScope, false));
		if (Class._Superclass)
		{
			Writer.Key("super");
			Writer.Uint(GetID(*Class._Superclass->_Generalized, false));
		}
		if (!Class._SuperInterfaces.IsEmpty())
		{
			Writer.Key("interfaces");
			Writer.StartArray();
			for (uLang::CClass* SuperInterface : Class._SuperInterfaces)
			{
				Writer.Uint(GetID(*SuperInterface->_Generalized, false));
			}
			Writer.EndArray();
		}
		Writer.Key("definitions");
		Writer.StartArray();
		WriteLogicalScope(Class);
		Writer.EndArray();
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteData(const uLang::CDataDefinition& Data)
	{
		Writer.StartObject();
		Writer.Key("id");
		Writer.Uint(GetID(Data, true));
		Writer.Key("kind");
		Writer.String("value");
		Writer.Key("comments");
		WriteComments(Data);
		Writer.Key("tag");
		Writer.String("data");
		Writer.Key("data");
		Writer.StartObject();
		Writer.Key("name");
		uLang::CSymbol Name;
		const uLang::CTypeBase* Type;
		if (const uLang::CTypeVariable* ImplicitParam = Data._ImplicitParam)
		{
			Name = ImplicitParam->GetName();
			Type = ImplicitParam->GetPositiveType();
		}
		else
		{
			Name = Data.GetName();
			Type = Data.GetType();
		}
		if (Name.IsGenerated())
		{
			Writer.String("");
		}
		else
		{
			Writer.String(Name.AsCString());
		}
		Writer.Key("access_level");
		WriteAccessLevel(Data.DerivedAccessLevel());
		if (Data.IsVar())
		{
			Writer.Key("var_access_level");
			WriteAccessLevel(Data.DerivedVarAccessLevel());
		}
		Writer.Key("enclosing");
		Writer.Uint(GetID(Data._EnclosingScope, false));
		WriteAttributes(Data.GetAttributes());
		Writer.Key("var");
		Writer.Bool(Data.IsVar());
		Writer.Key("named");
		Writer.Bool(Data._bNamed);
		Writer.Key("type");
		WriteTypeReference(*Type);
		Writer.Key("has_value");
		uLang::CExprDefinition* Expr = Data.GetAstNode();
		Writer.Bool(Expr && Expr->Value());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteAccessLevel(uLang::SAccessLevel AccessLevel)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String(uLang::SAccessLevel::KindAsCString(AccessLevel._Kind));
		Writer.EndObject();
	}

	void WriteEnumeration(const uLang::CEnumeration& Enumeration)
	{
		Writer.StartObject();
		Writer.Key("id");
		Writer.Uint(GetID(Enumeration, true));
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("comments");
		WriteMacroDefinitionComments(Enumeration);
		Writer.Key("tag");
		Writer.String("enumeration");
		Writer.Key("enumeration");
		Writer.StartObject();
		Writer.Key("name");
		Writer.String(Enumeration.AsNameCString());
		WriteAttributes(Enumeration.GetAttributes());
		Writer.Key("enclosing");
		Writer.Uint(GetID(Enumeration._EnclosingScope, false));
		Writer.Key("enumerators");
		Writer.StartArray();
		WriteLogicalScope(Enumeration);
		Writer.EndArray();
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteEnumerator(const uLang::CEnumerator& Enumerator)
	{
		Writer.StartObject();
		Writer.Key("name");
		Writer.String(Enumerator.AsNameCString());
		Writer.Key("value");
		Writer.Int(static_cast<int>(Enumerator._IntValue));
		Writer.Key("comments");
		WriteComments(Enumerator);
		Writer.EndObject();
	}

	void WriteUnion(const uLang::CUnion& Union)
	{
		Writer.StartObject();
		Writer.Key("id");
		Writer.Uint(GetID(Union, true));
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("comments");
		WriteMacroDefinitionComments(Union);
		Writer.Key("tag");
		Writer.String("union");
		Writer.Key("union");
		Writer.StartObject();
		Writer.Key("name");
		Writer.String(Union.AsNameCString());
		WriteAttributes(Union.GetAttributes());
		Writer.Key("enclosing");
		Writer.Uint(GetID(Union._EnclosingScope, false));
		Writer.Key("variants");
		Writer.StartArray();
		WriteLogicalScope(Union);
		Writer.EndArray();
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteUnionVariant(const uLang::CUnionVariant& Variant)
	{
		Writer.StartObject();
		Writer.Key("name");
		Writer.String(Variant.AsNameCString());
		Writer.Key("tagOrdinal");
		Writer.Int(static_cast<int>(Variant._TagOrdinal));
		Writer.Key("payloadType");
		if (Variant.GetPayloadField() && Variant.GetPayloadField()->GetType())
		{
			WriteTypeReference(*Variant.GetPayloadField()->GetType());
		}
		else
		{
			Writer.Null();
		}
		Writer.Key("comments");
		WriteComments(Variant);
		Writer.EndObject();
	}

	void WriteFunctionEffectsStringsArray(uLang::SEffectSet Effects)
	{
		const bool bHasNoRollback = Effects[uLang::EEffect::no_rollback];
		if (bHasNoRollback)
		{
			// nb: "no_rollback" is not obtainable from ConvertEffectSetToEffectClasses, because it's not
			//     a valid effect specifier; we save its existence here and output it manually after the
			//     loop below.
			Effects &= ~uLang::EffectSets::NoRollback;
		}
		
		const bool bHasDictates = Effects[uLang::EEffect::dictates];
		if (bHasDictates)
		{
			Effects &= ~uLang::EffectSets::Dictates;
		}

		uLang::TOptional<uLang::TArray<const uLang::CClass*>> EffectClasses =
			Program.ConvertEffectSetToEffectClasses(Effects, uLang::SEffectSet{});
		ULANG_ASSERT(EffectClasses);

		Writer.StartArray();
		for (const uLang::CClass* EffectClass : *EffectClasses)
		{
			Writer.String(*EffectClass->AsCode());
		}
		if (bHasDictates)
		{
			Writer.String("dictates");
		}
		if (bHasNoRollback)
		{
			Writer.String("no_rollback");
		}
		Writer.EndArray();
	}
	
	void WriteFunction(const uLang::CFunction& Function)
	{
		Writer.StartObject();
		Writer.Key("id");
		Writer.Uint(GetID(Function, true));
		Writer.Key("kind");
		Writer.String("value");
		Writer.Key("comments");
		WriteComments(Function);
		Writer.Key("tag");
		if (Function._ExtensionFieldAccessorKind == uLang::EExtensionFieldAccessorKind::Function)
		{
			Writer.String("function");
			Writer.Key("function");
		}
		else
		{
			Writer.String("extension");
			Writer.Key("extension");
		}
		Writer.StartObject();
		Writer.Key("name");
		switch (Function._ExtensionFieldAccessorKind)
		{
		case uLang::EExtensionFieldAccessorKind::ExtensionDataMember:
		{
			auto NameView = Function.GetName().AsStringView();
			uLang::CUTF8String Name(uLang::CUTF8StringView(NameView.Data() + std::strlen("operator'"), NameView.Data() + NameView.ByteLen() - 1));
			Writer.String(Name.AsCString());
			break;
		}
		case uLang::EExtensionFieldAccessorKind::ExtensionMethod:
		{
			auto NameView = Function.GetName().AsStringView();
			uLang::CUTF8String Name(uLang::CUTF8StringView(NameView.Data() + std::strlen("operator'."), NameView.Data() + NameView.ByteLen() - 1));
			Writer.String(Name.AsCString());
			break;
		}
		case uLang::EExtensionFieldAccessorKind::Function:
			Writer.String(Function.AsNameCString());
			break;
		default:
			ULANG_UNREACHABLE();
		}
		Writer.Key("access_level");
		WriteAccessLevel(Function.DerivedAccessLevel());
		WriteAttributes(Function.GetAttributes());
		Writer.Key("enclosing");
		Writer.Uint(GetID(Function._EnclosingScope, false));
		Writer.Key("_params");
		Writer.StartArray();
		int I = 0;
		for (const uLang::CDataDefinition* Param : Function._Signature.GetParams())
		{
			WriteData(*Param);
			++I;
		}
		for (const uLang::CTypeVariable* TypeVariable : Function.GetDefinitionsOfKind<uLang::CTypeVariable>())
		{
			if (!TypeVariable->_ExplicitParam)
			{
				WriteTypeVariable(*TypeVariable);
			}
		}
		Writer.EndArray();
		if(bWriteQualifiers)
		{
			WriteFunctionWithQualifier(Function);
		}
		uLang::SEffectSet Effects = Function._Signature.GetEffects();
		Writer.Key("effects");
		WriteFunctionEffectsStringsArray(Effects);
		Writer.Key("return_type");
		WriteTypeReference(*Function._Signature.GetReturnType());
		if (const uLang::TSPtr<uLang::CExprClassDefinition> ClassDef = Function.GetBodyClassDefinitionAst())
		{
			Writer.Key("body");
			WriteClass(ClassDef->_Class);
		}
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteModule(const uLang::CModule& Module)
	{
		Writer.StartObject();
		Writer.Key("id");
		Writer.Uint(GetID(Module, true));
		Writer.Key("kind");
		Writer.String("module");
		Writer.Key("comments");
		WriteModuleDefinitionComments(Module);
		Writer.Key("tag");
		Writer.String("module");
		Writer.Key("module");
		Writer.StartObject();
		Writer.Key("name");
		Writer.String(Module.AsNameCString());
		WriteAttributes(Module.GetAttributes());
		Writer.Key("enclosing");
		Writer.Uint(GetID(Module._EnclosingScope, false));
		Writer.Key("definitions");
		Writer.StartArray();
		WriteLogicalScope(Module);
		Writer.EndArray();
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteModuleAlias(const uLang::CModuleAlias& ModuleAlias)
	{
		Writer.StartObject();
		Writer.Key("id");
		Writer.Uint(GetID(ModuleAlias, true));
		Writer.Key("kind");
		Writer.String("module");
		Writer.Key("comments");
		WriteComments(ModuleAlias);
		Writer.Key("tag");
		Writer.String("module_alias");
		Writer.Key("module_alias");
		Writer.StartObject();
		Writer.Key("name");
		Writer.String(ModuleAlias.AsNameCString());
		WriteAttributes(ModuleAlias.GetAttributes());
		Writer.Key("enclosing");
		Writer.Uint(GetID(ModuleAlias._EnclosingScope, false));
		Writer.Key("module");
		Writer.Uint(GetID(*ModuleAlias.Module(), false));
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteTypeAlias(const uLang::CTypeAlias& TypeAlias)
	{
		Writer.StartObject();
		Writer.Key("id");
		Writer.Uint(GetID(TypeAlias, true));
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("comments");
		WriteComments(TypeAlias);
		Writer.Key("tag");
		Writer.String("type_alias");
		Writer.Key("type_alias");
		Writer.StartObject();
		Writer.Key("name");
		Writer.String(TypeAlias.AsNameCString());
		Writer.Key("enclosing");
		Writer.Uint(GetID(TypeAlias._EnclosingScope, false));
		WriteAttributes(TypeAlias.GetAttributes());
		Writer.Key("type");
		WriteTypeReference(*TypeAlias.GetType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteTypeVariable(const uLang::CTypeVariable& TypeVariable)
	{
		Writer.StartObject();
		Writer.Key("id");
		Writer.Uint(GetID(TypeVariable, true));
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("type_variable");
		Writer.Key("type_variable");
		Writer.StartObject();
		Writer.Key("name");
		Writer.String(TypeVariable.AsNameCString());
		WriteAttributes(TypeVariable.GetAttributes());
		Writer.Key("enclosing");
		Writer.Uint(GetID(TypeVariable._EnclosingScope, false));
		Writer.Key("type");
		WriteTypeReference(*TypeVariable.GetPositiveType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteModuleDefinitionComments(const uLang::CModule& Module)
	{
		WriteModuleDefinitionComments(Module.GetAstNode());
	}

	void WriteModuleDefinitionComments(const uLang::CAstNode* Node)
	{
		if (Node)
		{
			WriteModuleDefinitionComments(*Node);
		}
		else
		{
			Writer.StartArray();
			Writer.EndArray();
		}
	}

	void WriteModuleDefinitionComments(const uLang::CAstNode& Node)
	{
		WriteModuleDefinitionComments(Node.GetMappedVstNode());
	}

	void WriteModuleDefinitionComments(const Verse::Vst::Node* Node)
	{
		if (Node)
		{
			if (auto Module = Node->AsNullable<Verse::Vst::Module>())
			{
				WriteModuleDefinitionComments(*Module);
			}
			else
			{
				WriteMacroDefinitionComments(Node->As<Verse::Vst::Macro>());
			}
		}
		else
		{
			Writer.StartArray();
			Writer.EndArray();
		}
	}

	void WriteModuleDefinitionComments(const Verse::Vst::Module& Node)
	{
		WriteComments(Node.GetParent());
	}

	template <typename T>
	void WriteMacroDefinitionComments(const uLang::TAstNodeRef<T>& NodeRef)
	{
		WriteMacroDefinitionComments(NodeRef.GetAstNode());
	}

	void WriteMacroDefinitionComments(const uLang::CAstNode* Node)
	{
		if (Node)
		{
			WriteMacroDefinitionComments(*Node);
		}
		else
		{
			Writer.StartArray();
			Writer.EndArray();
		}
	}

	void WriteMacroDefinitionComments(const uLang::CAstNode& Node)
	{
		WriteMacroDefinitionComments(Node.GetMappedVstNode());
	}

	void WriteMacroDefinitionComments(const Verse::Vst::Node* Node)
	{
		if (Node)
		{
			WriteMacroDefinitionComments(Node->As<Verse::Vst::Macro>());
		}
		else
		{
			Writer.StartArray();
			Writer.EndArray();
		}
	}

	void WriteMacroDefinitionComments(const Verse::Vst::Macro& Node)
	{
		WriteComments(Node.GetParent()->GetParent());
	}

	template <typename T>
	void WriteComments(const uLang::TAstNodeRef<T>& NodeRef)
	{
		WriteComments(NodeRef.GetAstNode());
	}

	void WriteComments(const uLang::CAstNode* Node)
	{
		if (Node)
		{
			WriteComments(*Node);
		}
		else
		{
			Writer.StartArray();
			Writer.EndArray();
		}
	}

	void WriteComments(const uLang::CAstNode& Node)
	{
		WriteComments(Node.GetMappedVstNode());
	}

	void WriteComments(const Verse::Vst::Node* Node)
	{
		if (Node)
		{
			WriteComments(*Node);
		}
		else
		{
			Writer.StartArray();
			Writer.EndArray();
		}
	}

	void WriteComments(const Verse::Vst::Node& Node)
	{
		// Skip the boilerplate block comment; write all other prefix comments.
		Writer.StartArray();
		for (const Verse::Vst::Node* PrefixComment : Node.GetPrefixComments())
		{
			const Verse::Vst::Comment& Comment = PrefixComment->As<Verse::Vst::Comment>();

			if (Comment._Type != Verse::Vst::Comment::EType::block || !IsEpicCopyrightHeaderComment(Comment.GetSourceCStr()))
			{
				Writer.String(Comment.GetSourceCStr());
			}
		}
		Writer.EndArray();
	}

	void WriteEffectAttributes(const uLang::CClass& ClassDefinition) const
	{
		const uLang::CAttributable& Attributable = ClassDefinition._EffectAttributable;
		if (!Attributable._Attributes.IsEmpty())
		{
			Writer.Key("effect_attributes");
			Writer.StartArray();
			for (const uLang::SAttribute& Attribute : Attributable._Attributes)
			{
				Writer.StartObject();
				WriteAttributeExpression(Attribute);
				Writer.Key("type");
				switch (Attribute._Type)
				{
				case uLang::SAttribute::EType::Attribute:
					Writer.String("attribute");
					break;
				case uLang::SAttribute::EType::Specifier:
					Writer.String("specifier");
					break;
				default:
					ULANG_UNREACHABLE();
					break;
				}
				Writer.EndObject();
			}
			Writer.EndArray();
		}
	}

	void WriteAttributes(const uLang::CAttributable& Attributable) const
	{
		if (!Attributable._Attributes.IsEmpty())
		{
			Writer.Key("attributes");
			Writer.StartArray();
			for (const uLang::SAttribute& Attribute : Attributable._Attributes)
			{
				Writer.StartObject();
				WriteAttributeExpression(Attribute);
				Writer.Key("type");
				switch (Attribute._Type)
				{
				case uLang::SAttribute::EType::Attribute:
					Writer.String("attribute");
					break;
				case uLang::SAttribute::EType::Specifier:
					Writer.String("specifier");
					break;
				default:
					ULANG_UNREACHABLE();
					break;
				}
				Writer.EndObject();
			}
			Writer.EndArray();
		}
	}

	void WriteFunctionWithQualifier(const uLang::CFunction& Function) const
	{
		Writer.Key("decorated_values");
		Writer.StartObject();
		Writer.Key("function_name");
		Writer.String(Function.GetDecoratedName(static_cast<uint16_t>(uLang::EFunctionStringFlag::Simple)).AsCString());
		Writer.Key("function_qualifier");
		Writer.String(Function.GetQualifier().AsCString());
		Writer.EndObject();
	}

	void WriteAttributeExpression(const uLang::SAttribute& Attribute) const
	{
		const uLang::CExpressionBase& Expression = *Attribute._Expression;
		if (Expression.GetNodeType() == uLang::EAstNodeType::Identifier_Class)
		{
			WriteAttributeIdentifierClassName(static_cast<const uLang::CExprIdentifierClass&>(Expression));
		}
		else if (Expression.GetNodeType() == uLang::EAstNodeType::Invoke_Invocation)
		{
			const uLang::CExprInvocation& Invocation = static_cast<const uLang::CExprInvocation&>(Expression);
			WriteAttributeName(*Invocation.GetCallee());
			if (uLang::TOptional<uLang::CUTF8String> StringArgument = Attribute.GetTextValue())
			{
				Writer.Key("value");
				Writer.String(StringArgument.GetValue().AsCString());
			}
		}
		else if (Expression.GetNodeType() == uLang::EAstNodeType::Invoke_ArchetypeInstantiation)
		{
			const uLang::CExprArchetypeInstantiation& Instantiation = static_cast<const uLang::CExprArchetypeInstantiation&>(Expression);
			WriteAttributeIdentifierArchetypeName(Instantiation);

			const uLang::TSRefArray<uLang::CExpressionBase>& Arguments = Instantiation.Arguments();
			if (!Arguments.IsEmpty())
			{
				WriteAttributeArguments(Arguments);
			}
		}
		else
		{
			AppendUnexpectedAttributeExpressionGlitch(Expression);
		}
	}

	/// <summary>
	/// Write an attribute such as @available {MinUploadedAtFNVersion := 3600} or @experimental or @editable_number(float) {MinValue := option {0.000000}}
	/// </summary>
	/// <param name="Expression"></param>
	void WriteAttributeName(const uLang::CExpressionBase& Expression) const
	{
		if (Expression.GetNodeType() == uLang::EAstNodeType::Identifier_Class)
		{
			WriteAttributeIdentifierClassName(static_cast<const uLang::CExprIdentifierClass&>(Expression));
		}
		else if (Expression.GetNodeType() == uLang::EAstNodeType::Identifier_Function)
		{
			WriteAttributeIdentifierFunctionName(static_cast<const uLang::CExprIdentifierFunction&>(Expression));
		}
		else if (Expression.GetNodeType() == uLang::EAstNodeType::Invoke_ArchetypeInstantiation)
		{
			WriteAttributeIdentifierArchetypeName(static_cast<const uLang::CExprArchetypeInstantiation&>(Expression));
		}
		else
		{
			AppendUnexpectedAttributeExpressionGlitch(Expression);
		}
	}

	void WriteAttributeIdentifierClassName(const uLang::CExprIdentifierClass& Identifier) const
	{
		Writer.Key("name");
		Writer.String(Identifier.GetClass(Program)->Definition()->AsNameCString());
	}

	void WriteAttributeIdentifierFunctionName(const uLang::CExprIdentifierFunction& Identifier) const
	{
		Writer.Key("name");
		Writer.String(Identifier._Function.AsNameCString());
	}

	void WriteAttributeIdentifierArchetypeName(const uLang::CExprArchetypeInstantiation& Identifier) const
	{
		Writer.Key("name");
		Writer.String(Identifier.GetClassOrInterface(Program)->AsNameCString());
	}

	void AppendUnexpectedAttributeExpressionGlitch(const uLang::CExpressionBase& Expression) const
	{
		Diagnostics.AppendGlitch(
			uLang::SGlitchResult(uLang::EDiagnostic::ErrToolchain_Injection, "Unexpected attribute expression"),
			&Expression);
	}

	/// <summary>
	/// Write the arguments for attributes such as @available {MinUploadedAtFNVersion := 3600} or @editable_number(float) {MinValue := option {0.000000}}
	/// </summary>
	/// <param name="Arguments"></param>
	void WriteAttributeArguments(const uLang::TSRefArray<uLang::CExpressionBase>& Arguments) const
	{
		Writer.Key("arguments");
		Writer.StartObject();
		for (const uLang::TSRef<uLang::CExpressionBase>& Argument : Arguments)
		{
			if (Argument->GetNodeType() == uLang::EAstNodeType::Definition)
			{
				// element:=value, element:valuedomain=value, element:=value
				WriteExpressionDefinition(static_cast<const uLang::CExprDefinition&>(*Argument));
			}
		}
		Writer.EndObject();
	}

	/// <summary>
	/// Write an expression definition of the form:
	///			element:valuedomain
	///			element:valuedomain=value
	///			element:=value
	/// </summary>
	/// <param name="Definition"></param>
	void WriteExpressionDefinition(const uLang::CExprDefinition& Definition) const
	{
		const uLang::TSPtr<uLang::CExpressionBase>& Element = Definition.Element();
		const uLang::TSPtr<uLang::CExpressionBase>& ValueDomain = Definition.ValueDomain();
		const uLang::TSPtr<uLang::CExpressionBase>& Value = Definition.Value();

		// element
		if (Element.IsValid() && Element->GetNodeType() == uLang::EAstNodeType::Identifier_Data)
		{
			const uLang::CExprIdentifierData& ElementData = static_cast<const uLang::CExprIdentifierData&>(*Element);

			Writer.Key(ElementData.GetName().AsCString());
			Writer.StartObject();

			// valuedomain
			if (ValueDomain.IsValid() && ValueDomain->GetNodeType() == uLang::EAstNodeType::Identifier_Class)
			{
				const uLang::CExprIdentifierClass& ValueDomainData = static_cast<const uLang::CExprIdentifierClass&>(*ValueDomain);
				Writer.Key("value_domain");
				Writer.String(ValueDomainData.GetClass(Program)->Definition()->AsNameCString());
			}

			// value
			if (Value.IsValid() && Value->GetNodeType() == uLang::EAstNodeType::Invoke_Type)
			{
				const uLang::CExprInvokeType& ValueType = static_cast<const uLang::CExprInvokeType&>(*Value);

				if (ValueType._Argument->GetNodeType() == uLang::EAstNodeType::Literal_Number)
				{
					WriteNumberValue(static_cast<const uLang::CExprNumber&>(*ValueType._Argument));
				}

				if (ValueType._Argument->GetNodeType() == uLang::EAstNodeType::Invoke_MakeOption)
				{
					WriteOptionValue(static_cast<const uLang::CExprMakeOption&>(*ValueType._Argument));
				}
			}
			Writer.EndObject();
		}
	}

	void WriteNumberValue(const uLang::CExprNumber& Number) const
	{
		Writer.Key("value");
		if (Number.IsFloat())
		{
			Writer.Double(Number.GetFloatValue());
		}
		else
		{
			Writer.Int64(Number.GetIntValue());
		}
	}

	void WriteOptionValue(const uLang::CExprMakeOption& Option) const
	{
		const uLang::CExpressionBase& OptionOperand = *Option.Operand();
		if (OptionOperand.GetNodeType() == uLang::EAstNodeType::Literal_Number)
		{
			WriteNumberValue(static_cast<const uLang::CExprNumber&>(OptionOperand));
		}
	}

	void WriteTypeReference(const uLang::CTypeBase& Type)
	{
		WriteNormalTypeReference(Type.GetNormalType());
	}

	void WriteNormalTypeReference(const uLang::CNormalType& NormalType)
	{
		Writer.StartObject();
		Writer.Key("id");
		switch (NormalType.GetKind())
		{
		case uLang::ETypeKind::False:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CFalseType>(), false));
			break;
		case uLang::ETypeKind::True:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CTrueType>(), false));
			break;
		case uLang::ETypeKind::Void:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CVoidType>(), false));
			break;
		case uLang::ETypeKind::Any:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CAnyType>(), false));
			break;
		case uLang::ETypeKind::Comparable:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CComparableType>(), false));
			break;
		case uLang::ETypeKind::Object:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CObjectType>(), false));
			break;
		case uLang::ETypeKind::Persistable:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CPersistableType>(), false));
			break;
		case uLang::ETypeKind::Castable:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteCastableType(NormalType.AsChecked<uLang::CCastableType>());
			break;
		case uLang::ETypeKind::Concrete:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteConcreteType(NormalType.AsChecked<uLang::CConcreteType>());
			break;
		case uLang::ETypeKind::Logic:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CLogicType>(), false));
			break;
		case uLang::ETypeKind::Int:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteIntType(NormalType.AsChecked<uLang::CIntType>());
			break;
		case uLang::ETypeKind::Rational:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CRationalType>(), false));
			break;
		case uLang::ETypeKind::Float:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteFloatType(NormalType.AsChecked<uLang::CFloatType>());
			break;
		case uLang::ETypeKind::Char8:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CChar8Type>(), false));
			break;
		case uLang::ETypeKind::Char32:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CChar32Type>(), false));
			break;
		case uLang::ETypeKind::Path:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CPathType>(), false));
			break;
		case uLang::ETypeKind::Range:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CRangeType>(), false));
			break;
		case uLang::ETypeKind::Class:
			Writer.Uint(GetID(*NormalType.AsChecked<uLang::CClass>()._Generalized, false));
			break;
		case uLang::ETypeKind::Module:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CModule>(), false));
			break;
		case uLang::ETypeKind::Enumeration:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CEnumeration>(), false));
			break;
		case uLang::ETypeKind::Union:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CUnion>(), false));
			break;
		case uLang::ETypeKind::Variable:
			Writer.Uint(GetID(NormalType.AsChecked<uLang::CTypeVariable>(), false));
			break;
		case uLang::ETypeKind::Unknown:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteUnknownType(NormalType.AsChecked<uLang::CUnknownType>());
			break;
		case uLang::ETypeKind::Array:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteArrayType(NormalType.AsChecked<uLang::CArrayType>());
			break;
		case uLang::ETypeKind::Generator:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteGeneratorType(NormalType.AsChecked<uLang::CGeneratorType>());
			break;
		case uLang::ETypeKind::Map:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteMapType(NormalType.AsChecked<uLang::CMapType>());
			break;
		case uLang::ETypeKind::Pointer:
			Writer.Int(-1);
			Writer.Key("extradata");
			WritePointerType(NormalType.AsChecked<uLang::CPointerType>());
			break;
		case uLang::ETypeKind::Reference:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteReferenceType(NormalType.AsChecked<uLang::CReferenceType>());
			break;
		case uLang::ETypeKind::Option:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteOptionType(NormalType.AsChecked<uLang::COptionType>());
			break;
		case uLang::ETypeKind::Type:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteTypeType(NormalType.AsChecked<uLang::CTypeType>());
			break;
		case uLang::ETypeKind::Tuple:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteTupleType(NormalType.AsChecked<uLang::CTupleType>());
			break;
		case uLang::ETypeKind::Function:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteFunctionType(NormalType.AsChecked<uLang::CFunctionType>());
			break;
		case uLang::ETypeKind::Named:
			Writer.Int(-1);
			Writer.Key("extradata");
			WriteNamedType(NormalType.AsChecked<uLang::CNamedType>());
			break;
		default:
			ULANG_UNREACHABLE();
		}
		Writer.EndObject();
	}

	void WriteNormalType(const uLang::CNormalType& NormalType)
	{
		switch (NormalType.GetKind())
		{
		case uLang::ETypeKind::Unknown:
			WriteUnknownType(NormalType.AsChecked<uLang::CUnknownType>());
			break;
		case uLang::ETypeKind::False:
			WriteGlobalType(NormalType.AsChecked<uLang::CFalseType>());
			break;
		case uLang::ETypeKind::True:
			WriteGlobalType(NormalType.AsChecked<uLang::CTrueType>());
			break;
		case uLang::ETypeKind::Void:
			WriteGlobalType(NormalType.AsChecked<uLang::CVoidType>());
			break;
		case uLang::ETypeKind::Any:
			WriteGlobalType(NormalType.AsChecked<uLang::CAnyType>());
			break;
		case uLang::ETypeKind::Comparable:
			WriteGlobalType(NormalType.AsChecked<uLang::CComparableType>());
			break;
		case uLang::ETypeKind::Object:
			WriteGlobalType(NormalType.AsChecked<uLang::CObjectType>());
			break;
		case uLang::ETypeKind::Persistable:
			WriteGlobalType(NormalType.AsChecked<uLang::CPersistableType>());
			break;
		case uLang::ETypeKind::Logic:
			WriteGlobalType(NormalType.AsChecked<uLang::CLogicType>());
			break;
		case uLang::ETypeKind::Castable:
			WriteCastableType(NormalType.AsChecked<uLang::CCastableType>());
			break;
		case uLang::ETypeKind::Concrete:
			WriteConcreteType(NormalType.AsChecked<uLang::CConcreteType>());
			break;
		case uLang::ETypeKind::Int:
			WriteIntType(NormalType.AsChecked<uLang::CIntType>());
			break;
		case uLang::ETypeKind::Rational:
			WriteGlobalType(NormalType.AsChecked<uLang::CRationalType>());
			break;
		case uLang::ETypeKind::Float:
			WriteFloatType(NormalType.AsChecked<uLang::CFloatType>());
			break;
		case uLang::ETypeKind::Char8:
			WriteGlobalType(NormalType.AsChecked<uLang::CChar8Type>());
			break;
		case uLang::ETypeKind::Char32:
			WriteGlobalType(NormalType.AsChecked<uLang::CChar32Type>());
			break;
		case uLang::ETypeKind::Path:
			WriteGlobalType(NormalType.AsChecked<uLang::CPathType>());
			break;
		case uLang::ETypeKind::Range:
			WriteGlobalType(NormalType.AsChecked<uLang::CRangeType>());
			break;
		case uLang::ETypeKind::Class:
			WriteClass(NormalType.AsChecked<uLang::CClass>());
			break;
		case uLang::ETypeKind::Module:
			WriteModule(NormalType.AsChecked<uLang::CModule>());
			break;
		case uLang::ETypeKind::Enumeration:
			WriteEnumeration(NormalType.AsChecked<uLang::CEnumeration>());
			break;
		case uLang::ETypeKind::Union:
			WriteUnion(NormalType.AsChecked<uLang::CUnion>());
			break;
		case uLang::ETypeKind::Array:
			WriteArrayType(NormalType.AsChecked<uLang::CArrayType>());
			break;
		case uLang::ETypeKind::Map:
			WriteMapType(NormalType.AsChecked<uLang::CMapType>());
			break;
		case uLang::ETypeKind::Generator:
			WriteGeneratorType(NormalType.AsChecked<uLang::CGeneratorType>());
			break;
		case uLang::ETypeKind::Pointer:
			WritePointerType(NormalType.AsChecked<uLang::CPointerType>());
			break;
		case uLang::ETypeKind::Reference:
			WriteReferenceType(NormalType.AsChecked<uLang::CReferenceType>());
			break;
		case uLang::ETypeKind::Option:
			WriteOptionType(NormalType.AsChecked<uLang::COptionType>());
			break;
		case uLang::ETypeKind::Type:
			WriteTypeType(NormalType.AsChecked<uLang::CTypeType>());
			break;
		case uLang::ETypeKind::Tuple:
			WriteTupleType(NormalType.AsChecked<uLang::CTupleType>());
			break;
		case uLang::ETypeKind::Function:
			WriteFunctionType(NormalType.AsChecked<uLang::CFunctionType>());
			break;
		case uLang::ETypeKind::Variable:
			WriteTypeVariable(NormalType.AsChecked<uLang::CTypeVariable>());
			break;
		case uLang::ETypeKind::Named:
			WriteNamedType(NormalType.AsChecked<uLang::CNamedType>());
			break;
		default:
			ULANG_UNREACHABLE();
		}
	}

	void WriteUnknownType(const uLang::CUnknownType& UnknownType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("unknown");
		Writer.Key("unknown");
		Writer.StartObject();
		Writer.EndObject();
		Writer.EndObject();
	}

	template <uLang::ETypeKind Kind>
	void WriteGlobalType(const uLang::CGlobalType<Kind>& Type)
	{
		Writer.StartObject();
		Writer.Key("id");
		Writer.Uint(GetID(Type, true));
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("primitive_type");
		uLang::CUTF8String Code = Type.AsCode();
		Writer.Key("primitive_type");
		Writer.StartObject();
		Writer.Key("name");
		Writer.String(Code.AsCString());
		Writer.EndObject();
		Writer.EndObject();
	}
	
	void WriteArrayType(const uLang::CArrayType& ArrayType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("array");
		Writer.Key("array");
		Writer.StartObject();
		Writer.Key("element");
		WriteTypeReference(*ArrayType.GetElementType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteGeneratorType(const uLang::CGeneratorType& GeneratorType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("generator");
		Writer.Key("generator");
		Writer.StartObject();
		Writer.Key("element");
		WriteTypeReference(*GeneratorType.GetElementType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteMapType(const uLang::CMapType& MapType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("map");
		Writer.Key("map");
		Writer.StartObject();
		Writer.Key("weak");
		Writer.Bool(MapType.IsWeak());
		Writer.Key("key");
		WriteTypeReference(*MapType.GetKeyType());
		Writer.Key("value");
		WriteTypeReference(*MapType.GetValueType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WritePointerType(const uLang::CPointerType& PointerType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("pointer");
		Writer.Key("pointer");
		Writer.StartObject();
		Writer.Key("value");
		WriteTypeReference(*PointerType.PositiveValueType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteReferenceType(const uLang::CReferenceType& ReferenceType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("reference");
		Writer.Key("reference");
		Writer.StartObject();
		Writer.Key("value");
		WriteTypeReference(*ReferenceType.PositiveValueType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteOptionType(const uLang::COptionType& OptionType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("option");
		Writer.Key("option");
		Writer.StartObject();
		Writer.Key("value");
		WriteTypeReference(*OptionType.GetValueType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteTypeType(const uLang::CTypeType& TypeType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("type");
		Writer.Key("type");
		Writer.StartObject();
		Writer.Key("subtype");
		WriteTypeReference(*TypeType.NegativeType());
		Writer.Key("supertype");
		WriteTypeReference(*TypeType.PositiveType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteTupleType(const uLang::CTupleType& TupleType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("tuple");
		Writer.Key("tuple");
		Writer.StartObject();
		Writer.Key("elements");
		Writer.StartArray();
		for (const uLang::CTypeBase* Element : TupleType.GetElements())
		{
			WriteTypeReference(*Element);
		}
		Writer.EndArray();
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteFunctionType(const uLang::CFunctionType& FunctionType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("function");
		Writer.Key("function");
		Writer.StartObject();
		Writer.Key("param");
		WriteTypeReference(FunctionType.GetParamsType());
		uLang::SEffectSet Effects = FunctionType.GetEffects();
		Writer.Key("effects");
		WriteFunctionEffectsStringsArray(Effects);
		Writer.Key("_return");
		WriteTypeReference(FunctionType.GetReturnType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteNamedType(const uLang::CNamedType& NamedType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("named");
		Writer.Key("named");
		Writer.StartObject();
		Writer.Key("name");
		Writer.String(NamedType.GetName().AsCString());
		Writer.Key("has_default_value");
		Writer.Bool(NamedType.HasValue());
		Writer.Key("value");
		WriteTypeReference(*NamedType.GetValueType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteCastableType(const uLang::CCastableType& CastableType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("castable");
		Writer.Key("castable");
		Writer.StartObject();
		Writer.Key("supertype");
		WriteTypeReference(CastableType.SuperType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteConcreteType(const uLang::CConcreteType& ConcreteType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("concrete");
		Writer.Key("concrete");
		Writer.StartObject();
		Writer.Key("supertype");
		WriteTypeReference(ConcreteType.SuperType());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteIntType(const uLang::CIntType& IntType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("int");
		Writer.Key("_int");
		Writer.StartObject();
		if (IntType.GetMin().IsFinite())
		{
			Writer.Key("min");
			Writer.Int64(IntType.GetMin().GetFiniteInt());
		}
		
		if (IntType.GetMax().IsFinite())
		{
			Writer.Key("max");
			Writer.Int64(IntType.GetMax().GetFiniteInt());
		}
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteFloatType(const uLang::CFloatType& FloatType)
	{
		Writer.StartObject();
		Writer.Key("kind");
		Writer.String("type");
		Writer.Key("tag");
		Writer.String("float");
		Writer.Key("_float");
		Writer.StartObject();
		Writer.Key("min");
		WriteDouble(FloatType.GetMin());
		Writer.Key("max");
		WriteDouble(FloatType.GetMax());
		Writer.EndObject();
		Writer.EndObject();
	}

	void WriteDouble(double Arg)
	{
		if (std::isnan(Arg))
		{
			Writer.String("NaN");
		}
		else if (Arg == std::numeric_limits<double>::infinity())
		{
			Writer.String("Infinity");
		}
		else if (Arg == -std::numeric_limits<double>::infinity())
		{
			Writer.String("-Infinity");
		}
		else
		{
			auto N = std::snprintf(nullptr, 0, "%g", Arg);
			auto BufferSize = N + 1;
			auto Buffer = static_cast<char*>(alloca(sizeof(char) * BufferSize));
			std::snprintf(Buffer, BufferSize, "%g", Arg);
			Writer.String(Buffer);
		}
	}

	unsigned int GetID(const uLang::CScope& Scope, bool Defined)
	{
		const uLang::CScope* I = &Scope;
		// Skip scopes that don't have meaning.
		while (I->GetKind() == uLang::CScope::EKind::Snippet)
		{
			I = I->GetParentScope();
		}
		if (I->GetKind() == uLang::CScope::EKind::ModulePart)
		{
			I = static_cast<const uLang::CModulePart*>(I)->GetModule();
		}
		return GetIDImpl(I, Defined);
	}

	unsigned int GetID(const uLang::CDataDefinition& Definition, bool Defined)
	{
		return GetIDImpl(&Definition, Defined);
	}

	unsigned int GetID(const uLang::CEnumeration& Enumeration, bool Defined)
	{
		return GetIDImpl(&Enumeration, Defined);
	}

	unsigned int GetID(const uLang::CModuleAlias& ModuleAlias, bool Defined)
	{
		return GetIDImpl(&ModuleAlias, Defined);
	}

	unsigned int GetID(const uLang::CTypeAlias& TypeAlias, bool Defined)
	{
		return GetIDImpl(&TypeAlias, Defined);
	}

	unsigned int GetID(const uLang::CTypeVariable& TypeVariable, bool Defined)
	{
		return GetIDImpl(&TypeVariable, Defined);
	}

	template <uLang::ETypeKind Kind>
	unsigned int GetID(const uLang::CGlobalType<Kind>& GlobalType, bool Defined)
	{
		return GetIDImpl(&GlobalType, Defined);
	}

	unsigned int GetIDImpl(const void* Arg, bool Defined)
	{
		auto Last = Identifiables.end();
		if (auto I = uLang::FindIf(Identifiables.begin(), Last, [=](const SIdentifiable& Identifiable) { return Identifiable.Key == Arg; }); I != Last)
		{
			I->Defined |= Defined;
			return I->Value;
		}
		unsigned int Result = CurrentID++;
		Identifiables.Add({Arg, Result, Defined});
		return Result;
	}

	const uLang::CSemanticProgram& Program;

	uLang::CDiagnostics& Diagnostics;
	
	bool bEpicInternal;

	bool bWriteQualifiers;

	TWriter& Writer;
	
	unsigned int CurrentID{0};

	struct SIdentifiable
	{
		const void* Key;
		unsigned int Value;
		bool Defined;
	};
	
	uLang::TArray<SIdentifiable> Identifiables;
};
}
}

void FVerseJsonInterfaceGen::operator()(const uLang::CSemanticProgram& Program, uLang::CDiagnostics& Diagnostics) const
{
	using namespace uLang;
	uLang::CUTF8String OutputFilePath;
	uLang::CUTF8String ManifestOutputFilePath;
	bool bEpicInternal = false;
	bool bWriteQualifiers = false;
	for (const uLang::CUTF8String& Switch : CommandLine::Get()._Switches)
	{
		CUTF8StringView SwitchValue;
		if (uLang::CmdLineUtils::ParseSwitchValue(Switch, "o", SwitchValue, true))
		{
			OutputFilePath = SwitchValue;
		}
		else if (uLang::CmdLineUtils::ParseSwitchValue(Switch, "epic_internal", SwitchValue, true))
		{
			bEpicInternal = true;
		}
		else if (uLang::CmdLineUtils::ParseSwitchValue(Switch, "decorated_values", SwitchValue, true))
		{
			bWriteQualifiers = true;
		}
		else if (uLang::CmdLineUtils::ParseSwitchValue(Switch, "manifest_o", SwitchValue, true))
		{
			ManifestOutputFilePath = SwitchValue;
		}
	}
	uLang::CUTF8StringBuilder Buffer;
	::Private::CUTF8StringOutputStream Stream(Buffer);
	rapidjson::Writer<
		::Private::CUTF8StringOutputStream,
		rapidjson::UTF8<>,
		rapidjson::UTF8<>,
		rapidjson::CrtAllocator,
		rapidjson::kWriteNanAndInfFlag> Writer(Stream);
	::Private::FImpl Impl(Program, Diagnostics, bEpicInternal, bWriteQualifiers, Writer);

	Impl.WriteProgram();
	uLang::CUTF8String Result = Buffer.MoveToString();
	if (OutputFilePath.IsEmpty())
	{
		std::puts(Result.AsCString());
	}
	else
	{
		CFileSystem FileSystem;
		if (!FileSystem.FileWrite(OutputFilePath.AsCString(), Result.AsCString(), Result.ByteLen()))
		{
			Diagnostics.AppendGlitch(SGlitchResult(
				uLang::EDiagnostic::ErrToolchain_Injection,
				uLang::CUTF8String("Failed to write JSON to file %s", OutputFilePath.AsCString())));
		}
	}

	// Write manifest file to facilitate API reference generation
	uLang::CUTF8StringBuilder ManifestBuffer;
	::Private::CUTF8StringOutputStream ManifestStream(ManifestBuffer);
	rapidjson::Writer<
		::Private::CUTF8StringOutputStream,
		rapidjson::UTF8<>,
		rapidjson::UTF8<>,
		rapidjson::CrtAllocator,
		rapidjson::kWriteNanAndInfFlag> ManifestWriter(ManifestStream);
	::Private::FManifestImpl ManifestImpl(ManifestWriter);
	
	ManifestImpl.WriteManifest(OutputFilePath);
	const uLang::CUTF8String ManifestResult = ManifestBuffer.MoveToString();
	if (ManifestOutputFilePath.IsFilled())
	{
		CFileSystem FileSystem;
		if (!FileSystem.FileWrite(ManifestOutputFilePath.AsCString(), ManifestResult.AsCString(), ManifestResult.ByteLen()))
		{
			Diagnostics.AppendGlitch(SGlitchResult(
				uLang::EDiagnostic::ErrToolchain_Injection,
				uLang::CUTF8String("Failed to write Manifest JSON to file %s", ManifestOutputFilePath.AsCString())));
		}
	}
}

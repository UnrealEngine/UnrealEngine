// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseDigestSourceMap.h"

#include "AutoRTFM.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "ULangUEUtils.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Digests/DigestUtils.h"
#include "uLang/Syntax/VstNode.h"
#include "uLang/Syntax/VstPrint.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseDigestSourceMap, Log, All);

namespace UE::Solaris::Private
{
static constexpr TCHAR Base64Digits[] = TEXT("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/");

static void AppendBase64VLQ(FString& Out, int32 Value)
{
	// NOTE: (yiliang.siew) See https://tc39.es/ecma426/#sec-base64-vlq for the algorithm.
	uint32 VLQ = Value < 0 ? ((static_cast<uint32>(-static_cast<int64>(Value)) << 1) | 1u) : (static_cast<uint32>(Value) << 1);
	do
	{
		uint32 Digit = VLQ & 31u;
		VLQ >>= 5;
		if (VLQ)
		{
			Digit |= 32u;
		}
		Out.AppendChar(Base64Digits[Digit]);
	} while (VLQ);
}

/// Converts zero-based row/byte-column positions of a text into zero-based row/UTF-16-column positions.
class FUTF16PositionConverter
{
public:
	explicit FUTF16PositionConverter(const uLang::CUTF8StringView& InText)
		: Text(InText)
	{
		LineOffsets.Add(0);
		for (const uLang::UTF8Char* Ch = Text._Begin; Ch != Text._End; ++Ch)
		{
			if (*Ch == '\n')
			{
				LineOffsets.Add(static_cast<int32>(Ch - Text._Begin) + 1);
			}
		}
	}

	uLang::STextPosition Convert(const uLang::STextPosition& Position) const
	{
		if (Position.IsInvalid() || !LineOffsets.IsValidIndex(static_cast<int32>(Position._Row)))
		{
			return Position;
		}
		const uLang::UTF8Char* LineBegin = Text._Begin + LineOffsets[static_cast<int32>(Position._Row)];
		const uLang::UTF8Char* ColumnEnd = FMath::Min(LineBegin + Position._Column, Text._End);
		uint32 UTF16Column = 0;
		for (const uLang::UTF8Char* Ch = LineBegin; Ch < ColumnEnd; ++Ch)
		{
			if ((*Ch & 0xC0) != 0x80)
			{
				UTF16Column += (*Ch >= 0xF0) ? 2u : 1u;
			}
		}
		return uLang::STextPosition{._Row = Position._Row, ._Column = UTF16Column};
	}

private:
	uLang::CUTF8StringView Text;
	TArray<int32> LineOffsets;
};

struct FDigestDefinition
{
	FString Key;
	FString Name;
	uLang::STextPosition DefinitionBegin;
	uLang::STextPosition NameBegin;
};

AUTORTFM_DISABLE static void AppendPrettyPrintedNode(uLang::CUTF8StringBuilder& Builder, const ::Verse::Vst::TNodeRef<::Verse::Vst::Node>& Node)
{
	if (!Node->IsA<::Verse::Vst::Clause>())
	{
		Builder.Append(::Verse::PrettyPrintVst(Node));
		return;
	}
	Builder.Append('(');
	for (int32 Index = 0; Index < Node->GetChildCount(); ++Index)
	{
		if (Index > 0)
		{
			Builder.Append(',');
		}
		AppendPrettyPrintedNode(Builder, Node->GetChildren()[Index]);
	}
	Builder.Append(')');
}

/// Returns the identifier of the definition that will be navigated to using the source map.
AUTORTFM_DISABLE static const ::Verse::Vst::Identifier* GetDefinitionIdentifierToLookup(const ::Verse::Vst::Node& Lhs, uLang::CUTF8StringBuilder& OutSignature)
{
	using namespace ::Verse::Vst;
	const Node* Current = &Lhs;
	for (;;)
	{
		if (const TypeSpec* TypeSpecNode = Current->AsNullable<TypeSpec>())
		{
			if (TypeSpecNode->GetChildCount() != 2)
			{
				return nullptr;
			}
			Current = TypeSpecNode->GetChildren()[0];
		}
		else if (const Mutation* MutationNode = Current->AsNullable<Mutation>())
		{
			Current = MutationNode->Child();
		}
		else if (const Where* WhereNode = Current->AsNullable<Where>())
		{
			Current = WhereNode->GetChildren()[0];
		}
		else if (const PrePostCall* CallNode = Current->AsNullable<PrePostCall>())
		{
			const Identifier* Name = nullptr;
			for (const TNodeRef<Node>& Child : CallNode->GetChildren())
			{
				const PrePostCall::Op Op = Child->GetTag<PrePostCall::Op>();
				if (Op == PrePostCall::SureCall || Op == PrePostCall::FailCall)
				{
					AppendPrettyPrintedNode(OutSignature, Child);
				}
				else if (const Identifier* ChildIdentifier = Child->AsNullable<Identifier>())
				{
					Name = ChildIdentifier;
				}
			}
			return Name;
		}
		else
		{
			return Current->AsNullable<Identifier>();
		}
	}
}

AUTORTFM_DISABLE static void CollectDefinitions(const ::Verse::Vst::Node& Parent, const uLang::CUTF8String& ParentPath, const uLang::CUTF8String& ParentVersePath, const FUTF16PositionConverter& Converter, TArray<FDigestDefinition>& OutDefinitions, const bool bInEnumeration = false)
{
	using namespace ::Verse::Vst;
	for (const TNodeRef<Node>& Child : Parent.GetChildren())
	{
		if (Child->IsA<Comment>())
		{
			continue;
		}
		const Node* DeclarationNode = nullptr;
		const Node* ValueNode = nullptr;
		if (const Definition* DefinitionNode = Child->AsNullable<Definition>())
		{
			DeclarationNode = &*DefinitionNode->GetOperandLeft();
			ValueNode = &*DefinitionNode->GetOperandRight();
		}
		else if (const Mutation* MutationNode = Child->AsNullable<Mutation>(); Child->IsA<TypeSpec>() || (MutationNode && MutationNode->Child()->IsA<TypeSpec>()))
		{
			DeclarationNode = &*Child;
		}
		else if (bInEnumeration && Parent.IsA<Clause>() && Child->IsA<Identifier>())
		{
			DeclarationNode = &*Child;
		}
		else
		{
			CollectDefinitions(*Child, ParentPath, ParentVersePath, Converter, OutDefinitions, bInEnumeration);
			continue;
		}

		uLang::CUTF8StringBuilder Signature;
		const Identifier* Name = GetDefinitionIdentifierToLookup(*DeclarationNode, Signature);
		if (!Name)
		{
			if (ValueNode)
			{
				CollectDefinitions(*ValueNode, ParentPath, ParentVersePath, Converter, OutDefinitions);
			}
			continue;
		}

		uLang::CUTF8StringBuilder PathBuilder(ParentPath);
		PathBuilder.Append('/');
		if (Name->IsQualified())
		{
			uLang::CUTF8StringBuilder QualificationBuilder;
			AppendPrettyPrintedNode(QualificationBuilder, Name->GetQualification());
			uLang::CUTF8String Qualification = QualificationBuilder.MoveToString();
			if (Qualification != ParentVersePath)
			{
				PathBuilder.Append('(');
				PathBuilder.Append(Qualification);
				PathBuilder.Append(uLang::CUTF8StringView(":)"));
			}
		}
		PathBuilder.Append(Name->GetSourceText());
		uLang::CUTF8String Path = PathBuilder.MoveToString();
		const uLang::CUTF8String VersePath("%s/%s", ParentVersePath.AsCString(), Name->GetSourceText().AsCString());

		FDigestDefinition& Entry = OutDefinitions.Emplace_GetRef();
		Entry.Key = FULangConversionUtils::ULangStrToFString(Path) + FULangConversionUtils::ULangStrToFString(Signature.MoveToString());
		Entry.Name = FULangConversionUtils::ULangStrToFString(Name->GetSourceText());
		Entry.DefinitionBegin = Converter.Convert(Child->Whence().GetBegin());
		Entry.NameBegin = Converter.Convert(Name->Whence().GetBegin());

		if (ValueNode)
		{
			const Clause* ValueClause = ValueNode->AsNullable<Clause>();
			const Macro* ValueMacro = ValueClause && ValueClause->GetChildCount() == 1 ? ValueClause->GetChildren()[0]->AsNullable<Macro>() : ValueNode->AsNullable<Macro>();
			const Identifier* MacroName = ValueMacro ? ValueMacro->GetName()->AsNullable<Identifier>() : nullptr;
			CollectDefinitions(*ValueNode, Path, VersePath, Converter, OutDefinitions, MacroName && MacroName->GetSourceText() == uLang::CUTF8StringView("enum"));
		}
	}
}

AUTORTFM_DISABLE static bool CollectDigestDefinitions(const uLang::CUTF8String& Text, const uLang::CUTF8String& VersePath, TArray<FDigestDefinition>& OutDefinitions)
{
	::Verse::Vst::TNodeRef<::Verse::Vst::Snippet> Vst = ::Verse::Vst::TNodeRef<::Verse::Vst::Snippet>::New();
	uLang::TSPtr<uLang::CDiagnostics> Diagnostics;
	if (uLang::IsCompileFailure(uLang::DigestUtils::ParseTextToVstSnippet(Text, Vst, Diagnostics)))
	{
		return false;
	}
	FString RootPath = FULangConversionUtils::ULangStrToFString(VersePath);
	while (RootPath.RemoveFromEnd(TEXT("/")))
	{
	}
	const FUTF16PositionConverter Converter(Text.ToStringView());
	const uLang::CUTF8String RootPathUtf8 = FULangConversionUtils::FStringToULangStr(RootPath);
	CollectDefinitions(*Vst, RootPathUtf8, RootPathUtf8, Converter, OutDefinitions);
	return true;
}

struct FSegment
{
	/// Position in the filtered digest.
	uLang::STextPosition Generated;
	/// Position in the source that Generated maps to.
	uLang::STextPosition Original;
	/// Index into the source map's sources of the source that Original is in.
	int32 SourceIndex;
	/// Index into the source map's names of the definition's name, or INDEX_NONE if the segment is not at the name.
	int32 NameIndex;
};

template <typename ValueType>
struct TCaseSensitiveStringKeyFuncs : BaseKeyFuncs<TPair<FString, ValueType>, FString>
{
	static const FString& GetSetKey(const TPair<FString, ValueType>& Element)
	{
		return Element.Key;
	}
	static bool Matches(const FString& A, const FString& B)
	{
		return A.Equals(B, ESearchCase::CaseSensitive);
	}
	static uint32 GetKeyHash(const FString& Key)
	{
		return FCrc::StrCrc32<TCHAR>(*Key);
	}
};
}

AUTORTFM_DISABLE uint32 ConvertToUTF16Column(const uLang::CUTF8StringView& Text, const uint32 Row, const uint32 ByteColumn)
{
	return UE::Solaris::Private::FUTF16PositionConverter(Text).Convert(uLang::STextPosition{._Row = Row, ._Column = ByteColumn})._Column;
}

AUTORTFM_DISABLE bool GenerateVerseDigestSourceMap(const FString& GeneratedFileName, const uLang::CUTF8String& GeneratedText, const uLang::CUTF8String& GeneratedVersePath, const TArray<FVerseDigestSourceMapSource>& Sources, FString& OutSourceMap)
{
	using namespace UE::Solaris::Private;

	OutSourceMap.Reset();

	struct FSourceDefinition
	{
		int32 SourceIndex;
		uLang::STextPosition DefinitionBegin;
		uLang::STextPosition NameBegin;
	};
	TMap<FString, TArray<FSourceDefinition>, FDefaultSetAllocator, TCaseSensitiveStringKeyFuncs<TArray<FSourceDefinition>>> SourceDefinitions;
	for (int32 SourceIndex = 0; SourceIndex < Sources.Num(); ++SourceIndex)
	{
		TArray<FDigestDefinition> Definitions;
		if (!CollectDigestDefinitions(Sources[SourceIndex].Text, Sources[SourceIndex].VersePath, Definitions))
		{
			UE_LOGF(LogVerseDigestSourceMap, Warning, "The source: %ls could not be parsed; its definitions will not be source mapped.", *Sources[SourceIndex].Path);
			continue;
		}
		for (const FDigestDefinition& Definition : Definitions)
		{
			TArray<FSourceDefinition>& Matches = SourceDefinitions.FindOrAdd(Definition.Key);
			if (Matches.IsEmpty() || Matches.Last().SourceIndex != SourceIndex)
			{
				Matches.Add(FSourceDefinition{SourceIndex, Definition.DefinitionBegin, Definition.NameBegin});
			}
		}
	}

	TArray<FDigestDefinition> GeneratedDefinitions;
	if (!CollectDigestDefinitions(GeneratedText, GeneratedVersePath, GeneratedDefinitions))
	{
		UE_LOGF(LogVerseDigestSourceMap, Warning, "The filtered digest: %ls could not be parsed; no source map will be generated for it.", *GeneratedFileName);
		return false;
	}

	TArray<FString> Names;
	TMap<FString, int32, FDefaultSetAllocator, TCaseSensitiveStringKeyFuncs<int32>> NameIndices;
	TArray<FSegment> Segments;
	for (const FDigestDefinition& Definition : GeneratedDefinitions)
	{
		const TArray<FSourceDefinition>* Matches = SourceDefinitions.Find(Definition.Key);
		if (!Matches)
		{
			continue;
		}
		int32 NameIndex;
		if (const int32* ExistingNameIndex = NameIndices.Find(Definition.Name))
		{
			NameIndex = *ExistingNameIndex;
		}
		else
		{
			NameIndex = Names.Add(Definition.Name);
			NameIndices.Add(Definition.Name, NameIndex);
		}
		for (const FSourceDefinition& Source : *Matches)
		{
			if (Definition.DefinitionBegin != Definition.NameBegin)
			{
				Segments.Add(FSegment{Definition.DefinitionBegin, Source.DefinitionBegin, Source.SourceIndex, INDEX_NONE});
			}
			Segments.Add(FSegment{Definition.NameBegin, Source.NameBegin, Source.SourceIndex, NameIndex});
		}
	}
	if (Segments.IsEmpty())
	{
		return false;
	}
	Segments.StableSort([](const FSegment& Lhs, const FSegment& Rhs) { return Lhs.Generated < Rhs.Generated; });

	FString Mappings;
	uint32 CurrentLine = 0;
	int32 PreviousGeneratedColumn = 0;
	int32 PreviousSourceIndex = 0;
	int32 PreviousOriginalLine = 0;
	int32 PreviousOriginalColumn = 0;
	int32 PreviousNameIndex = 0;
	bool bFirstSegmentOnLine = true;
	for (const FSegment& Segment : Segments)
	{
		while (CurrentLine < Segment.Generated._Row)
		{
			Mappings.AppendChar(TEXT(';'));
			++CurrentLine;
			PreviousGeneratedColumn = 0;
			bFirstSegmentOnLine = true;
		}
		if (!bFirstSegmentOnLine)
		{
			Mappings.AppendChar(TEXT(','));
		}
		bFirstSegmentOnLine = false;

		AppendBase64VLQ(Mappings, static_cast<int32>(Segment.Generated._Column) - PreviousGeneratedColumn);
		AppendBase64VLQ(Mappings, Segment.SourceIndex - PreviousSourceIndex);
		AppendBase64VLQ(Mappings, static_cast<int32>(Segment.Original._Row) - PreviousOriginalLine);
		AppendBase64VLQ(Mappings, static_cast<int32>(Segment.Original._Column) - PreviousOriginalColumn);
		PreviousGeneratedColumn = static_cast<int32>(Segment.Generated._Column);
		PreviousSourceIndex = Segment.SourceIndex;
		PreviousOriginalLine = static_cast<int32>(Segment.Original._Row);
		PreviousOriginalColumn = static_cast<int32>(Segment.Original._Column);
		if (Segment.NameIndex != INDEX_NONE)
		{
			AppendBase64VLQ(Mappings, Segment.NameIndex - PreviousNameIndex);
			PreviousNameIndex = Segment.NameIndex;
		}
	}

	TArray<TSharedPtr<FJsonValue>> SourcesJson;
	for (const FVerseDigestSourceMapSource& Source : Sources)
	{
		SourcesJson.Add(MakeShared<FJsonValueString>(Source.Path));
	}
	TArray<TSharedPtr<FJsonValue>> NamesJson;
	for (const FString& Name : Names)
	{
		NamesJson.Add(MakeShared<FJsonValueString>(Name));
	}

	const TSharedRef<FJsonObject> SourceMap = MakeShared<FJsonObject>();
	SourceMap->SetNumberField(TEXT("version"), 3);
	SourceMap->SetStringField(TEXT("file"), GeneratedFileName);
	SourceMap->SetArrayField(TEXT("sources"), SourcesJson);
	SourceMap->SetArrayField(TEXT("names"), NamesJson);
	SourceMap->SetStringField(TEXT("mappings"), Mappings);

	const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&OutSourceMap);
	if (!FJsonSerializer::Serialize(SourceMap, Writer))
	{
		OutSourceMap.Reset();
		return false;
	}
	return true;
}

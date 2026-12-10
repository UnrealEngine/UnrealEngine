// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialUMSLCodeHighlighter.h"

#include "Materials/MaterialAggregate.h"
#include "Materials/MaterialExpressionUMSL.h"
#include "Materials/UMSLCompiler.h"
#include "Styling/AppStyle.h"
#include "Text/HLSLSyntaxHighlighterMarshaller.h"
#include "Text/HLSLSyntaxTokenizer.h"

namespace UE::MaterialEditor
{

namespace Private
{

// Tokenizes UMSL with the operators of HLSL, which also delimit its comments and strings, but highlights only the words
// of UMSL: its keywords, its builtins, its object types and the aggregates of the UMSL expression (e.g. pow, Fresnel,
// Texture2D, FMaterialAttributes). The words only HLSL has, e.g. while, void or #define, stay plain: the compiler rejects
// them.
class FUMSLSyntaxTokenizer : public FHlslSyntaxTokenizer
{
public:
	FUMSLSyntaxTokenizer()
	{
		Keywords.Reset();

		// Words are matched between operators, so a qualified builtin, e.g. UE::Fresnel, is matched by its name.
		const FUMSLVocabulary& Vocabulary = FUMSLCompiler::GetVocabulary();
		for (const TArray<FStringView>* Words : { &Vocabulary.Keywords, &Vocabulary.BuiltinNames, &Vocabulary.ObjectTypes })
		{
			for (FStringView Word : *Words)
			{
				Keywords.AddUnique(FString(Word));
			}
		}
		for (const UMaterialAggregate* Aggregate : UMaterialExpressionUMSL::GetCodeAggregates())
		{
			Keywords.AddUnique(FUMSLCompiler::GetAggregateTypeName(Aggregate->GetFName()));
		}
	}

	virtual void Process(TArray<FTokenizedLine>& OutTokenizedLines, const FString& Input) override
	{
		FHlslSyntaxTokenizer::Process(OutTokenizedLines, Input);

		for (FTokenizedLine& Line : OutTokenizedLines)
		{
			TArray<FToken>& Tokens = Line.Tokens;
			for (int32 Index = 1; Index < Tokens.Num(); ++Index)
			{
				FToken& Previous = Tokens[Index - 1];
				FToken& Token = Tokens[Index];
				if (Previous.Type != ETokenType::Literal || Previous.Range.IsEmpty() || Token.Range.IsEmpty())
				{
					continue;
				}
				const TCHAR PreviousLast = Input[Previous.Range.EndIndex - 1];
				const TCHAR TokenFirst = Input[Token.Range.BeginIndex];

				// Words start at letters only, so a word starting with an underscore, e.g. _float, reads as '_' then the
				// keyword float. A keyword right after a character of a word is part of it.
				if (Token.Type == ETokenType::Syntax && TChar<TCHAR>::IsAlpha(TokenFirst) && TChar<TCHAR>::IsIdentifier(PreviousLast))
				{
					Token.Type = ETokenType::Literal;
					continue;
				}

				// An escaped quote or backslash of a string is one token with its backslash: a lone quote would end the
				// string, and what follows it, e.g. /*, would read as code.
				if (Previous.Range.Len() == 1 && PreviousLast == TEXT('\\') && (TokenFirst == TEXT('"') || TokenFirst == TEXT('\\')))
				{
					Previous.Range.EndIndex++;
					Token.Range.BeginIndex++;
					if (Token.Range.IsEmpty())
					{
						Tokens.RemoveAt(Index);
						--Index;
					}
				}
			}
		}
	}
};

class FUMSLSyntaxHighlighterMarshaller : public FHLSLSyntaxHighlighterMarshaller
{
public:
	explicit FUMSLSyntaxHighlighterMarshaller(const FSyntaxTextStyle& InSyntaxTextStyle)
		: FHLSLSyntaxHighlighterMarshaller(MakeShared<FUMSLSyntaxTokenizer>(), InSyntaxTextStyle)
	{
	}
};

} // namespace Private

TSharedRef<FHLSLSyntaxHighlighterMarshaller> CreateUMSLCodeHighlighter()
{
	FHLSLSyntaxHighlighterMarshaller::FSyntaxTextStyle CodeStyle(
		FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.SourceCode.Normal"),
		FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.SourceCode.Operator"),
		FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.SourceCode.Keyword"),
		FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.SourceCode.String"),
		FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.SourceCode.Number"),
		FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.SourceCode.Comment"),
		FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.SourceCode.PreProcessorKeyword"),
		FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.SourceCode.Error"));
	return MakeShared<Private::FUMSLSyntaxHighlighterMarshaller>(CodeStyle);
}

FString NormalizeCodeLineBreaks(FString Code)
{
	Code.ReplaceInline(TEXT("\r\n"), TEXT("\n"), ESearchCase::CaseSensitive);
	return Code;
}

} // namespace UE::MaterialEditor

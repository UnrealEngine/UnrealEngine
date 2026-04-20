// Copyright Epic Games, Inc. All Rights Reserved.

#include "CapabilitiesInlParser.h"

#include "Elements/Framework/TypedElementQueryCapabilities.h"

namespace UE::Editor::DataStorage::Debug
{
	namespace InlParser
	{
		/**
		 * Indexed line view into an inl content string.
		 * Content[0] == '\n', so .inl line 1 starts at offset 1 (LineStarts[0] == 1).
		 */
		struct FInlContent
		{
			explicit FInlContent(FAnsiStringView InContent) : Content(InContent)
			{
				LineStarts.Add(1);
				for (int32 CharIndex = 1; CharIndex < Content.Len(); ++CharIndex)
				{
					if (Content[CharIndex] == '\n')
					{
						LineStarts.Add(CharIndex + 1);
					}
				}
			}

			bool IsValid() const
			{
				return Content.Len() >= 2;
			}

			int32 NumLines() const
			{
				return LineStarts.Num();
			}

			FAnsiStringView GetLine(int32 LineNumber) const
			{
				if (LineNumber < 1 || LineNumber > LineStarts.Num())
				{
					return {};
				}
				const int32 Start = LineStarts[LineNumber - 1];
				int32 End = (LineNumber < LineStarts.Num()) ? LineStarts[LineNumber] - 1 : Content.Len();
				while (End > Start && Content[End - 1] == '\r')
				{
					--End;
				}
				return Content.Mid(Start, End - Start);
			}

			FAnsiStringView Content;
			TArray<int32> LineStarts;
		};

		/** Returns true for characters that may appear in a C++ identifier. */
		static bool IsIdentChar(ANSICHAR Character)
		{
			return
				(Character >= 'a' && Character <= 'z') ||
				(Character >= 'A' && Character <= 'Z') ||
				(Character >= '0' && Character <= '9') ||
				Character == '_';
		}

		/** Splits a trimmed argument list string into (TypeString, NameString) pairs. */
		static void ParseArgList(TArray<TPair<FAnsiStringView, FAnsiStringView>>& OutArgs, FAnsiStringView ArgsStr)
		{
			if (ArgsStr.IsEmpty())
			{
				return;
			}
			int32 ArgStart = 0;
			int32 AngleBracketDepth = 0;
			int32 ParenthesisDepth = 0;
			const int32 ArgsStrLen = ArgsStr.Len();
			for (int32 CharIndex = 0; CharIndex <= ArgsStrLen; ++CharIndex)
			{
				const ANSICHAR Character = (CharIndex < ArgsStrLen) ? ArgsStr[CharIndex] : ','; // virtual ',' at end
				if (Character == '<')
				{
					++AngleBracketDepth;
				}
				else if (Character == '>')
				{
					--AngleBracketDepth;
				}
				else if (Character == '(')
				{
					++ParenthesisDepth;
				}
				else if (Character == ')')
				{
					--ParenthesisDepth;
				}
				else if (Character == ',' && AngleBracketDepth == 0 && ParenthesisDepth == 0)
				{
					FAnsiStringView CurrentArgument = ArgsStr.Mid(ArgStart, CharIndex - ArgStart).TrimStartAndEnd();
					ArgStart = CharIndex + 1;
					if (!CurrentArgument.IsEmpty())
					{
						int32 ArgumentNameEnd = CurrentArgument.Len();
						int32 ArgumentNameStart = ArgumentNameEnd;
						while (ArgumentNameStart > 0 && IsIdentChar(CurrentArgument[ArgumentNameStart - 1]))
						{
							--ArgumentNameStart;
						}
						OutArgs.Add(
							{
								CurrentArgument.Left(ArgumentNameStart).TrimEnd(),
								CurrentArgument.Mid(ArgumentNameStart)
							});
					}
				}
			}
		}

		/**
		 * Parses a trimmed function-declaration line into its components.
		 * Returns false when the line does not look like a function declaration.
		 */
		static bool ParseFuncDecl(FAnsiStringView& OutReturn, FAnsiStringView& OutName,
		                          TArray<TPair<FAnsiStringView, FAnsiStringView>>& OutArgs, bool& OutIsConst,
		                          FAnsiStringView Declaration)
		{
			// Strip "inline " prefix
			if (Declaration.StartsWith("inline "))
			{
				Declaration = Declaration.Mid(7).TrimStart();
			}

			// Find opening '('
			int32 OpenParenthesisIndex = -1;
			const int32 DeclarationLen = Declaration.Len();
			for (int32 CharIndex = 0; CharIndex < DeclarationLen; ++CharIndex)
			{
				if (Declaration[CharIndex] == '(')
				{
					OpenParenthesisIndex = CharIndex;
					break;
				}
			}
			if (OpenParenthesisIndex < 0)
			{
				return false;
			}

			// Find matching closing ')' via depth tracking
			int32 ParenthesisNestingDepth = 1;
			int32 CloseParenthesisIndex = -1;
			for (int32 CharIndex = OpenParenthesisIndex + 1; CharIndex < DeclarationLen; ++CharIndex)
			{
				if (Declaration[CharIndex] == '(')
				{
					++ParenthesisNestingDepth;
				}
				else if (Declaration[CharIndex] == ')')
				{
					--ParenthesisNestingDepth;
					if (ParenthesisNestingDepth == 0)
					{
						CloseParenthesisIndex = CharIndex;
						break;
					}
				}
			}
			if (CloseParenthesisIndex < 0)
			{
				return false;
			}

			// Before '(': "ReturnType FuncName" — extract name as rightmost identifier
			FAnsiStringView Before = Declaration.Left(OpenParenthesisIndex).TrimEnd();
			int32 NameEnd = Before.Len();
			int32 NameStart = NameEnd;
			while (NameStart > 0 && IsIdentChar(Before[NameStart - 1]))
			{
				--NameStart;
			}
			if (NameStart == NameEnd)
			{
				return false;
			}

			OutName = Before.Mid(NameStart, NameEnd - NameStart);
			OutReturn = Before.Left(NameStart).TrimEnd();

			// Const qualifier: look for 'const' after the closing ')'
			FAnsiStringView After = Declaration.Mid(CloseParenthesisIndex + 1).TrimStart();
			OutIsConst = After.StartsWith("const");

			ParseArgList(
				OutArgs,
				Declaration.Mid(OpenParenthesisIndex + 1, CloseParenthesisIndex - OpenParenthesisIndex - 1).TrimStartAndEnd());
			return true;
		}

		/**
		 * Scans backward from LineNumber and stores a non-owning view into Content
		 * covering the doc-comment block immediately before the item's source line.
		 */
		static FAnsiStringView AttachDocCommentToItem(FAnsiStringView& OutDocComment, int32 LineNumber, const FInlContent& InlContent)
		{
			if (LineNumber <= 1)
			{
				return {};
			}

			// __LINE__ on multi-line macro calls captures the last physical line.
			// Skip any continuation lines (ending with \) so we start above the call.
			int32 StartScanLine = LineNumber - 1;
			while (StartScanLine >= 1)
			{
				FAnsiStringView Trimmed = InlContent.GetLine(StartScanLine).TrimStartAndEnd();
				if (Trimmed.EndsWith("\\"))
				{
					--StartScanLine;
				}
				else
				{
					break;
				}
			}

			// Scan backward for a closing '*/'; bail at macro/preprocessor/brace boundaries.
			int32 CommentEndLine = INDEX_NONE;
			for (int32 ScanLine = StartScanLine; ScanLine >= 1; --ScanLine)
			{
				FAnsiStringView Trimmed = InlContent.GetLine(ScanLine).TrimStartAndEnd();
				if (Trimmed.IsEmpty())
				{
					continue;
				}
				if (Trimmed.EndsWith("*/"))
				{
					CommentEndLine = ScanLine;
					break;
				}
				if (Trimmed.StartsWith("ConstFunction") || Trimmed.StartsWith("Function") ||
				    Trimmed.StartsWith("CapabilityStart") || Trimmed.StartsWith("CapabilityEnd") ||
				    Trimmed[0] == '#' || Trimmed[0] == '}')
				{
					break;
				}
			}
			if (CommentEndLine == INDEX_NONE)
			{
				return {};
			}

			// Scan backward from CommentEndLine to find the opening '/**'.
			int32 CommentStartLine = CommentEndLine;
			while (CommentStartLine > 1 &&
			       !InlContent.GetLine(CommentStartLine).TrimStartAndEnd().StartsWith("/**"))
			{
				--CommentStartLine;
			}
			if (!InlContent.GetLine(CommentStartLine).TrimStartAndEnd().StartsWith("/**"))
			{
				return {};
			}

			const int32 StartOffset = InlContent.LineStarts[CommentStartLine - 1];
			int32 EndOffset = (CommentEndLine < InlContent.NumLines())
			    ? InlContent.LineStarts[CommentEndLine] - 1
				: InlContent.Content.Len();
			while (EndOffset > StartOffset &&
			       (InlContent.Content[EndOffset - 1] == '\r' || InlContent.Content[EndOffset - 1] == '\n'))
			{
				--EndOffset;
			}
			OutDocComment = InlContent.Content.Mid(StartOffset, EndOffset - StartOffset);
			return OutDocComment;
		}

		/** Extracts the capability name from a "CapabilityStart(Name, ...)" line. */
		static FAnsiStringView ExtractCapabilityName(FAnsiStringView Line)
		{
			constexpr int32 PrefixLength = 16; // strlen("CapabilityStart(")
			if (!Line.StartsWith("CapabilityStart("))
			{
				return {};
			}
			FAnsiStringView LineAfterPrefix = Line.Mid(PrefixLength);
			int32 CommaIndex = -1;
			const int32 LineAfterPrefixLen = LineAfterPrefix.Len();
			for (int32 CharIndex = 0; CharIndex < LineAfterPrefixLen; ++CharIndex)
			{
				if (LineAfterPrefix[CharIndex] == ',')
				{
					CommaIndex = CharIndex;
					break;
				}
			}
			return CommaIndex >= 0 ? LineAfterPrefix.Left(CommaIndex).TrimStartAndEnd() : FAnsiStringView{};
		}

		/** Extracts the template parameter list from a "template<Params>" line. */
		static FAnsiStringView ExtractTemplateParams(FAnsiStringView Line)
		{
			int32 AngleBracketDepth = 0;
			int32 TemplateParamsStart = -1;
			int32 TemplateParamsEnd = -1;
			const int32 LineLen = Line.Len();
			for (int32 CharIndex = 0; CharIndex < LineLen; ++CharIndex)
			{
				if (Line[CharIndex] == '<')
				{
					if (AngleBracketDepth == 0)
					{
						TemplateParamsStart = CharIndex + 1;
					}
					++AngleBracketDepth;
				}
				else if (Line[CharIndex] == '>')
				{
					--AngleBracketDepth;
					if (AngleBracketDepth == 0)
					{
						TemplateParamsEnd = CharIndex;
						break;
					}
				}
			}
			return (TemplateParamsStart >= 0 && TemplateParamsEnd >= TemplateParamsStart)
			    ? Line.Mid(TemplateParamsStart, TemplateParamsEnd - TemplateParamsStart) : FAnsiStringView{};
		}

		/**
		 * Parses DeclarationLine as a wrapper function declaration and builds a new FFunctionItem.
		 * Returns null when the line cannot be parsed as a function declaration.
		 */
		static bool TryBuildWrapperItem(
		    FAnsiStringView DeclarationLine, FAnsiStringView TemplateParams, int32 LineNumber,
		    FFunctionItem& OutItem)
		{
			FAnsiStringView ReturnType, FunctionName;
			TArray<TPair<FAnsiStringView, FAnsiStringView>> Args;
			bool bIsConst = false;
			if (ParseFuncDecl(ReturnType, FunctionName, Args, bIsConst, DeclarationLine))
			{
				OutItem = FFunctionItem{ FunctionName, ReturnType, MoveTemp(Args), TemplateParams, LineNumber, bIsConst };
				return true;
			}
			return false;
		}

	} // namespace InlParser

	// -----------------------------------------------------------------------

	FCapabilitiesInlParser::FCapabilitiesInlParser(FAnsiStringView InlContent)
		: RawContent(InlContent)
	{
	}

	FCapabilitiesDocument FCapabilitiesInlParser::Parse()
	{
		BuildTree();
		InlParser::FInlContent InlContent(RawContent);
		if (InlContent.IsValid())
		{
			ParseWrappers(InlContent);
			AttachDocComments(InlContent);
		}
		return FCapabilitiesDocument{ MoveTemp(Items) };
	}

	void FCapabilitiesInlParser::BuildTree()
	{
		using namespace Queries;

		int32 CurrentCapabilityIndex = INDEX_NONE;
		bool bNextFunctionIsDeprecated = false;

		auto AddFunctionIfNotDeprecated = [&](FFunctionItem Item)
			{
				if (!bNextFunctionIsDeprecated)
				{
					Items[CurrentCapabilityIndex].Functions.Add(MoveTemp(Item));
				}
				bNextFunctionIsDeprecated = false;
			};

		#define MakeArg(Type, Name) TPair<FAnsiStringView, FAnsiStringView>{ #Type, #Name }

		#define CapabilityStart(Name, Flags) \
			Items.Add(FCapabilityItem{ \
				#Name, \
				EnumHasAnyFlags((Flags), EContextCapabilityFlags::SupportsSingle), \
				EnumHasAnyFlags((Flags), EContextCapabilityFlags::SupportsBatch), \
				__LINE__ \
			}); \
			CurrentCapabilityIndex = Items.Num() - 1;

		#define CapabilityEnd(Name)

		#define ConstFunction0(Cap, Ret, Func) \
			AddFunctionIfNotDeprecated(FFunctionItem{ #Func, #Ret, {}, {}, __LINE__, true });
		#define ConstFunction1(Cap, Ret, Func, Arg1) \
			AddFunctionIfNotDeprecated(FFunctionItem{ #Func, #Ret, { MakeArg Arg1 }, {}, __LINE__, true });
		#define ConstFunction2(Cap, Ret, Func, Arg1, Arg2) \
			AddFunctionIfNotDeprecated(FFunctionItem{ #Func, #Ret, { MakeArg Arg1, MakeArg Arg2 }, {}, __LINE__, true });
		#define ConstFunction3(Cap, Ret, Func, Arg1, Arg2, Arg3) \
			AddFunctionIfNotDeprecated(FFunctionItem{ #Func, #Ret, { MakeArg Arg1, MakeArg Arg2, MakeArg Arg3 }, {}, __LINE__, true });
		#define Function1(Cap, Ret, Func, Arg1) \
			AddFunctionIfNotDeprecated(FFunctionItem{ #Func, #Ret, { MakeArg Arg1 }, {}, __LINE__, false });
		#define Function2(Cap, Ret, Func, Arg1, Arg2) \
			AddFunctionIfNotDeprecated(FFunctionItem{ #Func, #Ret, { MakeArg Arg1, MakeArg Arg2 }, {}, __LINE__, false });
		#define Function3(Cap, Ret, Func, Arg1, Arg2, Arg3) \
			AddFunctionIfNotDeprecated(FFunctionItem{ #Func, #Ret, { MakeArg Arg1, MakeArg Arg2, MakeArg Arg3 }, {}, __LINE__, false });

		#define DeprecatedFunction(Version, Msg) bNextFunctionIsDeprecated = true;
		#include "Elements/Framework/TypedElementQueryCapabilities.inl"

		#undef DeprecatedFunction
		#undef MakeArg
		#undef CapabilityStart
		#undef CapabilityEnd
		#undef ConstFunction0
		#undef ConstFunction1
		#undef ConstFunction2
		#undef ConstFunction3
		#undef Function1
		#undef Function2
		#undef Function3
	}

	void FCapabilitiesInlParser::ParseWrappers(const InlParser::FInlContent& InlContent)
	{
		TMap<FAnsiStringView, int32> CapabilityMap;
		for (int32 CapabilityIndex = 0; CapabilityIndex < Items.Num(); ++CapabilityIndex)
		{
			CapabilityMap.Add(Items[CapabilityIndex].Name, CapabilityIndex);
		}

		enum class EState : uint8 
		{ 
			Outside, 
			InCapability, 
			InWrappers, 
			InFunctionBody
		};
		
		EState State = EState::Outside;
		int32 CurrentCapabilityIndex = INDEX_NONE;
		int32 BraceDepth = 0;
		FAnsiStringView CurrentTemplate;
		bool bNextIsDeprecated = false;

		for (int32 LineNumber = 1; LineNumber <= InlContent.NumLines(); ++LineNumber)
		{
			FAnsiStringView Line = InlContent.GetLine(LineNumber).TrimStartAndEnd();
			if (Line.IsEmpty())
			{
				continue;
			}

			if (State == EState::InFunctionBody)
			{
				const int32 LineLen = Line.Len();
				for (int32 CharIndex = 0; CharIndex < LineLen; ++CharIndex)
				{
					if (Line[CharIndex] == '{')
					{
						++BraceDepth;
					}
					else if (Line[CharIndex] == '}')
					{
						--BraceDepth;
						if (BraceDepth == 0)
						{
							State = EState::InWrappers;
						}
					}
				}
				continue;
			}

			if (State == EState::Outside)
			{
				const FAnsiStringView CapabilityName = InlParser::ExtractCapabilityName(Line);
				if (!CapabilityName.IsEmpty())
				{
					if (const int32* Found = CapabilityMap.Find(CapabilityName))
					{
						CurrentCapabilityIndex = *Found;
						State = EState::InCapability;
					}
				}
			}
			else if (State == EState::InCapability)
			{
				if (Line.StartsWith("CapabilityEnd("))
				{
					State = EState::Outside;
					CurrentCapabilityIndex = INDEX_NONE;
				}
				else if (Line.StartsWith("#if defined(WithWrappers)"))
				{
					State = EState::InWrappers;
					BraceDepth = 0;
					CurrentTemplate = {};
					bNextIsDeprecated = false;
				}
			}
			else if (State == EState::InWrappers)
			{
				if (Line.StartsWith("#endif"))
				{
					State = EState::InCapability;
				}
				else if (Line.StartsWith("CapabilityEnd("))
				{
					// Safety fallback in case #endif was missing
					State = EState::Outside;
					CurrentCapabilityIndex = INDEX_NONE;
				}
				else if (Line.StartsWith("DeprecatedFunction("))
				{
					bNextIsDeprecated = true;
				}
				else if (Line.StartsWith("template<"))
				{
					CurrentTemplate = InlParser::ExtractTemplateParams(Line);
				}
				else if (Line[0] == '{')
				{
					BraceDepth = 1;
					bool bClosed = false;
					const int32 LineLen = Line.Len();
					for (int32 CharIndex = 1; CharIndex < LineLen; ++CharIndex)
					{
						if (Line[CharIndex] == '{')
						{
							++BraceDepth;
						}
						else if (Line[CharIndex] == '}')
						{
							--BraceDepth;
							if (BraceDepth == 0)
							{
								bClosed = true;
								break;
							}
						}
					}
					if (!bClosed)
					{
						State = EState::InFunctionBody;
					}
				}
				else if (Line[0] != '/' && Line[0] != '*' && Line[0] != '#')
				{
					bool bHasOpenParenthesis = false;
					const int32 LineLen = Line.Len();
					for (int32 CharIndex = 0; CharIndex < LineLen; ++CharIndex)
					{
						if (Line[CharIndex] == '(')
						{
							bHasOpenParenthesis = true;
							break;
						}
					}

					if (bHasOpenParenthesis)
					{
						if (!bNextIsDeprecated && CurrentCapabilityIndex != INDEX_NONE)
						{
							FFunctionItem Item;
							if (InlParser::TryBuildWrapperItem(Line, CurrentTemplate, LineNumber, Item))
							{
								Items[CurrentCapabilityIndex].Functions.Add(MoveTemp(Item));
							}
						}
						bNextIsDeprecated = false;
						CurrentTemplate = {};
					}
				}
			}
		}
	}

	void FCapabilitiesInlParser::AttachDocComments(const InlParser::FInlContent& InlContent)
	{
		for (FCapabilityItem& Capability : Items)
		{
			InlParser::AttachDocCommentToItem(Capability.DocComment, Capability.LineNumber, InlContent);
			for (FFunctionItem& Function : Capability.Functions)
			{
				InlParser::AttachDocCommentToItem(Function.DocComment, Function.LineNumber, InlContent);
			}
		}
	}


	FString FCapabilitiesInlParser::DocCommentToText(FAnsiStringView Comment)
	{
		if (Comment.IsEmpty())
		{
			return {};
		}

		FString Result;
		const int32 CommentLen = Comment.Len();
		Result.Reserve(CommentLen);
		int32 ReadPosition = 0;
		bool bFirst = true;

		while (ReadPosition < CommentLen)
		{
			int32 LineEnd = ReadPosition;
			while (LineEnd < CommentLen && Comment[LineEnd] != '\n')
			{
				++LineEnd;
			}

			int32 End = LineEnd;
			while (End > ReadPosition && Comment[End - 1] == '\r')
			{
				--End;
			}

			int32 Start = ReadPosition;
			while (Start < End && (Comment[Start] == ' ' || Comment[Start] == '\t'))
			{
				++Start;
			}

			FAnsiStringView Line = Comment.Mid(Start, End - Start);

			// Strip /** prefix (opening delimiter, with or without content after it)
			if (Line.StartsWith("/**"))
			{
				Line = Line.Mid(3).TrimStart();
			}

			// Strip */ suffix (closing delimiter, with or without content before it)
			if (Line.EndsWith("*/"))
			{
				Line = Line.Left(Line.Len() - 2).TrimEnd();
			}

			// Strip leading "* " or bare "*" from body lines
			if (Line.StartsWith("* "))
			{
				Line = Line.Mid(2);
			}
			else if (!Line.IsEmpty() && Line[0] == '*')
			{
				Line = Line.Mid(1);
			}

			if (!Line.IsEmpty())
			{
				if (!bFirst)
				{
					// Join lines with a space; skip it if the previous character was already a slash
					// (e.g. a URL or path split across lines) to avoid an awkward extra space.
					if (Result.IsEmpty() || Result[Result.Len() - 1] != TEXT('/'))
					{
						Result += TEXT(' ');
					}
				}
				for (int32 CharIndex = 0; CharIndex < Line.Len(); ++CharIndex)
				{
					Result.AppendChar(static_cast<TCHAR>(static_cast<uint8>(Line[CharIndex])));
				}
				bFirst = false;
			}

			ReadPosition = LineEnd + 1;
		}

		return Result;
	}

	FString FCapabilitiesInlParser::BuildSignatureText(const FFunctionItem& Item)
	{
		FString Signature;
		if (!Item.TemplateParams.IsEmpty())
		{
			Signature += TEXT("template<");
			Signature += FString(Item.TemplateParams);
			Signature += TEXT("> ");
		}
		Signature += FString(Item.ReturnType);
		Signature += TEXT(" ");
		Signature += FString(Item.Name);
		Signature += TEXT("(");
		for (int32 ArgIndex = 0; ArgIndex < Item.Args.Num(); ++ArgIndex)
		{
			if (ArgIndex > 0)
			{
				Signature += TEXT(", ");
			}
			Signature += FString(Item.Args[ArgIndex].Key);
			if (!Item.Args[ArgIndex].Value.IsEmpty())
			{
				Signature += TEXT(" ");
				Signature += FString(Item.Args[ArgIndex].Value);
			}
		}
		Signature += TEXT(")");
		if (Item.bIsConst)
		{
			Signature += TEXT(" const");
		}
		return Signature;
	}

} // namespace UE::Editor::DataStorage::Debug

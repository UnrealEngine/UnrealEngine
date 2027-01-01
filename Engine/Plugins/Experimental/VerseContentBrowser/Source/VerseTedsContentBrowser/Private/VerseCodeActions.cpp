// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseCodeActions.h"

#include "VerseAssetUtils.h"
#include "VerseFileUtils.h"

#include "Algo/AnyOf.h"
#include "Algo/Find.h"
#include "Api/VerseCodeModelQuery.h"
#include "Api/VerseCodeModelSource.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/VersePath.h"
#include "CoreGlobals.h"
#include "Documents/VerseSourceDocument.h"
#include "Documents/VerseSourceDocumentSubsystem.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Logging/LogMacros.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Nodes/VerseCodeModelField.h"
#include "Nodes/VerseCodeModelFunction.h"
#include "Nodes/VerseCodeModelVerseModule.h"
#include "SourceControlHelpers.h"
#include "SourceControlOperations.h"
#include "Types/VerseCodeModelPath.h"
#include "VerseCodeModel.h"
#include "VerseCodeModelSourceControl.h"
#include "VerseCodeModelSubsystem.h"
#include "VerseEditScope.h"

#define LOCTEXT_NAMESPACE "VerseCodeActions"

DEFINE_LOG_CATEGORY_STATIC(LogVerseCodeActions, Log, All);

namespace VerseContentBrowser
{
	namespace Private
	{
		/** A line of a text. End is the offset before the line break, and Next is the offset after it */
		struct FTextLine
		{
			int32 Start = 0;
			int32 End = 0;
			int32 Next = 0;
		};

		static TArray<FTextLine> SplitTextLines(FStringView Text)
		{
			TArray<FTextLine> Lines;
			int32 Start = 0;
			while (Start < Text.Len())
			{
				int32 End = Start;
				while (End < Text.Len() && Text[End] != TEXT('\n') && Text[End] != TEXT('\r'))
				{
					++End;
				}
				int32 Next = End;
				if (Next < Text.Len() && Text[Next] == TEXT('\r'))
				{
					++Next;
				}
				if (Next < Text.Len() && Text[Next] == TEXT('\n'))
				{
					++Next;
				}
				Lines.Add({ Start, End, Next });
				Start = Next;
			}
			return Lines;
		}

		static bool IsIdentifierChar(TCHAR Char)
		{
			return Char < 128 && (FChar::IsAlnum(Char) || Char == TEXT('_'));
		}

		/** Returns true when Text holds Name as a whole identifier, such as `UI` in `UI := module` but not in `GUI` */
		static bool ContainsVerseName(FStringView Text, FStringView Name)
		{
			for (int32 Start = Text.Find(Name, 0, ESearchCase::CaseSensitive); Start != INDEX_NONE; Start = Text.Find(Name, Start + 1, ESearchCase::CaseSensitive))
			{
				const int32 End = Start + Name.Len();
				if ((Start == 0 || !IsIdentifierChar(Text[Start - 1])) && (End == Text.Len() || !IsIdentifierChar(Text[End])))
				{
					return true;
				}
			}
			return false;
		}

		static int32 CountIndent(FStringView Line)
		{
			int32 Indent = 0;
			while (Indent < Line.Len() && (Line[Indent] == TEXT(' ') || Line[Indent] == TEXT('\t')))
			{
				++Indent;
			}
			return Indent;
		}

		/** Returns the offset after the character literal which opens at Start of Text, such as '{' or '\{', or Start when none opens there */
		static int32 SkipVerseChar(FStringView Text, int32 Start)
		{
			if (Start + 2 < Text.Len() && Text[Start + 1] != TEXT('\\') && Text[Start + 2] == TEXT('\''))
			{
				return Start + 3;
			}
			if (Start + 3 < Text.Len() && Text[Start + 1] == TEXT('\\') && Text[Start + 3] == TEXT('\''))
			{
				return Start + 4;
			}
			return Start;
		}

		/**
		 * Returns the offset after the string which opens with the quote at Start of Text, or the offset of the end of its line when the string
		 * does not close on its line. Skips each escaped character, and the code of each interpolation in braces with its strings and its
		 * character literals, as in "a{F("}", '}')}b"
		 */
		static int32 SkipVerseString(FStringView Text, int32 Start)
		{
			int32 InterpolationDepth = 0;
			int32 Index = Start + 1;
			for (; Index < Text.Len() && Text[Index] != TEXT('\n') && Text[Index] != TEXT('\r'); ++Index)
			{
				const TCHAR Char = Text[Index];
				if (Char == TEXT('\\'))
				{
					++Index;
				}
				else if (InterpolationDepth == 0 && Char == TEXT('"'))
				{
					return Index + 1;
				}
				else if (InterpolationDepth > 0 && Char == TEXT('"'))
				{
					Index = SkipVerseString(Text, Index) - 1;
				}
				else if (InterpolationDepth > 0 && Char == TEXT('\''))
				{
					Index = FMath::Max(Index, SkipVerseChar(Text, Index) - 1);
				}
				else if (Char == TEXT('{'))
				{
					++InterpolationDepth;
				}
				else if (InterpolationDepth > 0 && Char == TEXT('}'))
				{
					--InterpolationDepth;
				}
			}
			return FMath::Min(Index, Text.Len());
		}

		static bool IsLineBreakChar(TCHAR Char)
		{
			return Char == TEXT('\n') || Char == TEXT('\r');
		}

		/**
		 * The comment readers below copy the private ones of the Verse Code Model (SkipComment and its helpers), so a delete reads the comments
		 * as the Verse Code Model does. Returns true when `<#` at Offset of Text opens a block comment. `<#>` opens an indented comment
		 */
		static bool StartsBlockComment(FStringView Text, int32 Offset)
		{
			return Offset + 1 < Text.Len() && Text[Offset] == TEXT('<') && Text[Offset + 1] == TEXT('#') && (Offset + 2 >= Text.Len() || Text[Offset + 2] != TEXT('>'));
		}

		static bool StartsIndentedComment(FStringView Text, int32 Offset)
		{
			return Offset + 2 < Text.Len() && Text[Offset] == TEXT('<') && Text[Offset + 1] == TEXT('#') && Text[Offset + 2] == TEXT('>');
		}

		static int32 SkipBlockComment(FStringView Text, int32 Offset);

		/**
		 * Returns the offset of the end of the line comment at Offset of Text: the line break of its line, or of the line where a block comment
		 * opened in it closes. `<#>` is text in a comment
		 */
		static int32 SkipLineComment(FStringView Text, int32 Offset)
		{
			int32 Index = Offset + 1;
			while (Index < Text.Len() && !IsLineBreakChar(Text[Index]))
			{
				if (StartsIndentedComment(Text, Index))
				{
					Index += 3;
				}
				else if (StartsBlockComment(Text, Index))
				{
					Index = SkipBlockComment(Text, Index);
				}
				else
				{
					++Index;
				}
			}
			return Index;
		}

		/**
		 * Returns the offset after the block comment which opens at Offset of Text, or the length of Text when it does not close. A block comment
		 * can hold other block comments, and a line comment in it runs to the end of its line
		 */
		static int32 SkipBlockComment(FStringView Text, int32 Offset)
		{
			int32 Index = Offset + 2;
			while (Index < Text.Len())
			{
				if (Text[Index] == TEXT('#'))
				{
					if (Index + 1 < Text.Len() && Text[Index + 1] == TEXT('>'))
					{
						return Index + 2;
					}
					Index = SkipLineComment(Text, Index);
				}
				else if (StartsIndentedComment(Text, Index))
				{
					Index += 3;
				}
				else if (StartsBlockComment(Text, Index))
				{
					Index = SkipBlockComment(Text, Index);
				}
				else
				{
					++Index;
				}
			}
			return Text.Len();
		}

		/**
		 * Returns the offset of the end of the indented comment which opens at Offset of Text with `<#>`: the rest of its line, and each line
		 * below it which is blank or indented deeper than its own line, such as `X:int = 1 <#> note` and the indented lines under it
		 */
		static int32 SkipIndentedComment(FStringView Text, int32 Offset)
		{
			int32 LineStart = Offset;
			while (LineStart > 0 && !IsLineBreakChar(Text[LineStart - 1]))
			{
				--LineStart;
			}
			const int32 Indent = CountIndent(Text.Mid(LineStart, Offset - LineStart));
			int32 Index = SkipLineComment(Text, Offset + 2);
			while (Index < Text.Len())
			{
				int32 NextLine = Index;
				while (NextLine < Text.Len() && IsLineBreakChar(Text[NextLine]))
				{
					++NextLine;
				}
				const int32 NextIndent = CountIndent(Text.RightChop(NextLine));
				const int32 NextContent = NextLine + NextIndent;
				const bool bIsBlank = NextContent >= Text.Len() || IsLineBreakChar(Text[NextContent]);
				if (NextLine >= Text.Len() || (!bIsBlank && NextIndent <= Indent))
				{
					break;
				}
				Index = NextContent;
				while (Index < Text.Len() && !IsLineBreakChar(Text[Index]))
				{
					++Index;
				}
			}
			return Index;
		}

		/** Returns the offset after the comment of any form which starts at Offset of Text, or Offset when no comment starts there */
		static int32 SkipComment(FStringView Text, int32 Offset)
		{
			if (StartsIndentedComment(Text, Offset))
			{
				return SkipIndentedComment(Text, Offset);
			}
			if (StartsBlockComment(Text, Offset))
			{
				return SkipBlockComment(Text, Offset);
			}
			return Offset < Text.Len() && Text[Offset] == TEXT('#') ? SkipLineComment(Text, Offset) : Offset;
		}

		/** The comments of the lines of a text, with one flag for each line */
		struct FCommentLines
		{
			/** True for a line with no code */
			TBitArray<> NoCode;

			/** True for a line which ends inside a comment which goes on to the next line, such as a block comment <# #> */
			TBitArray<> EndsInComment;

			/** The text with a space in place of each character of its comments, so each offset of its code stays. The line breaks stay */
			FString Code;
		};

		/** Returns the comments of Lines, the lines of Text */
		static FCommentLines FindCommentLines(FStringView Text, TConstArrayView<FTextLine> Lines)
		{
			FCommentLines Comments{ .NoCode = TBitArray<>(false, Lines.Num()), .EndsInComment = TBitArray<>(false, Lines.Num()), .Code = FString(Text) };
			// The start and the end of each comment, in the order of Text
			TArray<TPair<int32, int32>> CommentRanges;
			for (int32 Index = 0; Index < Text.Len(); )
			{
				// A string ends with its line, and a # or a <# in it is text, as in a character literal such as '#'
				if (Text[Index] == TEXT('"'))
				{
					Index = SkipVerseString(Text, Index);
					continue;
				}
				if (Text[Index] == TEXT('\''))
				{
					Index = FMath::Max(Index + 1, SkipVerseChar(Text, Index));
					continue;
				}
				const int32 CommentEnd = SkipComment(Text, Index);
				if (CommentEnd == Index)
				{
					++Index;
					continue;
				}
				CommentRanges.Emplace(Index, CommentEnd);
				for (; Index < CommentEnd; ++Index)
				{
					if (!IsLineBreakChar(Text[Index]))
					{
						Comments.Code[Index] = TEXT(' ');
					}
				}
			}
			int32 RangeIndex = 0;
			for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
			{
				const FTextLine& Line = Lines[LineIndex];
				Comments.NoCode[LineIndex] = FStringView(Comments.Code).Mid(Line.Start, Line.End - Line.Start).TrimStartAndEnd().IsEmpty();
				while (RangeIndex < CommentRanges.Num() && CommentRanges[RangeIndex].Value <= Line.End)
				{
					++RangeIndex;
				}
				Comments.EndsInComment[LineIndex] = Line.End < Line.Next && RangeIndex < CommentRanges.Num() && CommentRanges[RangeIndex].Key <= Line.End;
			}
			return Comments;
		}

		static bool IsUsingLine(FStringView Line)
		{
			const FStringView Trimmed = Line.TrimStart();
			return Trimmed.StartsWith(TEXTVIEW("using"), ESearchCase::CaseSensitive) && Trimmed.Len() > 5 && !IsIdentifierChar(Trimmed[5]);
		}

		/**
		 * Chops the group which opens at the start of InOutText with <, ( or {, such as <public>, with the spaces after it. A group can hold
		 * other groups, such as (t:subtype(comparable)). Returns false when the group does not close on the line
		 */
		static bool ChopBracketGroup(FStringView& InOutText)
		{
			const TCHAR Open = InOutText[0];
			const TCHAR CloseChar = Open == TEXT('<') ? TEXT('>') : Open == TEXT('(') ? TEXT(')') : TEXT('}');
			int32 Depth = 0;
			for (int32 Index = 0; Index < InOutText.Len(); ++Index)
			{
				// A bracket in a string or a character literal is text, as in @doc("Hold (left click")
				if (InOutText[Index] == TEXT('"'))
				{
					Index = SkipVerseString(InOutText, Index) - 1;
				}
				else if (InOutText[Index] == TEXT('\''))
				{
					Index = FMath::Max(Index, SkipVerseChar(InOutText, Index) - 1);
				}
				else if (InOutText[Index] == Open)
				{
					++Depth;
				}
				else if (InOutText[Index] == CloseChar)
				{
					--Depth;
					if (Depth == 0)
					{
						InOutText.RightChopInline(Index + 1);
						InOutText.TrimStartInline();
						return true;
					}
				}
			}
			return false;
		}

		/**
		 * Chops the groups in angle brackets and in parentheses at the start of InOutText, such as <public>(t:type), with the spaces around
		 * them. Returns false when a group does not close on the line
		 */
		static bool ChopBracketGroups(FStringView& InOutText)
		{
			for (InOutText.TrimStartInline(); InOutText.StartsWith(TEXT('<')) || InOutText.StartsWith(TEXT('(')); )
			{
				if (!ChopBracketGroup(InOutText))
				{
					return false;
				}
			}
			return true;
		}

		/**
		 * Chops the attributes at the start of InOutText, such as `@editable` or `@category("Weapons")`, with the spaces after them. Returns
		 * false when the arguments of an attribute do not close on the line
		 */
		static bool ChopAttributes(FStringView& InOutText)
		{
			while (InOutText.StartsWith(TEXT('@')))
			{
				int32 NameEnd = 1;
				while (NameEnd < InOutText.Len() && IsIdentifierChar(InOutText[NameEnd]))
				{
					++NameEnd;
				}
				InOutText.RightChopInline(NameEnd);
				InOutText.TrimStartInline();
				if ((InOutText.StartsWith(TEXT('(')) || InOutText.StartsWith(TEXT('{'))) && !ChopBracketGroup(InOutText))
				{
					return false;
				}
			}
			return true;
		}

		/** The kinds of definition which a declaration search looks for */
		static TConstArrayView<FStringView> GetDeclarationKindWords(EVerseDeclarationKind Kind)
		{
			static constexpr FStringView DefinitionWords[] = { TEXTVIEW("class"), TEXTVIEW("interface"), TEXTVIEW("struct") };
			static constexpr FStringView ModuleWords[] = { TEXTVIEW("module") };
			return Kind == EVerseDeclarationKind::Module ? TConstArrayView<FStringView>(ModuleWords) : TConstArrayView<FStringView>(DefinitionWords);
		}

		/** The form of the body of a declaration, as its line shows it */
		enum class EDeclarationBodyForm : uint8
		{
			/** An indented body after a colon, such as `enemy := class:` */
			Indented,

			/** A body in braces which opens on the line, such as `rock := class{}` */
			Braces,

			/** A body in braces which opens on the next line of code, after `EState := module` */
			BracesOnNextLine,

			/** A body which the text edit cannot cut, such as code after the kind on its line */
			Unknown,
		};

		/** The start of the body of a declaration on its line */
		struct FDeclarationBody
		{
			EDeclarationBodyForm Form = EDeclarationBodyForm::Indented;

			/** The offset of the brace in the line for Braces, else INDEX_NONE */
			int32 OpenBrace = INDEX_NONE;
		};

		/**
		 * Returns the body of the declaration on LineCode of a definition of Kind named Name, such as `enemy<public> := class<concrete>(base):`,
		 * `@editable rock := class{}` or `Guns := module:`. LineCode is a line of FCommentLines::Code, with a space in place of each comment
		 * character. Unset when LineCode declares no such definition, also for a definition of another kind
		 */
		static TOptional<FDeclarationBody> FindDeclarationBody(FStringView LineCode, FStringView Name, EVerseDeclarationKind Kind)
		{
			FStringView Rest = LineCode.RightChop(CountIndent(LineCode));
			if (!ChopAttributes(Rest) || !Rest.StartsWith(Name, ESearchCase::CaseSensitive) || (Rest.Len() > Name.Len() && IsIdentifierChar(Rest[Name.Len()])))
			{
				return {};
			}
			Rest.RightChopInline(Name.Len());
			// The specifiers of the name, such as <public>, and the parameters of a parametric type, such as (t:type)
			if (!ChopBracketGroups(Rest) || !Rest.StartsWith(TEXTVIEW(":=")))
			{
				return {};
			}
			Rest.RightChopInline(2);
			Rest.TrimStartInline();
			const FStringView* KindWord = Algo::FindByPredicate(GetDeclarationKindWords(Kind), [&Rest](FStringView Candidate)
			{
				return Rest.StartsWith(Candidate, ESearchCase::CaseSensitive) && (Rest.Len() == Candidate.Len() || !IsIdentifierChar(Rest[Candidate.Len()]));
			});
			if (!KindWord)
			{
				return {};
			}
			// The comments are spaces, so a colon before a comment counts, as in `thing := class: <# note #>`
			FStringView Code = Rest.RightChop(KindWord->Len());
			// The specifiers and the parents of the kind can hold braces, such as class<scoped{/MyGame}>(base){}
			if (!ChopBracketGroups(Code))
			{
				return FDeclarationBody{ .Form = EDeclarationBodyForm::Unknown };
			}
			if (Code.StartsWith(TEXT(':')) && Code.RightChop(1).TrimStartAndEnd().IsEmpty())
			{
				return FDeclarationBody{ .Form = EDeclarationBodyForm::Indented };
			}
			if (Code.StartsWith(TEXT('{')))
			{
				// Code ends where LineCode ends, so its length gives the offset of the brace in LineCode
				return FDeclarationBody{ .Form = EDeclarationBodyForm::Braces, .OpenBrace = LineCode.Len() - Code.Len() };
			}
			// A declaration of the name which the edit cannot cut still declares it, so a delete refuses it and does not leave it behind
			return FDeclarationBody{ .Form = Code.TrimEnd().IsEmpty() ? EDeclarationBodyForm::BracesOnNextLine : EDeclarationBodyForm::Unknown };
		}

		/** Returns the count of the opening braces of Code less the count of its closing braces. Skips the braces of strings and character literals */
		static int32 CountBraceDepthChange(FStringView Code)
		{
			int32 Change = 0;
			for (int32 Index = 0; Index < Code.Len(); ++Index)
			{
				if (Code[Index] == TEXT('"'))
				{
					Index = SkipVerseString(Code, Index) - 1;
				}
				else if (Code[Index] == TEXT('\''))
				{
					Index = FMath::Max(Index, SkipVerseChar(Code, Index) - 1);
				}
				else if (Code[Index] == TEXT('{'))
				{
					++Change;
				}
				else if (Code[Index] == TEXT('}'))
				{
					--Change;
				}
			}
			return Change;
		}

		/**
		 * Returns the offset of the brace which closes the brace at OpenBrace in Code, a text of FCommentLines::Code. Skips the braces of strings
		 * and character literals. INDEX_NONE when no brace closes it
		 */
		static int32 FindClosingBrace(FStringView Code, int32 OpenBrace)
		{
			int32 Depth = 0;
			for (int32 Index = OpenBrace; Index < Code.Len(); ++Index)
			{
				if (Code[Index] == TEXT('"'))
				{
					Index = SkipVerseString(Code, Index) - 1;
				}
				else if (Code[Index] == TEXT('\''))
				{
					Index = FMath::Max(Index, SkipVerseChar(Code, Index) - 1);
				}
				else if (Code[Index] == TEXT('{'))
				{
					++Depth;
				}
				else if (Code[Index] == TEXT('}'))
				{
					--Depth;
					if (Depth == 0)
					{
						return Index;
					}
				}
			}
			return INDEX_NONE;
		}

		/** Reads the file at FilePath into OutText. Returns false and logs a warning when the read fails */
		static bool LoadVerseFile(const FString& FilePath, FString& OutText)
		{
			if (!FFileHelper::LoadFileToString(OutText, *FilePath))
			{
				UE_LOGF(LogVerseCodeActions, Warning, "Could not read '%ls'.", *FilePath);
				return false;
			}
			return true;
		}

		/** Tells the open Verse text editor of the file at FilePath to read the file again, as the delete writes the file around it */
		static void NotifyVerseFileWritten(const FString& FilePath)
		{
			if (UVerseSourceDocumentSubsystem* Documents = UVerseSourceDocumentSubsystem::Get())
			{
				Documents->NotifyFileWritten(FilePath);
			}
		}

		/**
		 * Empties the open Verse text editor of the deleted file at FilePath, as NotifyFileWritten reads only a file on disk. A save of the old
		 * text of the editor would write the deleted code again. The delete refuses a file with unsaved text in the editor, so the editor follows
		 * the empty text
		 */
		static void NotifyVerseFileDeleted(const FString& FilePath)
		{
			const UVerseSourceDocumentSubsystem* Documents = UVerseSourceDocumentSubsystem::Get();
			if (const TSharedPtr<FVerseSourceDocument> Document = Documents ? Documents->FindDocument(FPaths::ConvertRelativePathToFull(FilePath)) : nullptr)
			{
				Document->SetSavedText(FString(), FPlatformTime::Seconds());
			}
		}

		/**
		 * Opens each file of FilePaths which source control lists for edit, in one call, so a write reaches the pending changelist. A writable
		 * file can be closed in source control, as in a workspace which leaves each file writable. A file which source control does not list
		 * stays out of it, such as a file of the Intermediate folder. Returns false when source control cannot open a file which it lists
		 */
		static bool CheckOutVerseFiles(const TArray<FString>& FilePaths)
		{
			if (!USourceControlHelpers::IsEnabled())
			{
				return true;
			}
			ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
			TArray<FSourceControlStateRef> States;
			if (Provider.GetState(FilePaths, States, EStateCacheUsage::ForceUpdate) != ECommandResult::Succeeded)
			{
				UE_LOGF(LogVerseCodeActions, Warning, "Source control could not read the state of '%ls'.", *FString::Join(FilePaths, TEXT("', '")));
				return false;
			}
			TArray<FString> FilesToCheckOut;
			for (const FSourceControlStateRef& State : States)
			{
				if (!State->IsSourceControlled() || State->IsCheckedOut() || State->IsAdded())
				{
					continue;
				}
				if (!State->CanCheckout())
				{
					UE_LOGF(LogVerseCodeActions, Warning, "Source control cannot check out '%ls'.", *State->GetFilename());
					return false;
				}
				FilesToCheckOut.Add(State->GetFilename());
			}
			if (!FilesToCheckOut.IsEmpty() && Provider.Execute(ISourceControlOperation::Create<FCheckOut>(), FilesToCheckOut) != ECommandResult::Succeeded)
			{
				UE_LOGF(LogVerseCodeActions, Warning, "Source control could not check out '%ls'.", *FString::Join(FilesToCheckOut, TEXT("', '")));
				return false;
			}
			return true;
		}

		/**
		 * Puts OldText back as the file at FilePath and as its copy in the Verse IDE, after a failed edit which can have changed both, such as a
		 * revert of the file by source control, or a save which changed the copy in the Verse IDE and failed on disk
		 */
		static void RestoreVerseFile(const FString& FilePath, const FString& OldText)
		{
			auto IsOnDisk = [&FilePath, &OldText]()
			{
				FString DiskText;
				return FFileHelper::LoadFileToString(DiskText, *FilePath) && DiskText.Equals(OldText, ESearchCase::CaseSensitive);
			};
			const bool bWasOnDisk = IsOnDisk();
			const bool bWasReadOnly = IFileManager::Get().IsReadOnly(*FilePath);
			// The old text goes back also when source control cannot open the file, as the file must not keep the failed edit
			if (!bWasOnDisk)
			{
				CheckOutVerseFiles({ FilePath });
			}
			// The editor compiler refuses to save the copy in the Verse IDE of a read-only file, also of a file whose disk text is OldText already
			FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*FilePath, /*bNewReadOnlyValue=*/ false);
			if (UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get())
			{
				CodeModelSubsystem->GetMutableCodeModel().Source().SaveSourceText(FilePath, OldText);
			}
			if (!IsOnDisk() && !FFileHelper::SaveStringToFile(OldText, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				UE_LOGF(LogVerseCodeActions, Warning, "Could not restore '%ls'.", *FilePath);
			}
			// A file which needed no write keeps its read-only flag, as source control leaves a closed file read-only
			if (bWasOnDisk && bWasReadOnly)
			{
				FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*FilePath, /*bNewReadOnlyValue=*/ true);
			}
			NotifyVerseFileWritten(FilePath);
		}

		/**
		 * Writes Text as the file at FilePath through the Verse IDE when the Verse Code Model is loaded, so a Verse build which reads the copy
		 * held by the Verse IDE also reads the new text
		 */
		static bool WriteVerseFile(const FString& FilePath, const FString& Text)
		{
			if (!CheckOutVerseFiles({ FilePath }))
			{
				return false;
			}
			UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get();
			// With no Verse IDE, such as before the first Verse build, the Verse Code Model writes nothing and no IDE copy can go stale. A compiler
			// of the Verse Code Model other than the one of the editor keeps the text in memory only, so the disk is checked after the save
			FString OldText;
			const bool bHasOldText = FFileHelper::LoadFileToString(OldText, *FilePath);
			if (CodeModelSubsystem)
			{
				CodeModelSubsystem->GetMutableCodeModel().Source().SaveSourceText(FilePath, Text);
			}
			FString DiskText;
			const bool bIsWritten = (FFileHelper::LoadFileToString(DiskText, *FilePath) && DiskText.Equals(Text, ESearchCase::CaseSensitive))
				|| FFileHelper::SaveStringToFile(Text, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			if (!bIsWritten)
			{
				// A failed save can still change the copy in the Verse IDE, so the copy gets the old text back for the next build
				if (bHasOldText)
				{
					RestoreVerseFile(FilePath, OldText);
				}
				UE_LOGF(LogVerseCodeActions, Warning, "Could not write '%ls'.", *FilePath);
			}
			else
			{
				NotifyVerseFileWritten(FilePath);
			}
			return bIsWritten;
		}

		/**
		 * Deletes the file at FilePath in source control and on disk. First empties the copy of the file in the Verse IDE, so a Verse build
		 * which reads that copy finds no code either
		 */
		static bool DeleteVerseFile(const FString& FilePath)
		{
			UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get();
			FString OldText;
			const bool bHasOldText = FFileHelper::LoadFileToString(OldText, *FilePath);
			// A file which is read-only is not checked out, and the code below makes it writable for the save of the empty text
			const bool bWasReadOnly = IFileManager::Get().IsReadOnly(*FilePath);
			if (CodeModelSubsystem && bHasOldText)
			{
				FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*FilePath, /*bNewReadOnlyValue=*/ false);
				CodeModelSubsystem->GetMutableCodeModel().Source().SaveSourceText(FilePath, FString());
			}
			// A file which stays gets its text back, and a file which was not checked out gets its read-only flag back, as source control
			// leaves a closed file read-only
			auto RestoreFile = [&FilePath, &OldText, bHasOldText, bWasReadOnly]()
			{
				if (bHasOldText)
				{
					RestoreVerseFile(FilePath, OldText);
				}
				if (bWasReadOnly)
				{
					FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*FilePath, /*bNewReadOnlyValue=*/ true);
				}
			};
			// Perforce cannot delete an opened file, therefore MarkFileForDelete reverts it first, also when the delete then fails. When
			// MarkFileForDelete fails, the file gets its text back, as a file deleted on disk alone stays in the depot
			if (USourceControlHelpers::IsEnabled() && !USourceControlHelpers::MarkFileForDelete(FilePath, /*bSilent*/ true))
			{
				RestoreFile();
				UE_LOGF(LogVerseCodeActions, Warning, "Source control could not delete '%ls'.", *FilePath);
				return false;
			}
			if (!IFileManager::Get().Delete(*FilePath, /*RequireExists=*/ false, /*EvenReadOnly=*/ true))
			{
				RestoreFile();
				UE_LOGF(LogVerseCodeActions, Warning, "Could not delete '%ls'.", *FilePath);
				return false;
			}
			if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
			{
				AssetRegistry->VerseDeleted(FilePath);
			}
			NotifyVerseFileDeleted(FilePath);
			return true;
		}

		/** Reads the file at FilePath again and finds the declaration at NamePath in it, as an earlier delete of the same edit can change the file */
		static TOptional<FVerseDeclarationBlock> ReloadVerseDeclaration(const FString& FilePath, TConstArrayView<FString> NamePath, EVerseDeclarationKind Kind, FString& OutText)
		{
			TOptional<FVerseDeclarationBlock> Block;
			if (LoadVerseFile(FilePath, OutText))
			{
				Block = FindVerseDeclaration(OutText, NamePath, Kind);
			}
			if (!Block.IsSet())
			{
				UE_LOGF(LogVerseCodeActions, Warning, "Could not find '%ls' in '%ls' again.", *FString::Join(NamePath, TEXT(".")), *FilePath);
			}
			return Block;
		}

		/** Returns the verb of the reasons of the declaration search, which serves each edit */
		static FText GetDeclarationEditVerb()
		{
			return LOCTEXT("EditVerb", "edit");
		}

		/**
		 * Returns the reason why the delete of the item Name cannot change the file at FilePath now, with the Packages and the Plugins of the
		 * edit, else an empty text. The delete runs after its dialog, and the disk can change while the dialog is open, such as a link made in
		 * the place of a folder
		 */
		static FText FindFileDeleteError(const FString& Name, const FString& FilePath, TConstArrayView<FVersePackagePath> Packages, TConstArrayView<FVersePackagePath> Plugins)
		{
			const FDiskEditCheck Check = CheckDiskEdit(FilePath, EDiskEditScope::Path, Packages, Plugins);
			return Check.Block == EDiskEditBlock::None ? FText() : MakeDiskEditError(GetVerseEditVerb(EVerseEditKind::Delete), Name, Check);
		}

		/** Tells the user that the edit of Kind on the item Name failed, as the reason of a failed write is in the log only */
		static void OpenEditFailedDialog(EVerseEditKind EditKind, const FString& Name)
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("EditFailed", "Cannot {0} ``{1}``. The Output Log gives the reason."),
				GetVerseEditVerb(EditKind), FText::FromString(Name)));
		}

		/**
		 * Returns the names from the top level of the file at FilePath to the definition at VersePath, such as {"Inline", "thing"} for
		 * /MyGame/Props/Inline/thing in a file of the folder Props. Unset when no Verse package holds the folder of the file, or when the module
		 * of the folder is not above VersePath
		 */
		static TOptional<TArray<FString>> FindNamePathInFile(const FString& FilePath, FStringView VersePath)
		{
			const FString Folder = FPaths::GetPath(FPaths::ConvertRelativePathToFull(FilePath));
			const FVersePackagePath* Root = FindRootOfDiskPath(Folder, GatherVerseEditSources().Packages, {});
			if (!Root)
			{
				return {};
			}
			FString RootDir = FPaths::ConvertRelativePathToFull(Root->DirPath);
			FPaths::NormalizeDirectoryName(RootDir);
			FString FolderVersePath(TrimVersePathEnd(Root->VersePath));
			if (!IsSameFolder(Folder, RootDir))
			{
				FString RelativeFolder = Folder;
				if (!FPaths::MakePathRelativeTo(RelativeFolder, *(RootDir / TEXT(""))))
				{
					return {};
				}
				FolderVersePath /= RelativeFolder;
			}
			if (!IsAtOrBelowVersePath(VersePath, FolderVersePath) || IsSameVersePath(VersePath, FolderVersePath))
			{
				return {};
			}
			TArray<FString> NamePath;
			FString(VersePath.RightChop(FolderVersePath.Len())).ParseIntoArray(NamePath, TEXT("/"));
			return NamePath;
		}

		/**
		 * Returns true when the file at FilePath holds Text on disk, or when no file is at FilePath and Text holds no definition, as a save
		 * deletes a file left with only its `using` lines
		 */
		static bool IsTextOnDisk(const FString& FilePath, const FString& Text)
		{
			if (FilePath.IsEmpty())
			{
				return false;
			}
			const FString FullPath = FPaths::ConvertRelativePathToFull(FilePath);
			if (!IFileManager::Get().FileExists(*FullPath))
			{
				return HoldsNoVerseDefinition(Text);
			}
			FString DiskText;
			return FFileHelper::LoadFileToString(DiskText, *FullPath) && DiskText.Equals(Text, ESearchCase::CaseSensitive);
		}

		/**
		 * Returns true when the edit of the Verse Code Model at the modified Path is not on disk yet. The Verse Code Model keeps a saved edit
		 * modified until the next Verse build, so a save which would write the text already on disk has nothing to write
		 */
		static bool IsEditUnsaved(const FVerseCodeModel& CodeModel, const UE::Core::FVersePath& Path)
		{
			if (CodeModel.Held().GetVersePathKind(Path) == ::EVersePathKind::Module)
			{
				// A module whose files the Verse Code Model cannot make counts as unsaved
				TMap<FString, FString> TextsByFilePath;
				if (!CodeModel.Source().RegenerateModuleSourceTexts(Path, TextsByFilePath) || TextsByFilePath.IsEmpty())
				{
					return true;
				}
				for (const TPair<FString, FString>& TextByFilePath : TextsByFilePath)
				{
					if (!IsTextOnDisk(TextByFilePath.Key, TextByFilePath.Value))
					{
						return true;
					}
				}
				return false;
			}
			const FString FilePath = CodeModel.Source().GetClassSourceFilePath(Path);
			FString Text;
			if (CodeModel.Source().RegenerateClassSourceText(Path, Text))
			{
				return !IsTextOnDisk(FilePath, Text);
			}
			// A removed class has no text to make. Its save leaves the declaration of the class out of its file, or deletes the file, and the
			// other code of the file can still use the name of the class, or declare it in another inline module
			const TOptional<TArray<FString>> NamePath = FilePath.IsEmpty() ? TOptional<TArray<FString>>() : FindNamePathInFile(FilePath, Path.ToString());
			if (CodeModel.Query().GetVersePathKind(Path) != ::EVersePathKind::Unknown || !NamePath.IsSet())
			{
				return true;
			}
			const FString FullFilePath = FPaths::ConvertRelativePathToFull(FilePath);
			if (!IFileManager::Get().FileExists(*FullFilePath))
			{
				return false;
			}
			// A file which does not read can still hold the class
			FString DiskText;
			return !FFileHelper::LoadFileToString(DiskText, *FullFilePath) || SearchVerseDeclaration(DiskText, *NamePath, EVerseDeclarationKind::Definition).bIsDeclared;
		}

		/**
		 * Returns true when the file at FilePath holds on disk the text which the Verse Code Model holds for it: the text of the last Verse build
		 * of a definition of VersePaths, the text of a save of a class of VersePaths, or the saved text of the Verse text editor for a file
		 * adopted from it. A save of the Verse Code Model writes the file from that text, so it loses no change of the disk then. Returns false
		 * when the file does not read, as the save would write it again, and for an adopted file with no open editor
		 */
		static bool IsFileAsCodeModelHolds(const FVerseCodeModel& CodeModel, const FString& FilePath, TConstArrayView<UE::Core::FVersePath> VersePaths)
		{
			const FString FullFilePath = FPaths::ConvertRelativePathToFull(FilePath);
			FString DiskText;
			if (!FFileHelper::LoadFileToString(DiskText, *FullFilePath))
			{
				return false;
			}
			// The Verse text editor compares the texts with no difference of line breaks, as a save and the disk can differ only in them
			const FString NormalizedDiskText = FVerseSourceDocument::NormalizeText(DiskText);
			auto IsDiskText = [&NormalizedDiskText](const FString& Text) { return NormalizedDiskText.Equals(FVerseSourceDocument::NormalizeText(Text), ESearchCase::CaseSensitive); };
			// The save of a class of a file adopted from the Verse text editor writes over the text of the editor, which its save put on disk
			if (CodeModel.Source().IsFileAdopted(FullFilePath))
			{
				const UVerseSourceDocumentSubsystem* Documents = UVerseSourceDocumentSubsystem::Get();
				const TSharedPtr<FVerseSourceDocument> Document = Documents ? Documents->FindDocument(FullFilePath) : nullptr;
				return Document.IsValid() && IsDiskText(Document->GetSavedText());
			}
			return Algo::AnyOf(VersePaths, [&CodeModel, &IsDiskText](const UE::Core::FVersePath& VersePath)
			{
				FString SavedText;
				return IsDiskText(CodeModel.Source().GetSourceText(VersePath)) || (CodeModel.Source().RegenerateClassSourceText(VersePath, SavedText) && IsDiskText(SavedText));
			});
		}

		/**
		 * Returns the full paths of the files which the last Verse build read for the classes of ClassPaths, and for the data members and the
		 * functions of the modules of ModulePaths. The save of a removed module writes such files. The Verse Code Model gives no file for a
		 * declaration of a module with no member, such as `Inline := module{}`, a known limitation
		 */
		static TArray<FString> FindMemberFiles(const FVerseCodeModel& CodeModel, TConstArrayView<UE::Core::FVersePath> ClassPaths, TConstArrayView<UE::Core::FVersePath> ModulePaths)
		{
			TArray<FString> FilePaths;
			auto AddFilePath = [&FilePaths](const FString& FilePath)
			{
				if (!FilePath.IsEmpty())
				{
					FilePaths.AddUnique(FPaths::ConvertRelativePathToFull(FilePath));
				}
			};
			for (const UE::Core::FVersePath& ClassPath : ClassPaths)
			{
				AddFilePath(CodeModel.Source().GetClassSourceFilePath(ClassPath));
			}
			for (const UE::Core::FVersePath& ModulePath : ModulePaths)
			{
				const TSharedPtr<FVerseCodeModelVerseModule> Module = CodeModel.FindModule(ModulePath).Pin();
				if (!Module.IsValid())
				{
					continue;
				}
				for (const TSharedRef<const FVerseCodeModelField>& Field : Module->GetFields())
				{
					AddFilePath(CodeModel.Source().GetSourceFilePath(Field->GetVersePath()));
				}
				for (const TSharedRef<const FVerseCodeModelFunction>& Function : Module->GetFunctions())
				{
					AddFilePath(CodeModel.Source().GetSourceFilePath(Function->GetVersePath(), Function->GetSignature()));
				}
			}
			return FilePaths;
		}

		/** Returns true when an open Verse text editor of the file at FilePath holds text which is not saved */
		static bool HasUnsavedDocumentText(const FString& FilePath)
		{
			const UVerseSourceDocumentSubsystem* Documents = UVerseSourceDocumentSubsystem::Get();
			const TSharedPtr<FVerseSourceDocument> Document = Documents ? Documents->FindDocument(FPaths::ConvertRelativePathToFull(FilePath)) : nullptr;
			return Document.IsValid() && Document->HasUnsavedText();
		}

		/**
		 * Returns true when UnsavedPaths, the unsaved edits of the Verse Code Model, hold an edit of a definition of the file at FilePath, other
		 * than of the item at IgnoredVersePath or below it, such as an edit in the Verse Class Editor, or when an open Verse text editor holds
		 * unsaved text of the file. The next Verse build drops such an edit of the Verse Code Model, and a write of the file puts the unsaved text of the
		 * text editor over the new file
		 */
		static bool HasUnsavedEdit(const FString& FilePath, TConstArrayView<UE::Core::FVersePath> UnsavedPaths, FStringView IgnoredVersePath = FStringView())
		{
			if (HasUnsavedDocumentText(FilePath))
			{
				return true;
			}
			const UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get();
			if (!CodeModelSubsystem)
			{
				return false;
			}
			const FVerseCodeModel& CodeModel = CodeModelSubsystem->GetCodeModel();
			auto IsFile = [&FilePath](const FString& ModifiedFilePath)
			{
				return !ModifiedFilePath.IsEmpty() && FPaths::IsSamePath(FPaths::ConvertRelativePathToFull(ModifiedFilePath), FilePath);
			};
			for (const UE::Core::FVersePath& Path : UnsavedPaths)
			{
				if (!IgnoredVersePath.IsEmpty() && IsAtOrBelowVersePath(Path.ToString(), IgnoredVersePath))
				{
					continue;
				}
				// A module which a build has seen has no file of its own. Each of its modified data members and functions has its file, as in
				// UE::VerseCodeModel::SaveThroughSourceControl
				const TSharedPtr<FVerseCodeModelVerseModule> Module = CodeModel.Query().GetVersePathKind(Path) == ::EVersePathKind::Module
					? CodeModel.FindModule(Path).Pin() : TSharedPtr<FVerseCodeModelVerseModule>();
				if (!Module.IsValid() || Module->IsDeclarationAdded())
				{
					if (IsFile(CodeModel.Source().GetSourceFilePath(Path)))
					{
						return true;
					}
					continue;
				}
				for (const TSharedRef<const FVerseCodeModelField>& Field : Module->GetFields())
				{
					if (Field->IsModified() && IsFile(CodeModel.Source().GetSourceFilePath(Field->GetVersePath())))
					{
						return true;
					}
				}
				for (const TSharedRef<const FVerseCodeModelFunction>& Function : Module->GetFunctions())
				{
					if (Function->IsModified() && IsFile(CodeModel.Source().GetSourceFilePath(Function->GetVersePath(), Function->GetSignature())))
					{
						return true;
					}
				}
			}
			return false;
		}

		/** Returns the reason why the edit of Kind on the item Name cannot run, as EditedName, a definition or a file, has unsaved changes */
		static FText MakeUnsavedEditError(EVerseEditKind EditKind, const FString& Name, const FString& EditedName)
		{
			return FText::Format(LOCTEXT("UnsavedEdit", "Cannot {0} ``{1}``: ``{2}`` has unsaved changes. Save them first."),
				GetVerseEditVerb(EditKind), FText::FromString(Name), FText::FromString(EditedName));
		}

		/**
		 * Returns why the delete of Item through the Verse Code Model cannot run, when the save of the delete would also write another unsaved
		 * edit of UnsavedPaths, such as an edit of another class of a file of FilePaths, the files of Item, in the Verse Class Editor. Unset
		 * otherwise
		 */
		static TOptional<FText> FindSavedWithError(const FVerseEditItem& Item, TConstArrayView<FString> FilePaths, TConstArrayView<UE::Core::FVersePath> UnsavedPaths)
		{
			const UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get();
			UE::Core::FVersePath Path;
			if (!CodeModelSubsystem || !UE::Core::FVersePath::TryMake(Path, Item.VersePath))
			{
				return {};
			}
			// FVerseCodeModel::Save writes each file whole, with each other modified edit of it, and GatherSavedWith lists those edits
			TArray<UE::Core::FVersePath> SavedPaths;
			CodeModelSubsystem->GetCodeModel().Query().GatherSavedWith(Path, SavedPaths);
			const UE::Core::FVersePath* OtherPath = SavedPaths.FindByPredicate([&Item, &UnsavedPaths](const UE::Core::FVersePath& SavedPath)
			{
				return !IsAtOrBelowVersePath(SavedPath.ToString(), Item.VersePath) && UnsavedPaths.Contains(SavedPath);
			});
			// GatherSavedWith finds the other edits of the file only for a class which the Verse Code Model holds already
			const FString* EditedFilePath = FilePaths.FindByPredicate([&Item, &UnsavedPaths](const FString& FilePath) { return !FilePath.IsEmpty() && HasUnsavedEdit(FilePath, UnsavedPaths, Item.VersePath); });
			if (!OtherPath && !EditedFilePath)
			{
				return {};
			}
			return MakeUnsavedEditError(EVerseEditKind::Delete, Item.Name, OtherPath ? OtherPath->ToString() : FPaths::GetCleanFilename(*EditedFilePath));
		}

		/** Returns why a text edit of the file at FilePath cannot run, when HasUnsavedEdit is true for it. Unset otherwise */
		static TOptional<FText> FindUnsavedEditError(EVerseEditKind EditKind, const FString& Name, const FString& FilePath, TConstArrayView<UE::Core::FVersePath> UnsavedPaths)
		{
			if (!HasUnsavedEdit(FilePath, UnsavedPaths))
			{
				return {};
			}
			return MakeUnsavedEditError(EditKind, Name, FPaths::GetCleanFilename(FilePath));
		}
	} // namespace Private

	TArray<UE::Core::FVersePath> FindUnsavedVersePaths()
	{
		TArray<UE::Core::FVersePath> Paths;
		const UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get();
		if (!CodeModelSubsystem)
		{
			return Paths;
		}
		const FVerseCodeModel& CodeModel = CodeModelSubsystem->GetCodeModel();
		CodeModel.Held().GatherModifiedVersePaths(Paths);
		Paths.RemoveAll([&CodeModel](const UE::Core::FVersePath& Path) { return !Private::IsEditUnsaved(CodeModel, Path); });
		return Paths;
	}

	FVerseDeclarationSearch SearchVerseDeclaration(FStringView Text, TConstArrayView<FString> NamePath, EVerseDeclarationKind Kind)
	{
		using namespace Private;

		const TArray<FTextLine> Lines = SplitTextLines(Text);
		const FCommentLines Comments = FindCommentLines(Text, Lines);
		const TBitArray<>& CommentLines = Comments.NoCode;
		auto LineText = [&Text, &Lines](int32 Index)
		{
			return Text.Mid(Lines[Index].Start, Lines[Index].End - Lines[Index].Start);
		};
		// The lines of the body of the current scope: the whole file, then the body of each module of NamePath
		int32 FirstLine = 0;
		int32 EndLine = Lines.Num();
		FVerseDeclarationBlock Block;
		for (int32 NameIndex = 0; NameIndex < NamePath.Num(); ++NameIndex)
		{
			const FString& Name = NamePath[NameIndex];
			int32 BodyIndent = INDEX_NONE;
			int32 FoundLine = INDEX_NONE;
			FDeclarationBody FoundBody;
			int32 BraceDepth = 0;
			for (int32 Index = FirstLine; Index < EndLine; ++Index)
			{
				if (CommentLines[Index])
				{
					continue;
				}
				const FStringView Line = LineText(Index);
				// The definitions of a scope share the indentation of the first definition. A deeper line belongs to the body of a definition
				const int32 Indent = CountIndent(Line);
				if (BodyIndent == INDEX_NONE)
				{
					BodyIndent = Indent;
				}
				const FStringView Code = FStringView(Comments.Code).Mid(Lines[Index].Start, Lines[Index].End - Lines[Index].Start);
				// A line inside a body in braces belongs to that body also at the indentation of the scope, as in `Other := module{` then `Guns := module{}`
				const bool bIsInBraces = BraceDepth > 0;
				BraceDepth += CountBraceDepthChange(Code);
				// Each name above the item is an inline module around it
				const EVerseDeclarationKind NameKind = NameIndex == NamePath.Num() - 1 ? Kind : EVerseDeclarationKind::Module;
				TOptional<FDeclarationBody> Body = Indent == BodyIndent && !bIsInBraces ? FindDeclarationBody(Code, Name, NameKind) : TOptional<FDeclarationBody>();
				if (!Body.IsSet())
				{
					continue;
				}
				// A block covers whole lines, so a declaration after a comment on its line, such as `note #> stone := class{}`, would take a part
				// of the comment
				if (CountIndent(Code) != Indent)
				{
					return { .bIsDeclared = true };
				}
				if (FoundLine != INDEX_NONE)
				{
					return { .bIsDeclared = true };
				}
				FoundLine = Index;
				FoundBody = Body.GetValue();
			}
			if (FoundLine == INDEX_NONE)
			{
				return {};
			}
			int32 OpenBrace = INDEX_NONE;
			if (FoundBody.Form == EDeclarationBodyForm::Unknown)
			{
				// A scope of an unknown form declares the item when its code below holds the name, as for a scope in braces
				const int32 ScopeEnd = EndLine < Lines.Num() ? Lines[EndLine].Start : Text.Len();
				const bool bHoldsItem = NameIndex == NamePath.Num() - 1
					|| ContainsVerseName(FStringView(Comments.Code).Mid(Lines[FoundLine].Start, ScopeEnd - Lines[FoundLine].Start), NamePath.Last());
				return { .bIsDeclared = bHoldsItem };
			}
			if (FoundBody.Form == EDeclarationBodyForm::Braces)
			{
				OpenBrace = Lines[FoundLine].Start + FoundBody.OpenBrace;
			}
			else if (FoundBody.Form == EDeclarationBodyForm::BracesOnNextLine)
			{
				int32 BraceLine = FoundLine + 1;
				while (BraceLine < EndLine && CommentLines[BraceLine])
				{
					++BraceLine;
				}
				const FStringView BraceCode = BraceLine < EndLine ? FStringView(Comments.Code).Mid(Lines[BraceLine].Start, Lines[BraceLine].End - Lines[BraceLine].Start) : FStringView();
				if (!BraceCode.TrimStart().StartsWith(TEXT('{')))
				{
					return { .bIsDeclared = true };
				}
				OpenBrace = Lines[BraceLine].Start + CountIndent(BraceCode);
			}
			int32 LastBodyLine = FoundLine;
			if (OpenBrace != INDEX_NONE)
			{
				const int32 CloseBrace = FindClosingBrace(Comments.Code, OpenBrace);
				// The search of a name below a scope reads the indented lines of the scope, so it cannot cut an item from a scope in braces. The
				// scope declares the item only when its code holds the name, as an empty scope such as `Shooter := module{}` does not
				if (NameIndex < NamePath.Num() - 1)
				{
					const int32 InsideEnd = CloseBrace == INDEX_NONE ? Text.Len() : CloseBrace;
					return { .bIsDeclared = ContainsVerseName(FStringView(Comments.Code).Mid(OpenBrace + 1, InsideEnd - OpenBrace - 1), NamePath.Last()) };
				}
				if (CloseBrace == INDEX_NONE)
				{
					return { .bIsDeclared = true };
				}
				while (Lines[LastBodyLine].End <= CloseBrace)
				{
					++LastBodyLine;
				}
				// A block covers whole lines, so a block with code after its closing brace, such as `rock := class{} stone := class{}`, would take that code
				if (!FStringView(Comments.Code).Mid(CloseBrace + 1, Lines[LastBodyLine].End - CloseBrace - 1).TrimStartAndEnd().IsEmpty())
				{
					return { .bIsDeclared = true };
				}
			}
			else
			{
				for (int32 BodyEnd = FoundLine + 1; BodyEnd < EndLine; ++BodyEnd)
				{
					if (CommentLines[BodyEnd])
					{
						continue;
					}
					if (CountIndent(LineText(BodyEnd)) <= BodyIndent)
					{
						break;
					}
					LastBodyLine = BodyEnd;
				}
			}
			// A comment which the last line of the body opens can end on a later line, such as a block comment or an indented comment, and
			// its lines go with the block
			const int32 LastCodeLine = LastBodyLine;
			while (LastBodyLine + 1 < EndLine && Comments.EndsInComment[LastBodyLine])
			{
				++LastBodyLine;
			}
			// The code after the end of the comment, such as `#> stone := class{}`, is not part of the block
			if (LastBodyLine != LastCodeLine && !CommentLines[LastBodyLine])
			{
				return { .bIsDeclared = true };
			}
			// The attributes of the declaration, such as @editable, sit on the lines above it, and the comments between them and the declaration
			// go with them. A line with an attribute and a declaration, such as `@editable stone := class{}`, holds no attribute of this declaration
			auto IsAttributeLine = [&Comments, &Lines, &LineText, BodyIndent](int32 Index)
			{
				FStringView Code = FStringView(Comments.Code).Mid(Lines[Index].Start, Lines[Index].End - Lines[Index].Start).TrimStart();
				return Code.StartsWith(TEXT('@')) && ChopAttributes(Code) && Code.TrimEnd().IsEmpty() && CountIndent(LineText(Index)) == BodyIndent;
			};
			int32 StartLine = FoundLine;
			for (int32 AboveLine = FoundLine - 1; AboveLine >= FirstLine && (CommentLines[AboveLine] || IsAttributeLine(AboveLine)); --AboveLine)
			{
				if (!CommentLines[AboveLine])
				{
					StartLine = AboveLine;
				}
			}
			Block.Start = Lines[StartLine].Start;
			Block.End = Lines[LastBodyLine].Next;
			Block.Indent = BodyIndent;
			FirstLine = FoundLine + 1;
			EndLine = LastBodyLine + 1;
		}
		if (NamePath.IsEmpty())
		{
			return {};
		}
		return { .Block = Block, .bIsDeclared = true };
	}

	TOptional<FVerseDeclarationBlock> FindVerseDeclaration(FStringView Text, TConstArrayView<FString> NamePath, EVerseDeclarationKind Kind)
	{
		return SearchVerseDeclaration(Text, NamePath, Kind).Block;
	}

	FString RemoveVerseBlock(FStringView Text, const FVerseDeclarationBlock& Block)
	{
		using namespace Private;

		int32 End = Block.End;
		for (const FTextLine& Line : SplitTextLines(Text.RightChop(Block.End)))
		{
			if (!Text.Mid(Block.End + Line.Start, Line.End - Line.Start).TrimStartAndEnd().IsEmpty())
			{
				break;
			}
			End = Block.End + Line.Next;
		}
		FString Result = FString(Text.Left(Block.Start)) + Text.RightChop(End);
		// A scope with no definition left keeps an empty body in braces, such as Inline := module{}, as a colon needs an indented body
		const TArray<FTextLine> Lines = SplitTextLines(Result);
		const FCommentLines Comments = FindCommentLines(Result, Lines);
		const TBitArray<>& CommentLines = Comments.NoCode;
		const int32 NextLine = Lines.IndexOfByPredicate([&Block](const FTextLine& Line) { return Line.Start >= Block.Start; });
		int32 ScopeLine = (NextLine == INDEX_NONE ? Lines.Num() : NextLine) - 1;
		while (ScopeLine >= 0 && CommentLines[ScopeLine])
		{
			--ScopeLine;
		}
		int32 BodyLine = NextLine == INDEX_NONE ? Lines.Num() : NextLine;
		while (BodyLine < Lines.Num() && CommentLines[BodyLine])
		{
			++BodyLine;
		}
		auto LineIndent = [&Result, &Lines](int32 Index)
		{
			return CountIndent(FStringView(Result).Mid(Lines[Index].Start, Lines[Index].End - Lines[Index].Start));
		};
		if (ScopeLine >= 0 && LineIndent(ScopeLine) < Block.Indent && (BodyLine >= Lines.Num() || LineIndent(BodyLine) < Block.Indent))
		{
			// A comment after the colon, such as Inline := module: # Props or Inline := module: <# Props #>, is not part of the scope
			const FStringView ScopeText = FStringView(Comments.Code).Mid(Lines[ScopeLine].Start, Lines[ScopeLine].End - Lines[ScopeLine].Start).TrimEnd();
			if (ScopeText.EndsWith(TEXT(':')))
			{
				Result = Result.Left(Lines[ScopeLine].Start + ScopeText.Len() - 1) + TEXT("{}") + Result.RightChop(Lines[ScopeLine].Start + ScopeText.Len());
			}
		}
		return Result;
	}

	bool HoldsNoVerseDefinition(FStringView Text)
	{
		using namespace Private;

		const TArray<FTextLine> Lines = SplitTextLines(Text);
		const TBitArray<> CommentLines = FindCommentLines(Text, Lines).NoCode;
		for (int32 Index = 0; Index < Lines.Num(); ++Index)
		{
			if (!CommentLines[Index] && !IsUsingLine(Text.Mid(Lines[Index].Start, Lines[Index].End - Lines[Index].Start)))
			{
				return false;
			}
		}
		return true;
	}

	FVerseCodeActions::FVerseCodeActions(const FVerseEditSources& InSources)
		: Sources(InSources)
	{
	}

	TOptional<TArray<FVerseCodeActions::FDeclarationSource>> FVerseCodeActions::FindDeclarationSources(const FVerseEditItem& Item, FText& OutReason) const
	{
		struct FFoundSources
		{
			TOptional<TArray<FDeclarationSource>> Declarations;
			FText Reason;
		};
		static uint64 FoundFrame = MAX_uint64;
		static TMap<FString, FFoundSources> FoundSources;
		if (FoundFrame != GFrameCounter)
		{
			FoundFrame = GFrameCounter;
			FoundSources.Reset();
		}
		// The declarations depend on the packages and the plugins of Sources too, so they are part of the key
		uint32 SourcesHash = 0;
		for (const TArray<FVersePackagePath>* Roots : { &Sources.Packages, &Sources.Plugins })
		{
			for (const FVersePackagePath& Root : *Roots)
			{
				SourcesHash = HashCombineFast(SourcesHash, HashCombineFast(HashCombineFast(GetTypeHash(Root.VersePath), GetTypeHash(Root.DirPath)), GetTypeHash(Root.bIsReadOnly)));
			}
		}
		// A class and a module of one Verse path, as after a failed build, look for declarations of other kinds
		const FString Key = FString::Printf(TEXT("%08x%d%s"), SourcesHash, Item.Kind == EVerseEditItemKind::VerseDefinition ? 1 : 0, *Item.VersePath);
		if (const FFoundSources* Found = FoundSources.Find(Key))
		{
			OutReason = Found->Reason;
			return Found->Declarations;
		}
		FFoundSources& Found = FoundSources.Add(Key);
		Found.Declarations = FindDeclarationSourcesInFiles(Item, Found.Reason);
		OutReason = Found.Reason;
		return Found.Declarations;
	}

	TOptional<TArray<FVerseCodeActions::FDeclarationSource>> FVerseCodeActions::FindDeclarationSourcesInFiles(const FVerseEditItem& Item, FText& OutReason) const
	{
		using namespace Private;

		// A menu checks the edits of each selected item in one frame, so the texts of a folder are read once in the frame
		static uint64 ReadFrame = MAX_uint64;
		static TMap<FString, FString> ReadTexts;
		if (ReadFrame != GFrameCounter)
		{
			ReadFrame = GFrameCounter;
			ReadTexts.Reset();
		}
		// A declaration sits in a file of a folder module above the item, inside the inline modules between them, such as
		// `Guns := module:` in a file of the folder Shooter, or `Guns := module:` inside `Shooter := module:` in a file of its parent folder
		TArray<FDeclarationSource> Declarations;
		TArray<FString> NamePath;
		// A stale item, such as a class turned into a module of the same name after a failed build, finds no declaration of its kind
		const EVerseDeclarationKind Kind = Item.Kind == EVerseEditItemKind::VerseDefinition ? EVerseDeclarationKind::Definition : EVerseDeclarationKind::Module;
		FString ScopeVersePath = Item.VersePath;
		bool bHasFolder = false;
		int32 Slash = INDEX_NONE;
		while (ScopeVersePath.FindLastChar(TEXT('/'), Slash) && Slash > 0)
		{
			NamePath.Insert(ScopeVersePath.RightChop(Slash + 1), 0);
			ScopeVersePath.LeftInline(Slash);
			// A module can have a folder in several plugins, and a declaration can be in any of them. The project cannot edit the files of a
			// read-only package, which can share the Verse path of an editable one or sit inside its folder. Its declarations are read too, as
			// the Verse Code Model removes each part of a module
			TArray<FVerseModuleFolder> Folders;
			TArray<FVerseModuleFolder> ReadOnlyFolders;
			for (FVerseModuleFolder& Folder : FindModuleFolders(ScopeVersePath, Sources.Packages, &DirectoryExistsInCase))
			{
				const FDiskEditCheck Check = Folder.Root->bIsReadOnly ? FDiskEditCheck{ .Block = EDiskEditBlock::ReadOnly, .Root = Folder.Root } : CheckDiskEdit(Folder.Folder, EDiskEditScope::Path, Sources.Packages, Sources.Plugins);
				if (Check.Block == EDiskEditBlock::None)
				{
					Folders.Add(MoveTemp(Folder));
				}
				else if (Check.Block == EDiskEditBlock::ReadOnly)
				{
					ReadOnlyFolders.Add({ .Folder = MoveTemp(Folder.Folder), .Root = Check.Root });
				}
				else
				{
					OutReason = MakeDiskEditError(GetDeclarationEditVerb(), Item.Name, Check);
					return {};
				}
			}
			bHasFolder |= !Folders.IsEmpty();
			for (const FVerseModuleFolder& Folder : ReadOnlyFolders)
			{
				TArray<FString> FileNames;
				IFileManager::Get().FindFiles(FileNames, *(Folder.Folder / TEXT("*.verse")), /*Files=*/ true, /*Directories=*/ false);
				for (const FString& FileName : FileNames)
				{
					const FString FilePath = Folder.Folder / FileName;
					FString* Text = ReadTexts.Find(FilePath);
					FString ReadText;
					if (!Text && LoadVerseFile(FilePath, ReadText))
					{
						Text = &ReadTexts.Add(FilePath, MoveTemp(ReadText));
					}
					if (Text && ContainsVerseName(*Text, NamePath.Last()) && SearchVerseDeclaration(*Text, NamePath, Kind).bIsDeclared)
					{
						Declarations.Add({ .FilePath = FilePath, .NamePath = NamePath, .Kind = Kind, .ReadOnlyRootName = Folder.Root ? Folder.Root->Name : FString() });
					}
				}
			}
			// A legacy .vmodule file can give a folder another module, so the folder found from the Verse path can be the wrong one
			if (const FVerseModuleFolder* LegacyFolder = Folders.FindByPredicate([](const FVerseModuleFolder& Folder) { return HoldsLegacyModuleFiles(Folder.Root->DirPath); }))
			{
				OutReason = FText::Format(LOCTEXT("SourceLegacyModuleFiles", "Cannot edit ``{0}``: the Verse package ``{1}`` has legacy .vmodule files, which can rename its modules."),
					FText::FromString(Item.Name), FText::FromString(LegacyFolder->Root->Name));
				return {};
			}
			for (const FVerseModuleFolder& Folder : Folders)
			{
				TArray<FString> FileNames;
				IFileManager::Get().FindFiles(FileNames, *(Folder.Folder / TEXT("*.verse")), /*Files=*/ true, /*Directories=*/ false);
				FileNames.Sort();
				for (const FString& FileName : FileNames)
				{
					const FString FilePath = Folder.Folder / FileName;
					FString* Text = ReadTexts.Find(FilePath);
					if (!Text)
					{
						FString ReadText;
						// A file which cannot be read can hold a declaration, which would stay after the delete of the item
						if (!LoadVerseFile(FilePath, ReadText))
						{
							OutReason = FText::Format(LOCTEXT("SourceNotRead", "Cannot edit ``{0}``: the file ``{1}`` cannot be read. The Output Log gives the reason."),
								FText::FromString(Item.Name), FText::FromString(FPaths::GetCleanFilename(FilePath)));
							return {};
						}
						Text = &ReadTexts.Add(FilePath, MoveTemp(ReadText));
					}
					// The name is in each form of the declaration, so a file without it needs no parse
					const FVerseDeclarationSearch Search = ContainsVerseName(*Text, NamePath.Last()) ? SearchVerseDeclaration(*Text, NamePath, Kind) : FVerseDeclarationSearch();
					// A declaration which the text edit cannot cut would stay after the delete of the item
					if (Search.bIsDeclared && !Search.Block.IsSet())
					{
						OutReason = FText::Format(LOCTEXT("DeclarationNotEditable", "Cannot edit ``{0}``: the Verse Browser cannot edit its declaration in ``{1}``, such as two declarations in one file."),
							FText::FromString(Item.Name), FText::FromString(FileName));
						return {};
					}
					if (!Search.Block.IsSet())
					{
						continue;
					}
					// The edit writes the file, which can be a link to a file of another package
					if (const FDiskEditCheck FileCheck = CheckDiskEdit(FilePath, EDiskEditScope::Path, Sources.Packages, Sources.Plugins); FileCheck.Block != EDiskEditBlock::None)
					{
						OutReason = MakeDiskEditError(GetDeclarationEditVerb(), Item.Name, FileCheck);
						return {};
					}
					Declarations.Add({ .FilePath = FilePath, .NamePath = NamePath, .Kind = Kind });
				}
			}
		}
		if (!bHasFolder)
		{
			OutReason = FText::Format(LOCTEXT("NoModuleFolder", "Cannot find the folder on disk of the module of ``{0}``."), FText::FromString(Item.Name));
		}
		return Declarations;
	}

	TArray<FVerseCodeActions::FDeclarationSource> FVerseCodeActions::FindEditableDeclarations(TArray<FDeclarationSource> Declarations)
	{
		Declarations.RemoveAll([](const FDeclarationSource& Declaration) { return !Declaration.ReadOnlyRootName.IsEmpty(); });
		return Declarations;
	}

	TOptional<TArray<FVerseCodeActions::FDeclarationSource>> FVerseCodeActions::FindItemDeclarations(const FVerseEditItem& Item, FText& OutReason) const
	{
		TOptional<TArray<FDeclarationSource>> Declarations = FindDeclarationSources(Item, OutReason);
		if (!Declarations.IsSet())
		{
			return {};
		}
		if (FindEditableDeclarations(*Declarations).IsEmpty())
		{
			if (!Declarations->IsEmpty())
			{
				OutReason = FText::Format(LOCTEXT("ReadOnlyDeclaration", "Cannot edit ``{0}``: it belongs to ``{1}``, which the project uses but cannot edit."),
					FText::FromString(Item.Name), FText::FromString((*Declarations)[0].ReadOnlyRootName));
			}
			// A reason already given says that no module above the item has an editable folder
			else if (OutReason.IsEmpty())
			{
				OutReason = FText::Format(LOCTEXT("NoDeclaration", "Cannot find the declaration ``{0} := ...`` of ``{0}`` in the .verse files of its folder."), FText::FromString(Item.Name));
			}
			return {};
		}
		// The compiler joins the declarations of one module, and refuses two declarations of one definition
		if (Item.Kind != EVerseEditItemKind::InlineModule && Declarations->Num() > 1)
		{
			OutReason = FText::Format(LOCTEXT("SeveralDeclarations", "Cannot edit ``{0}``: two .verse files declare it."), FText::FromString(Item.Name));
			return {};
		}
		return Declarations;
	}

	TFunction<FString()> FVerseCodeActions::MakeDeclarationsTextDelete(const FVerseEditItem& Item, TArray<FDeclarationSource> Declarations, FText& OutReason) const
	{
		using namespace Private;

		for (const FDeclarationSource& Declaration : Declarations)
		{
			if (TOptional<FText> UnsavedError = FindUnsavedEditError(EVerseEditKind::Delete, Item.Name, Declaration.FilePath, Sources.UnsavedVersePaths))
			{
				OutReason = MoveTemp(*UnsavedError);
				return {};
			}
		}
		return [Declarations = MoveTemp(Declarations), VersePath = Item.VersePath, Name = Item.Name, Packages = Sources.Packages, Plugins = Sources.Plugins]() -> FString
		{
			bool bHasDeleted = false;
			bool bHasFailed = false;
			for (const FDeclarationSource& Declaration : Declarations)
			{
				if (const FText DiskError = FindFileDeleteError(Name, Declaration.FilePath, Packages, Plugins); !DiskError.IsEmpty())
				{
					UE_LOGF(LogVerseCodeActions, Warning, "%ls", *DiskError.ToString());
					bHasFailed = true;
					continue;
				}
				FString Text;
				const TOptional<FVerseDeclarationBlock> Block = ReloadVerseDeclaration(Declaration.FilePath, Declaration.NamePath, Declaration.Kind, Text);
				const FString TextWithoutBlock = Block.IsSet() ? RemoveVerseBlock(Text, Block.GetValue()) : FString();
				// A file left with only its `using` lines goes, as the delete through the Verse Code Model does
				const bool bIsDeleted = Block.IsSet()
					&& (HoldsNoVerseDefinition(TextWithoutBlock) ? DeleteVerseFile(Declaration.FilePath) : WriteVerseFile(Declaration.FilePath, TextWithoutBlock));
				bHasDeleted |= bIsDeleted;
				bHasFailed |= !bIsDeleted;
			}
			if (bHasFailed)
			{
				OpenEditFailedDialog(EVerseEditKind::Delete, Name);
			}
			// A module with one declaration deleted out of two still changes the Verse program, so the edit builds Verse
			return bHasDeleted ? VersePath : FString();
		};
	}

	TFunction<FString()> FVerseCodeActions::MakeTextDelete(const FVerseEditItem& Item, FText& OutReason) const
	{
		TOptional<TArray<FDeclarationSource>> Declarations = FindItemDeclarations(Item, OutReason);
		if (!Declarations.IsSet())
		{
			return {};
		}
		// A declaration in a read-only package stays, and the Verse build after the delete tells that the item still exists
		return MakeDeclarationsTextDelete(Item, FindEditableDeclarations(MoveTemp(*Declarations)), OutReason);
	}

	TFunction<FString()> FVerseCodeActions::MakeModuleDeclarationsDelete(const FVerseEditItem& Item, FText& OutReason) const
	{
		TOptional<TArray<FDeclarationSource>> Declarations = FindDeclarationSources(Item, OutReason);
		if (!Declarations.IsSet())
		{
			return {};
		}
		// A declaration in a read-only package stays, as each read-only folder of the module does
		TArray<FDeclarationSource> EditableDeclarations = FindEditableDeclarations(MoveTemp(*Declarations));
		if (EditableDeclarations.IsEmpty())
		{
			// A module with no editable folder above it, such as a module of a content plugin below a read-only package, has no declaration to delete
			OutReason = FText();
			return {};
		}
		// The Verse Code Model refuses to remove a module with a folder, so the declarations go by a text edit in each state of the model.
		// While a build runs, a change of the text would not reach the build
		if (Sources.CodeModelState == EVerseCodeModelState::Building)
		{
			OutReason = FText::Format(LOCTEXT("ModuleDeclarationsBuildRuns", "Cannot delete ``{0}`` while the Verse build runs."), FText::FromString(Item.Name));
			return {};
		}
		return MakeDeclarationsTextDelete(Item, MoveTemp(EditableDeclarations), OutReason);
	}

	TFunction<FString()> FVerseCodeActions::MakeDelete(const FVerseEditItem& Item, FText& OutReason) const
	{
		using namespace Private;

		// While a build runs, a change of the text would not reach the build, and the build which follows the delete cannot start. The
		// Verse Code Model refuses each change after a failed build, and does nothing before its subsystem starts, so the delete edits the text
		// of the file then
		if (Sources.CodeModelState == EVerseCodeModelState::Building)
		{
			OutReason = FText::Format(LOCTEXT("VerseBuildRuns", "Cannot delete ``{0}`` while the Verse build runs."), FText::FromString(Item.Name));
			return {};
		}
		if (Sources.CodeModelState != EVerseCodeModelState::Available)
		{
			return MakeTextDelete(Item, OutReason);
		}
		const bool bIsModule = Item.Kind == EVerseEditItemKind::InlineModule;
		// The Verse Code Model gives no file for a module which a Verse build has seen, so the files of an inline module come from its text
		TArray<FString> ModuleFilePaths;
		// The text edit of the module, for a file which the Verse Code Model cannot tell unchanged since the last Verse build
		TFunction<FString()> ModuleTextDelete;
		if (bIsModule)
		{
			TOptional<TArray<FDeclarationSource>> Declarations = FindItemDeclarations(Item, OutReason);
			if (!Declarations.IsSet())
			{
				return {};
			}
			for (const FDeclarationSource& Declaration : *Declarations)
			{
				// RemoveModuleCascading removes each part of the module, also the part in a read-only package
				if (!Declaration.ReadOnlyRootName.IsEmpty())
				{
					OutReason = FText::Format(LOCTEXT("ReadOnlyModulePart", "Cannot delete ``{0}``: a part of it belongs to ``{1}``, which the project uses but cannot edit."),
						FText::FromString(Item.Name), FText::FromString(Declaration.ReadOnlyRootName));
					return {};
				}
				ModuleFilePaths.AddUnique(Declaration.FilePath);
			}
			// The text edit refuses a declaration which it cannot cut, and the Verse Code Model delete then still runs on a file which it holds
			FText TextDeleteReason;
			ModuleTextDelete = MakeDeclarationsTextDelete(Item, *Declarations, TextDeleteReason);
		}
		TArray<FString> FilePaths = ModuleFilePaths;
		const UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get();
		UE::Core::FVersePath Path;
		if (!bIsModule && CodeModelSubsystem && UE::Core::FVersePath::TryMake(Path, Item.VersePath))
		{
			const FString ClassFilePath = CodeModelSubsystem->GetCodeModel().Source().GetClassSourceFilePath(Path);
			if (!ClassFilePath.IsEmpty())
			{
				FilePaths.Add(FPaths::ConvertRelativePathToFull(ClassFilePath));
			}
		}
		// A read-only package can share the Verse path of an editable one, so the file of the class tells which package holds it
		for (const FString& FilePath : FilePaths)
		{
			if (const FDiskEditCheck Check = CheckDiskEdit(FilePath, EDiskEditScope::Path, Sources.Packages, Sources.Plugins); Check.Block != EDiskEditBlock::None)
			{
				OutReason = MakeDiskEditError(GetVerseEditVerb(EVerseEditKind::Delete), Item.Name, Check);
				return {};
			}
		}
		if (TOptional<FText> SavedWithError = FindSavedWithError(Item, FilePaths, Sources.UnsavedVersePaths))
		{
			OutReason = MoveTemp(*SavedWithError);
			return {};
		}
		return [VersePath = Item.VersePath, Name = Item.Name, bIsModule, ModuleFilePaths, ModuleTextDelete = MoveTemp(ModuleTextDelete), Packages = Sources.Packages, Plugins = Sources.Plugins,
			CodeModelSavedTexts = CodeModelSavedTexts]() -> FString
		{
			UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get();
			UE::Core::FVersePath Path;
			if (!CodeModelSubsystem || !UE::Core::FVersePath::TryMake(Path, VersePath))
			{
				return FString();
			}
			FVerseCodeModel& CodeModel = CodeModelSubsystem->GetMutableCodeModel();
			// The save of the delete writes each file from the text which the Verse Code Model holds, so a change saved on disk outside of it since
			// the last Verse build would be lost. A file of a module can hold no class, and the text edit then deletes the module from the disk
			auto RefuseChangedFile = [&Name](const FString& FilePath)
			{
				FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("DeleteFileChangedOnDisk", "Cannot delete ``{0}``: the file ``{1}`` changed on disk after the last Verse build. Build the Verse code and try again."),
					FText::FromString(Name), FText::FromString(FPaths::GetCleanFilename(FilePath))));
				return FString();
			};
			// An earlier delete of the same edit can have saved the file through the Verse Code Model, as for two classes of one file
			auto IsFileSavedByEdit = [&CodeModelSavedTexts](const FString& FilePath)
			{
				const FString* SavedText = CodeModelSavedTexts->Find(FPaths::ConvertRelativePathToFull(FilePath));
				FString DiskText;
				return SavedText && FFileHelper::LoadFileToString(DiskText, *FPaths::ConvertRelativePathToFull(FilePath)) && DiskText.Equals(*SavedText, ESearchCase::CaseSensitive);
			};
			// The paths to restore after a failed save are found before the remove, as the remove hides the module and its classes from the
			// queries
			TArray<UE::Core::FVersePath> ClassPaths;
			TArray<UE::Core::FVersePath> ModulePaths;
			TArray<FString> FilePaths = ModuleFilePaths;
			if (bIsModule)
			{
				CodeModel.Query().GatherClassVersePaths(Path, ClassPaths);
				CodeModel.Query().GatherAllModuleVersePaths(ModulePaths);
				ModulePaths.RemoveAll([&VersePath](const UE::Core::FVersePath& ModulePath) { return !IsAtOrBelowVersePath(ModulePath.ToString(), VersePath); });
				TArray<UE::Core::FVersePath> PathsInModule = ClassPaths;
				PathsInModule.Append(ModulePaths);
				PathsInModule.AddUnique(Path);
				// The save of the module writes the files which the last Verse build read for its parts, also a file where the search finds no
				// declaration of the module any more. The save refuses a file adopted from the Verse text editor
				for (const FString& MemberFile : FindMemberFiles(CodeModel, ClassPaths, ModulePaths))
				{
					FilePaths.AddUnique(MemberFile);
				}
				const FString* ChangedFilePath = FilePaths.FindByPredicate([&CodeModel, &PathsInModule, &IsFileSavedByEdit](const FString& FilePath)
				{
					const bool bIsAdopted = CodeModel.Source().IsFileAdopted(FPaths::ConvertRelativePathToFull(FilePath));
					return bIsAdopted || (!IsFileAsCodeModelHolds(CodeModel, FilePath, PathsInModule) && !IsFileSavedByEdit(FilePath));
				});
				if (ChangedFilePath && ModuleTextDelete)
				{
					return ModuleTextDelete();
				}
				if (ChangedFilePath)
				{
					return RefuseChangedFile(*ChangedFilePath);
				}
			}
			else if (const FString ClassFilePath = CodeModel.Source().GetClassSourceFilePath(Path); !ClassFilePath.IsEmpty())
			{
				if (!IsFileAsCodeModelHolds(CodeModel, ClassFilePath, { Path }) && !IsFileSavedByEdit(ClassFilePath))
				{
					return RefuseChangedFile(ClassFilePath);
				}
				FilePaths.Add(FPaths::ConvertRelativePathToFull(ClassFilePath));
			}
			// The files are checked out before the remove, as the save refuses a read-only file
			for (const FString& FilePath : FilePaths)
			{
				if (const FText DiskError = FindFileDeleteError(Name, FilePath, Packages, Plugins); !DiskError.IsEmpty())
				{
					FMessageDialog::Open(EAppMsgType::Ok, DiskError);
					return FString();
				}
			}
			if (!CheckOutVerseFiles(FilePaths))
			{
				OpenEditFailedDialog(EVerseEditKind::Delete, Name);
				return FString();
			}
			for (const FString& FilePath : FilePaths)
			{
				if (IFileManager::Get().IsReadOnly(*FilePath))
				{
					FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("DeleteFileReadOnly", "Cannot delete ``{0}``: the file ``{1}`` is read-only."),
						FText::FromString(Name), FText::FromString(FPaths::GetCleanFilename(FilePath))));
					return FString();
				}
			}
			// The save writes each file alone, and a failed save can follow the write of another file, so the files get their old text back
			TMap<FString, FString> OldTexts;
			for (const FString& FilePath : FilePaths)
			{
				FString OldText;
				if (LoadVerseFile(FilePath, OldText))
				{
					OldTexts.Add(FilePath, MoveTemp(OldText));
				}
			}
			// The scope puts back the data members and the functions of the removed modules, and the removed classes, when it fails. With no
			// editor transaction open, it records no undo, as the old Content Browser has no undo of a delete
			FVerseEditScope Scope = FVerseEditScope::JoinOpenTransaction(Path);
			for (const UE::Core::FVersePath& ModulePath : ModulePaths)
			{
				Scope.GetMutableModule(ModulePath);
			}
			for (const UE::Core::FVersePath& ClassPath : ClassPaths)
			{
				Scope.Touch(ClassPath);
			}
			const FVerseCodeModelResult Result = bIsModule ? CodeModel.RemoveModuleCascading(Path) : CodeModel.RemoveClass(Path);
			if (!Result)
			{
				FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("DeleteRefused", "Cannot delete ``{0}``: {1}"), FText::FromString(Name), Result.Reason));
				return FString();
			}
			// SaveThroughSourceControl finds no file for a removed module. A module therefore saves with CodeModel.Save, and the code above
			// already checked its file out
			const bool bIsSaved = bIsModule ? CodeModel.Save(Path) : UE::VerseCodeModel::SaveThroughSourceControl(CodeModel, Path);
			if (!bIsSaved)
			{
				// The Verse Code Model keeps a remove until a save writes it, so the next save of the file would write this delete. The
				// modules go back from the top, before the classes in them
				ModulePaths.Sort([](const UE::Core::FVersePath& A, const UE::Core::FVersePath& B) { return A.ToString().Len() < B.ToString().Len(); });
				for (const UE::Core::FVersePath& ModulePath : ModulePaths)
				{
					CodeModel.RestoreRemovedModule(ModulePath);
				}
				for (const UE::Core::FVersePath& ClassPath : bIsModule ? ClassPaths : TArray<UE::Core::FVersePath>{ Path })
				{
					CodeModel.RestoreRemovedClass(ClassPath);
				}
				// The copy in the Verse IDE can hold the delete also when the disk does not
				for (const TPair<FString, FString>& OldText : OldTexts)
				{
					RestoreVerseFile(OldText.Key, OldText.Value);
				}
				// The modules exist again, so the scope can put back their data members and functions as it closes
				Scope.Fail(LOCTEXT("DeleteNotSavedReason", "The save of the delete failed."));
				FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("DeleteNotSaved", "Cannot save the delete of ``{0}``. The Output Log gives the reason."), FText::FromString(Name)));
				return FString();
			}
			for (const FString& FilePath : FilePaths)
			{
				if (FString SavedText; LoadVerseFile(FilePath, SavedText))
				{
					CodeModelSavedTexts->Add(FPaths::ConvertRelativePathToFull(FilePath), MoveTemp(SavedText));
				}
			}
			// The Verse Code Model deletes a file left with only its `using` lines on disk only, so source control gets the delete here. A file
			// left with comments too stays on disk, therefore DeleteVerseFile deletes it
			for (const FString& FilePath : FilePaths)
			{
				FString Text;
				if (!IFileManager::Get().FileExists(*FilePath))
				{
					if (USourceControlHelpers::IsEnabled() && !USourceControlHelpers::MarkFileForDelete(FilePath, /*bSilent*/ true))
					{
						// The delete still returns its path: the file is gone from the disk, so the views and the Verse build follow it, and the
						// user marks the file for delete by hand
						FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("DeleteNotInSourceControl", "``{0}`` is deleted, but source control could not mark ``{1}`` for delete."),
							FText::FromString(Name), FText::FromString(FPaths::GetCleanFilename(FilePath))));
					}
					// The save of the Verse Code Model deletes the file and leaves it in the asset registry, which the Verse build reads
					if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
					{
						AssetRegistry->VerseDeleted(FilePath);
					}
					NotifyVerseFileDeleted(FilePath);
				}
				else if (LoadVerseFile(FilePath, Text) && HoldsNoVerseDefinition(Text))
				{
					DeleteVerseFile(FilePath);
				}
			}
			return VersePath;
		};
	}

	TArray<FString> FVerseCodeActions::FindFolderFiles(const FString& Folder)
	{
		return FindFilesInFolderTree(Folder, TEXTVIEW(".verse"));
	}

	FText FVerseCodeActions::FindFolderFilesUnsavedError(const FVerseEditItem& Item) const
	{
		const TArray<FString> FilePaths = Item.Folder.IsEmpty() ? TArray<FString>() : FindFolderFiles(Item.Folder);
		for (const FString& FilePath : FilePaths)
		{
			if (TOptional<FText> UnsavedError = Private::FindUnsavedEditError(EVerseEditKind::Delete, Item.Name, FilePath, Sources.UnsavedVersePaths))
			{
				return MoveTemp(*UnsavedError);
			}
		}
		return FText();
	}

	bool FVerseCodeActions::DeleteFolderFiles(const FString& Folder)
	{
		const TArray<FString> FilePaths = FindFolderFiles(Folder);
		// As in DeleteVerseFile, the copy of each file in the Verse IDE is emptied first
		UVerseCodeModelSubsystem* CodeModelSubsystem = UVerseCodeModelSubsystem::Get();
		TMap<FString, FString> OldTexts;
		TSet<FString> ReadOnlyFiles;
		for (const FString& FilePath : FilePaths)
		{
			FString OldText;
			if (!FFileHelper::LoadFileToString(OldText, *FilePath))
			{
				continue;
			}
			if (IFileManager::Get().IsReadOnly(*FilePath))
			{
				ReadOnlyFiles.Add(FilePath);
			}
			if (CodeModelSubsystem)
			{
				FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*FilePath, /*bNewReadOnlyValue=*/ false);
				CodeModelSubsystem->GetMutableCodeModel().Source().SaveSourceText(FilePath, FString());
			}
			OldTexts.Add(FilePath, MoveTemp(OldText));
		}
		// One source control call for all the files, as each call waits for the server. Source control marks a read-only file for delete too,
		// as a file which is not checked out is read-only. When MarkFilesForDelete fails, the steps of ContentBrowserFileData::DeleteFileItems
		// follow, and the delete counts as done with a message: a writable file goes from the disk alone, a file which was read-only stays,
		// and a file which MarkFilesForDelete deleted on disk without its mark stays deleted
		const bool bUsesSourceControl = USourceControlHelpers::IsEnabled();
		const bool bIsMarked = bUsesSourceControl && USourceControlHelpers::MarkFilesForDelete(FilePaths, /*bSilent*/ true);
		bool bIsDone = !bUsesSourceControl || bIsMarked;
		UE_CLOGF(!bIsDone, LogVerseCodeActions, Warning, "Source control could not mark each .verse file of '%ls' for delete.", *Folder);
		for (const FString& FilePath : FilePaths)
		{
			// The copy in the Verse IDE can clear the read-only flag of a file above, so ReadOnlyFiles holds the flag before the delete
			const bool bIsGone = !IFileManager::Get().FileExists(*FilePath)
				|| (!bIsMarked && !ReadOnlyFiles.Contains(FilePath) && IFileManager::Get().Delete(*FilePath, /*RequireExists=*/ false, /*EvenReadOnly=*/ true));
			if (!bIsGone)
			{
				// A file which stays gets its text back on disk and in the Verse IDE, as MarkFilesForDelete reverts an opened file first. A file
				// which was not checked out gets its read-only flag back, as source control leaves a closed file read-only
				if (const FString* OldText = OldTexts.Find(FilePath))
				{
					Private::RestoreVerseFile(FilePath, *OldText);
				}
				if (ReadOnlyFiles.Contains(FilePath))
				{
					FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*FilePath, /*bNewReadOnlyValue=*/ true);
				}
				UE_LOGF(LogVerseCodeActions, Warning, "Could not delete '%ls'.", *FilePath);
				bIsDone = false;
				continue;
			}
			if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
			{
				AssetRegistry->VerseDeleted(FilePath);
			}
			Private::NotifyVerseFileDeleted(FilePath);
		}
		return bIsDone;
	}
} // namespace VerseContentBrowser

#undef LOCTEXT_NAMESPACE
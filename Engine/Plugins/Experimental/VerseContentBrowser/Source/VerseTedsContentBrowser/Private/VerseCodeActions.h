// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Containers/VersePath.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "VerseItemActions.h"

namespace VerseContentBrowser
{
	/** A declaration in the text of a .verse file, such as `enemy<public> := class(base):`, with the indented lines of its body */
	struct FVerseDeclarationBlock
	{
		/** The offset of the first line of the block: its attributes, such as @editable, else its declaration */
		int32 Start = 0;

		/** The offset after the line end of the last line of the body which is not blank and not a comment */
		int32 End = 0;

		/** The indentation of the declaration, in characters */
		int32 Indent = 0;
	};

	/** The kind of the definition which a declaration search looks for */
	enum class EVerseDeclarationKind : uint8
	{
		/** A class, an interface or a struct */
		Definition,

		Module,
	};

	/**
	 * Returns the declaration at NamePath in Text of a definition of Kind. NamePath holds one name for a definition at the top level of the
	 * file, plus one name for each inline module around the definition, such as {"Inline", "thing"}. The definition can have an indented body
	 * or a body in braces, such as `thing := class{}`, and each inline module around it an indented body. Unset when no declaration or several
	 * declarations match, or when code follows the closing brace on its line
	 */
	TOptional<FVerseDeclarationBlock> FindVerseDeclaration(FStringView Text, TConstArrayView<FString> NamePath, EVerseDeclarationKind Kind);

	/** The outcome of SearchVerseDeclaration */
	struct FVerseDeclarationSearch
	{
		/** The declaration, when FindVerseDeclaration finds it */
		TOptional<FVerseDeclarationBlock> Block;

		/** True when Text declares NamePath, also when an edit cannot cut the declaration, such as two declarations in one file */
		bool bIsDeclared = false;
	};

	/** Returns the declaration at NamePath in Text as FindVerseDeclaration does, and whether Text declares NamePath when it gives no block */
	FVerseDeclarationSearch SearchVerseDeclaration(FStringView Text, TConstArrayView<FString> NamePath, EVerseDeclarationKind Kind);

	/**
	 * Returns Text without Block and the blank lines after it. A scope left with no definition gets an empty body in braces, such as Inline
	 * := module{}
	 */
	FString RemoveVerseBlock(FStringView Text, const FVerseDeclarationBlock& Block);

	/** Returns true when Text holds only `using` lines, comments and blank lines */
	bool HoldsNoVerseDefinition(FStringView Text);

	/**
	 * Returns the Verse paths of the edits of the Verse Code Model which are not on disk, such as an edit in the Verse Class Editor before its
	 * save. A Verse build drops these edits
	 */
	TArray<UE::Core::FVersePath> FindUnsavedVersePaths();

	/**
	 * Deletes a class, an interface, a struct or an inline module of a .verse file, and the .verse files of a module folder. MakeDelete returns
	 * the delete ready to run, or an empty function with the reason in OutReason. The delete returns the Verse path which it deleted, or an
	 * empty path when it failed. The deletes of one edit come from one FVerseCodeActions, as a delete reads the files which an earlier
	 * delete saved through the Verse Code Model
	 */
	class FVerseCodeActions final
	{
	public:
		explicit FVerseCodeActions(const FVerseEditSources& InSources);

		/** Returns the delete of the definition or the inline module of Item */
		TFunction<FString()> MakeDelete(const FVerseEditItem& Item, FText& OutReason) const;

		/**
		 * Returns the delete of each declaration `Name := module` of the folder module of Item in the .verse files above its folder, as a
		 * module can have a folder and such declarations. An empty function with no reason when no file declares the module
		 */
		TFunction<FString()> MakeModuleDeclarationsDelete(const FVerseEditItem& Item, FText& OutReason) const;

		/** Returns the full paths of the .verse files of Folder and of its subfolders */
		static TArray<FString> FindFolderFiles(const FString& Folder);

		/** Deletes the .verse files of Folder and of its subfolders through source control. Returns false when a file failed */
		static bool DeleteFolderFiles(const FString& Folder);

		/** Returns why the delete of the .verse files of the folder of Item cannot run, as one of them has unsaved changes, else an empty text */
		FText FindFolderFilesUnsavedError(const FVerseEditItem& Item) const;

	private:
		/** Where the declaration of an item is. NamePath holds the names from the top level of the file to the item */
		struct FDeclarationSource
		{
			FString FilePath;
			TArray<FString> NamePath;
			EVerseDeclarationKind Kind = EVerseDeclarationKind::Definition;

			/** The name of the read-only package which holds the file, or an empty string for a file which the edit can change */
			FString ReadOnlyRootName;
		};

		/**
		 * Returns the declarations of Item in the .verse files of the folders of each module above Item, as an inline module around Item
		 * can sit in a file of any of them. A module can have several declarations. Unset, with the reason in OutReason, when a Verse
		 * package of such a folder has legacy .vmodule files. Empty, with the reason in OutReason, when no module above Item has an
		 * editable folder. A declaration in a file of a read-only package has the name of the package in ReadOnlyRootName. The function
		 * keeps its answer for the rest of the frame, as a menu checks several edits of one item
		 */
		TOptional<TArray<FDeclarationSource>> FindDeclarationSources(const FVerseEditItem& Item, FText& OutReason) const;

		/** Returns the declarations of FindDeclarationSources, read from the .verse files with no cache */
		TOptional<TArray<FDeclarationSource>> FindDeclarationSourcesInFiles(const FVerseEditItem& Item, FText& OutReason) const;

		/** Returns Declarations with the declarations in the files of read-only packages left out */
		static TArray<FDeclarationSource> FindEditableDeclarations(TArray<FDeclarationSource> Declarations);

		/**
		 * Returns the declarations of the definition or the inline module of Item: one for a definition, one or more for a module. Unset,
		 * with the reason in OutReason, when no editable file declares Item, or when two files declare a definition
		 */
		TOptional<TArray<FDeclarationSource>> FindItemDeclarations(const FVerseEditItem& Item, FText& OutReason) const;

		/** Returns the delete of the definition or the inline module of Item in the text of its file, for a Verse Code Model which is not available */
		TFunction<FString()> MakeTextDelete(const FVerseEditItem& Item, FText& OutReason) const;

		/** Returns the delete of Declarations of Item in the text of their files, or an empty function with the reason in OutReason */
		TFunction<FString()> MakeDeclarationsTextDelete(const FVerseEditItem& Item, TArray<FDeclarationSource> Declarations, FText& OutReason) const;

		/** The sources given to the constructor. A FVerseCodeActions lives only while the call which makes an edit runs */
		const FVerseEditSources& Sources;

		/** The text of each file which a delete of MakeDelete saved through the Verse Code Model, by full path */
		TSharedRef<TMap<FString, FString>> CodeModelSavedTexts = MakeShared<TMap<FString, FString>>();
	};
} // namespace VerseContentBrowser

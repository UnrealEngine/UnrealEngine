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

		/** The offset of the name in the declaration */
		int32 NameStart = 0;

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

	/** Returns Text with the name of the declaration of Block replaced by NewName */
	FString RenameVerseDeclaration(FStringView Text, const FVerseDeclarationBlock& Block, FStringView NewName);

	/**
	 * Returns Text without Block and the blank lines after it. A scope left with no definition gets an empty body in braces, such as Inline
	 * := module{}
	 */
	FString RemoveVerseBlock(FStringView Text, const FVerseDeclarationBlock& Block);

	/**
	 * Returns the text of a new .verse file which holds Block of Text at the top level, named NewName when NewName is not empty: the `using`
	 * lines of the file and of each inline module around Block, then Block with the indentation of its scope removed
	 */
	FString MakeVerseFileFromBlock(FStringView Text, const FVerseDeclarationBlock& Block, FStringView NewName);

	/**
	 * Returns Text, the text of a .verse file of the module at FileScopeVersePath, with the relative path of each `using` line replaced by
	 * the module which FindModule gives for the path and the Verse path of the scope of the line, such as `using { /MyGame/Shapes }` for
	 * `using { Shapes }`. The scope of a line is the file, or the inline module around the line. A line stays when FindModule gives an empty
	 * path, and in a body which the text edit cannot cut
	 */
	FString QualifyRelativeUsings(FStringView Text, const FString& FileScopeVersePath, TFunctionRef<FString(FStringView UsingText, const FString& ScopeVersePath)> FindModule);

	/** Returns true when Text holds only `using` lines, comments and blank lines */
	bool HoldsNoVerseDefinition(FStringView Text);

	/**
	 * Returns true when the last Verse build of the Verse Code Model read the definition at VersePath from a .verse file on disk, also a
	 * read-only one. False for a definition of the asset reflection, of a digest or of no file, and while the Verse Code Model is not
	 * available, such as while a Verse build runs or after a failed build
	 */
	bool IsDefinedInVerseFile(const FString& VersePath);

	/**
	 * Returns Text with each full name of the definition at Change.OldVersePath replaced by the name of Change.NewVersePath, for a file of
	 * the module at FileScopeVersePath:
	 * - each path form, such as /MyGame/Props/Rock, and each path below it, such as /MyGame/Props/Rock/Part
	 * - each qualified form, such as (/MyGame/Props:)Rock, and each qualified form with a shorter module path, such as (/MyGame:)Props.Rock
	 * - each dotted form of two levels or more below the domain, such as Props.Rock, only in a file where its first level resolves: a file
	 *   at or below the module which holds that level, or a file with a `using` of that module
	 * - for a module (Change.bIsModule), each dotted name of an item of the module, such as Props.Rock for the module /MyGame/Props
	 * A dotted form which cannot reach the new path becomes the qualified form (/Domain/Module:)Leaf. The domain matches in any case, and
	 * each other level with its case, as Verse compares paths. Code inside a string interpolation {...} is rewritten. A bare name, such as
	 * Rock, and the text of a string or of a comment stay
	 */
	FString RewriteVerseFullNames(FStringView Text, FStringView FileScopeVersePath, const FVersePathChange& Change);

	/**
	 * Returns the Verse paths of the edits of the Verse Code Model which are not on disk, such as an edit in the Verse Class Editor before its
	 * save. A Verse build drops these edits
	 */
	TArray<UE::Core::FVersePath> FindUnsavedVersePaths();

	/**
	 * Renames, copies, moves or deletes a class, an interface, a struct or an inline module of a .verse file, and moves, copies or deletes the
	 * .verse files of a module folder. Each Make function returns the edit ready to run, or an empty function with the reason in OutReason. A
	 * rename, a copy and a move return the Verse path of the item after the edit, a delete returns the Verse path which it deleted, and each
	 * returns an empty path when it failed. The deletes of one edit come from one FVerseCodeActions, as a delete reads the files which an
	 * earlier delete saved through the Verse Code Model
	 */
	class FVerseCodeActions final
	{
	public:
		explicit FVerseCodeActions(const FVerseEditSources& InSources);

		/** Returns the rename of the definition or the inline module of Item to NewName. With an empty NewName, only checks that Item can be renamed */
		TFunction<FString()> MakeRename(const FVerseEditItem& Item, const FString& NewName, FText& OutReason) const;

		/**
		 * Returns the rename to NewName of each declaration `Name := module` of the folder module of Item in the .verse files above its folder,
		 * as a module can have a folder and such declarations. An empty function with no reason when no file declares the module
		 */
		TFunction<FString()> MakeModuleDeclarationsRename(const FVerseEditItem& Item, const FString& NewName, FText& OutReason) const;

		/** Returns the delete of the definition or the inline module of Item */
		TFunction<FString()> MakeDelete(const FVerseEditItem& Item, FText& OutReason) const;

		/**
		 * Returns the copy named NewName, or the move, of the definition or the inline module of Item into the module of Target, for an edit
		 * of EditKind: Duplicate, Copy or Move. The item goes into a new file NewName.verse of the folder of Target, or of the folder of its
		 * file when Target has no folder. A copy into its own module of an item inside an inline module goes after the item, in its file
		 */
		TFunction<FString()> MakeTransfer(const FVerseEditItem& Item, const FVerseEditTarget& Target, const FString& NewName, EVerseEditKind EditKind, FText& OutReason) const;

		/**
		 * Returns why the code which uses the item Name may not reach it after its move from the module at OldVersePath to the module at
		 * NewVersePath, in the folder of Target, else an empty text, as the Verse Explorer checks a move. Only a Verse build which passed and
		 * which is current for Paths, the files and the folders of the move, knows the access of the modules. Without one, the check passes, and
		 * the Verse build after the move reports each use which breaks
		 */
		FText FindMoveAccessError(const FString& Name, const FString& OldVersePath, const FString& NewVersePath, const FVerseEditTarget& Target, TConstArrayView<FString> Paths) const;

		/**
		 * Returns why the definition or the inline module of Item, or its copy, cannot take NewName in the module at TargetVersePath for an edit
		 * of EditKind, as a .verse file declares NewName there, else an empty text. The rows of the Verse Browser come from the last Verse build
		 * which passed, so they miss a name which a file declares since a failed build
		 */
		FText FindNameDeclaredError(const FVerseEditItem& Item, const FString& TargetVersePath, const FString& NewName, EVerseEditKind EditKind) const;

		/**
		 * Returns the delete of each declaration `Name := module` of the folder module of Item in the .verse files above its folder, as a
		 * module can have a folder and such declarations. An empty function with no reason when no file declares the module
		 */
		TFunction<FString()> MakeModuleDeclarationsDelete(const FVerseEditItem& Item, FText& OutReason) const;

		/** Returns the full paths of the .verse files of Folder and of its subfolders */
		static TArray<FString> FindFolderFiles(const FString& Folder);

		/** Deletes the .verse files of Folder and of its subfolders through source control. Returns false when a file failed */
		static bool DeleteFolderFiles(const FString& Folder);

		/**
		 * Moves each .verse file of OldFolder and of its subfolders into NewFolder, then deletes OldFolder when no file stays in it. Marks the new
		 * files for add and the old files for delete in source control. Returns false when a file failed, and moves no file when a new file
		 * cannot be written
		 */
		static bool MoveFolderFiles(const FString& OldFolder, const FString& NewFolder);

		/**
		 * Copies each .verse file of OldFolder and of its subfolders into NewFolder, and marks the new files for add in source control. A new
		 * file with the text of its source counts as copied, as a data source of the Content Browser can copy it with the folder. With
		 * bCopiesMissingFiles false, only the files copied by such a data source get their mark for add, such as after the user cancelled the
		 * copy. Returns false when a file is missing in NewFolder or failed, and then deletes the files which it wrote
		 */
		static bool CopyFolderFiles(const FString& OldFolder, const FString& NewFolder, bool bCopiesMissingFiles);

		/** A .verse file of a folder before a move or a copy, with the full paths of QualifyFolderFileUsings in its `using` lines */
		struct FQualifiedFile
		{
			/** The full path of the file in the folder */
			FString FilePath;

			/** The text of the file on disk */
			FString Text;

			/** Text with the full paths in its `using` lines */
			FString QualifiedText;
		};

		/**
		 * Returns each .verse file of the folder of Item and of its subfolders with a relative `using` line which names a module outside the
		 * module of Item, with the full path of that module in each such line, as the path resolves from another module after a move or a copy
		 * of the folder. Call it before the move or the copy
		 */
		TArray<FQualifiedFile> QualifyFolderFileUsings(const FVerseEditItem& Item) const;

		/**
		 * Writes the QualifiedText of each file of Files, files of OldFolder, as its copy in NewFolder, when the copy holds the Text of the file.
		 * Returns the names of the files which it could not write
		 */
		static TArray<FString> WriteQualifiedFiles(TConstArrayView<FQualifiedFile> Files, const FString& OldFolder, const FString& NewFolder);

		/** A definition at the top level of a .verse file of a folder, or the module of a subfolder of the folder */
		struct FFolderDefinition
		{
			/** The path below the folder of the .verse file of the definition, such as /Sub/rocks.verse, or of the subfolder, such as /Sub */
			FString RelativePath;

			/** The Verse path of the definition below the module of the folder, such as /Sub/rock */
			FString SubPath;

			/** Whether the definition is a module: an inline module, such as `Inline := module:`, or the module of a subfolder */
			bool bIsModule = false;

			/** Whether the definition is the module of a subfolder */
			bool bIsFolder = false;
		};

		/** Returns the definitions at the top level of the .verse files of Folder and of its subfolders, and the module of each subfolder */
		static TArray<FFolderDefinition> FindFolderDefinitions(const FString& Folder);

		/**
		 * Returns the Verse path changes of the definitions of Definitions, found in OldFolder, the folder of the module at OldVersePath, whose
		 * files are in NewFolder now, the folder of the module at NewVersePath. A subfolder counts when no file stays in its old folder
		 */
		static TArray<FVersePathChange> MakeMovedDefinitionChanges(TConstArrayView<FFolderDefinition> Definitions, const FString& OldFolder, const FString& OldVersePath,
			const FString& NewFolder, const FString& NewVersePath);

		/**
		 * Tells the asset registry and the open Verse text editors of each file of OldFilePaths, files of OldFolder, which a data source of the
		 * Content Browser moved into NewFolder, as MoveFolderFiles does for the files which it moves
		 */
		static void NotifyFolderFilesMoved(TConstArrayView<FString> OldFilePaths, const FString& OldFolder, const FString& NewFolder);

		/**
		 * Rewrites each old Verse path of Changes with RewriteVerseFullNames in each .verse file of the editable packages of Sources, through
		 * source control. Returns the names of the files which it could not write
		 */
		static TArray<FString> RewriteVerseFullNamesInPackages(const FVerseEditSources& Sources, TConstArrayView<FVersePathChange> Changes);

		/**
		 * Returns why the edit of EditKind of the item Name cannot run, else an empty text: an open Verse text editor of a file of the editable
		 * packages of Packages holds unsaved text with a full name which RewriteVerseFullNamesInPackages would rewrite for Changes, and a save of
		 * that text would write the old name back. Reads the folders of each package
		 */
		static FText FindUnsavedUseError(EVerseEditKind EditKind, TConstArrayView<FVersePackagePath> Packages, TConstArrayView<FVersePathChange> Changes, const FString& Name);

		/** Returns why the edit of Kind of the .verse files of the folder of Item cannot run, as one of them has unsaved changes, else an empty text */
		FText FindFolderFilesUnsavedError(EVerseEditKind EditKind, const FVerseEditItem& Item) const;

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

		/** Returns why a rename of Item cannot run when a declaration of Declarations is in a file of a read-only package, else an empty text */
		static FText FindReadOnlyPartError(const FVerseEditItem& Item, TConstArrayView<FDeclarationSource> Declarations);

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

		/** Returns the rename to NewName of Declarations of Item in the text of their files, or an empty function with the reason in OutReason */
		TFunction<FString()> MakeDeclarationsTextRename(const FVerseEditItem& Item, TArray<FDeclarationSource> Declarations, const FString& NewName, FText& OutReason) const;

		/**
		 * Returns true when the Verse Code Model is available and the last Verse build passed and is current for each file and folder of Paths,
		 * so the build knows the access of their modules
		 */
		bool IsAccessKnown(TConstArrayView<FString> Paths) const;

		/** Returns the rename of the class of Item through FVerseCodeModel::RenameClass. Requires an available Verse Code Model */
		TFunction<FString()> MakeCodeModelRename(const FVerseEditItem& Item, const FString& NewName, FText& OutReason) const;

		/** The sources given to the constructor. A FVerseCodeActions lives only while the call which makes an edit runs */
		const FVerseEditSources& Sources;

		/** The text of each file which a delete of MakeDelete saved through the Verse Code Model, by full path */
		TSharedRef<TMap<FString, FString>> CodeModelSavedTexts = MakeShared<TMap<FString, FString>>();
	};
} // namespace VerseContentBrowser

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

#define UE_API SOLARISEDITOR_API

class IPlugin;

enum class EVerseFileDefinitionKind : uint8
{
	/** A class, struct, interface, enumeration or type alias, forwarded by a type alias. */
	Type,
	Function,
	Constant,
	Other,
};

struct FVerseForwardingParameter
{
	FString Name;
	/** Parameter type with every nominal type qualified by its scope, e.g. "(/a.com/b:)my_class". */
	FString QualifiedType;
	bool bNamed = false;
};

/** A top-level definition of a Verse file, with what is needed to forward it from another location. */
struct FVerseFileDefinition
{
	FString Name;

	/**
	 * The definition's left-hand side as authored: name, specifiers and, for functions, parameters, effects and return type.
	 * Specifiers that only apply to the original definition, such as <localizes>, are left out.
	 */
	FString Declaration;

	/** Absolute paths of the file's `using`s whose modules define names that Declaration refers to. */
	TArray<FString> DeclarationUsingPaths;

	/**
	 * The names Declaration refers to, e.g. in a parameter type or a default value, other than its parameters and the
	 * definition's own name. A definition the moved files declare under such a name has to be forwarded too: otherwise
	 * the copied declaration can't resolve it at the old location once it moved.
	 */
	TArray<FString> DeclarationNames;

	/** Constants: the value type, qualified. Functions: the return type, qualified. */
	FString QualifiedType;

	/** Functions: parameters and effect specifiers (e.g. "<transacts><decides>"), see also bDecides. */
	TArray<FVerseForwardingParameter> Parameters;
	FString EffectSpecifiers;

	/**
	 * Why the definition isn't forwarded, phrased to follow its name or "it", e.g. "is a constructor.".
	 * Empty otherwise.
	 */
	FText Reason;

	// The small members last, so they share their padding.

	EVerseFileDefinitionKind Kind = EVerseFileDefinitionKind::Other;

	/**
	 * Whether a forwarding definition can be left at the old location to keep the definition working there when its file
	 * moves. Otherwise, Verse code referring to the definition there breaks.
	 */
	bool bForwardable = false;

	/** Constants and functions: Declaration has no type annotation, so the definition takes the inferred form ":=". */
	bool bInferred = false;

	/** Functions: whether the function can fail, so it's called with brackets. */
	bool bDecides = false;

	/** Whether code outside the definition's module can refer to it. */
	bool bIsPublic = false;

	/**
	 * Whether an earlier move left the definition behind: a forwarding definition or the helper module of a forwarding
	 * file. It isn't forwarded again.
	 */
	bool bPlacedByMove = false;
};

/** A `using` expression of a Verse file. */
struct FVerseFileUsing
{
	/** The expression as authored, e.g. "using { NewModuleB }". */
	FString Code;

	/**
	 * Verse path of the module it imports as the build resolved it, whether authored as an absolute or a relative path,
	 * or empty if it doesn't import a module. If empty, an absolute path is read from Code.
	 */
	FString ModuleVersePath;
};

/** What a Verse file holds that forwarding needs: its module, its `using` expressions and its top-level definitions. */
struct FVerseFileContents
{
	/** Verse path of the module the file's definitions belong to, e.g. "/a.com/b/Module". */
	FString ScopeVersePath;

	/** The file's `using` expressions. */
	TArray<FVerseFileUsing> Usings;

	TArray<FVerseFileDefinition> Definitions;
};

/** A Verse file whose contents GetFileContents gathers. */
struct FVerseFileQuery
{
	FString FilePath;

	/**
	 * Whether only the file's module and the names of its definitions are needed, as for a moved file that gets no
	 * forwarding file but whose definitions other moved files may refer to. Its definitions then count as not forwardable.
	 */
	bool bNamesOnly = false;
};

/** Why GetFileContents couldn't gather the contents of Verse files. */
struct FVerseFileContentsErrors
{
	/** For each file, why its contents couldn't be gathered, e.g. because its package is precompiled, or empty if they could. */
	TArray<FText> ContentErrors;

	/**
	 * Why the last Verse build can't provide the contents, which a build of all packages would: there's no successful
	 * build, or it didn't compile a file from source, because the file is newer than the build or the build built its
	 * package from its digest. Empty otherwise.
	 */
	FText BuildError;
};

namespace UE::Verse
{
	/**
	 * The enabled plugin holding the folder or file at Path, which doesn't have to exist. A plugin's content is mounted
	 * under the plugin's name, so the root of the path's package name names it.
	 */
	UE_API TSharedPtr<IPlugin> FindPluginContainingPath(const FString& Path);

	/**
	 * The Verse path of the module of the folder at FolderPath: the folders below a plugin's content are modules under the
	 * plugin's Verse path. The folder doesn't have to exist. Empty if no plugin with a Verse path holds it.
	 */
	UE_API FString GetFolderModuleVersePath(const FString& FolderPath);

	/**
	 * The Verse path of the module of the file at FilePath as its folders give it, see GetFolderModuleVersePath. The file
	 * doesn't have to exist.
	 */
	UE_API FString GetFolderScopeVersePath(const FString& FilePath);

	/**
	 * Whether the scope at VersePath is the one at OuterVersePath or below it, e.g. "/a.com/b/C" is below "/a.com/b". An
	 * empty OuterVersePath encloses every path.
	 */
	[[nodiscard]] UE_API bool IsSameOrBelowVersePath(const FString& VersePath, const FString& OuterVersePath);

	/**
	 * Whether the editor's most recent Verse build is current for the packages holding Paths, files or folders that don't
	 * have to exist: it compiled each of them from source, and their sources didn't change since, as the compiler decides
	 * whether to compile a package again: any change to any of its files counts, and so does a Verse file added since,
	 * which the asset registry lists but the build doesn't know. A package built from its digest, as an incremental build
	 * does for the packages that didn't change, lacks what other packages can't see, such as its internal modules, which a
	 * folder module is unless a legacy .vmodule file makes it public, and the analysis of its files. A build of all
	 * packages makes every package current. Also true for what no build could make current: there's no successful build
	 * or no package holding a path, or the package is precompiled. Without fingerprints, which the build only computes
	 * with Verse.UseIncrementalBuildFingerprints, compiled packages other than those with added files count as unchanged,
	 * as the compiler takes them. Must be called on the game thread, outside of a build.
	 */
	[[nodiscard]] UE_API bool IsBuildCurrentFor(TConstArrayView<FString> Paths);

	/**
	 * Whether the editor's most recent Verse build succeeded and its analysis is available, which GetFileContents and
	 * CanAccessModule need. Otherwise sets OutError, if given. Must be called on the game thread, outside of a build.
	 */
	[[nodiscard]] UE_API bool HasUsableBuild(FText* OutError = nullptr);

	/**
	 * Gathers the top-level definitions of the Verse files of Files from the editor's most recent Verse build's analysis of
	 * them, which may not match files whose package changed since, see IsBuildCurrentFor. For each of Files, OutContents
	 * holds the file's contents, or is empty if they couldn't be gathered, e.g. because its package is precompiled;
	 * OutErrors, if given, then holds why in its ContentErrors. Returns false, with the reason in OutErrors' BuildError if
	 * given and no file's contents gathered, if the build can't provide them, see FVerseFileContentsErrors::BuildError.
	 * Must be called on the game thread, outside of a build.
	 */
	UE_API bool GetFileContents(TConstArrayView<FVerseFileQuery> Files, TArray<FVerseFileContents>& OutContents, FVerseFileContentsErrors* OutErrors = nullptr);

	/**
	 * Whether code can access the module at ModuleVersePath from everywhere it can access the module at
	 * OtherModuleVersePath, as the editor's most recent Verse build has their modules. An internal module on a path limits
	 * its module to the code in that module's parent, or below, and a module scoped to a single module to the code in that
	 * one; the narrowest limit counts, and without one, code anywhere can access the module. A module the build doesn't know
	 * yet counts as a new folder module, which is internal without a legacy .vmodule file. The modules both paths share
	 * limit both alike. Other scoped or Epic-internal access on the other modules can't be compared and counts as less
	 * accessible, as does having no usable build. Must be called on the game thread, outside of a build.
	 */
	[[nodiscard]] UE_API bool IsAtLeastAsAccessible(const FString& ModuleVersePath, const FString& OtherModuleVersePath);

	/**
	 * Determines from the editor's most recent Verse build whether code in the module at AccessorVersePath can access
	 * every module on the path from RootVersePath to ModuleVersePath, both included. A module the build doesn't know yet
	 * counts as a new folder module, which is internal without a legacy .vmodule file: accessible from its parent module and
	 * the modules below it. The build doesn't know the internal modules of packages it built from their digest, and may not
	 * know those of packages that changed since, see IsBuildCurrentFor.
	 * Unset, with the reason in OutError if given, if that build didn't succeed or doesn't know the accessor. Must be called
	 * on the game thread, outside of a build.
	 */
	[[nodiscard]] UE_API TOptional<bool> CanAccessModule(const FString& RootVersePath, const FString& ModuleVersePath, const FString& AccessorVersePath,
		FText* OutError = nullptr);

	/**
	 * Stops forwarding the definitions of Files whose copied declarations couldn't resolve at the old location: they refer
	 * to a definition of a moved file that isn't forwarded, see FVerseFileDefinition::DeclarationNames, also through other
	 * definitions this stops forwarding. A declaration refers by name to the definitions of its file's module and of the
	 * modules the file imports. Which of several overloads it refers to isn't known, so a name counts as not forwarded if
	 * any moved overload of it isn't. The definitions of a file gathered with names only, see FVerseFileQuery, all count as
	 * not forwarded. GetFileContents already does this for the files it gathers; call it again after deciding not to
	 * forward more.
	 */
	UE_API void ExcludeDefinitionsWithUnresolvableDeclarations(TConstArrayView<FVerseFileContents*> Files);

	/**
	 * Generates the source of a Verse file that forwards the definitions of Contents from their current location to NewScopeVersePath,
	 * the Verse path of the module the file moves to. FileName is the name of the moved file, which names the forwarding
	 * file's helper module. Definitions that can't be forwarded are left out.
	 */
	[[nodiscard]] UE_API FString GenerateForwardingFile(const FVerseFileContents& Contents, const FString& FileName, const FString& NewScopeVersePath);
}

#undef UE_API

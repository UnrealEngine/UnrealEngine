// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Misc/EnumUtils.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/LSP/LSP.h"
#include "uLang/Syntax/VstNode.h"

namespace Verse
{
namespace Vst
{
struct Node;
}
}    // namespace Verse

namespace uLang
{

struct SSignature;
struct STextPosition;
class CAstNode;
class CAttributable;
class CClass;
class CModule;
class CSemanticProgram;
class CTypeBase;

namespace VerseAssist
{

/// Various filter types that are used to help narrow down completion candidate results.
enum class ESearchFilters : int32_t
{
    None = 0,
    All = 1 << 0,
    Types = 1 << 1,
    Members = 1 << 2,
    Modules = 1 << 3,
    Classes = 1 << 4,
    Enums = 1 << 5,
    Functions = 1 << 6,
    Variables = 1 << 7,
    Text = 1 << 8,
};
ULANG_ENUM_BIT_FLAGS(ESearchFilters, inline);

/// Various types of editing operations that can affect the types of completion candidates being shown.
enum class EVstNodeEditContext : int8_t
{
    Normal = 1 << 0,
    InterlinePicked = 1 << 1,
    EditMode = 1 << 2
};
ULANG_ENUM_BIT_FLAGS(EVstNodeEditContext, inline);

/// The data for a single completion candidate.
struct SCompletionItem
{
    /// The label of this completion item, by default also the text that is inserted when selecting this completion
    CUTF8String SourceString;

    /// A human-readable string with info about this item, like docstrings, symbol information, etc.
    CUTF8String Detail;

    /// For items like functions, typedefs, etc. this should be filled out with the type that the expression returns.
    /// For variables, this should be the type of variable it is.
    /// In all other cases, this should be left as an empty string.
    CUTF8String DisplayType;

    /// The kind of this completion item. Based of the kind an icon is chosen by the editor
    LSP::ECompletionItemKind Kind;

    /// The exact type of completion item this is. When not applicable this should be set to nullptr.
    const CTypeBase* Type;

    /// If non-zero, character to be "typed" after text is inserted (e.g. an open bracket for methods)
    char CharToType;
};

/// The data for a single candidate definition (i.e. when requested for a "Go to definition/declaration" operation).
struct SDefinition
{
    const CAstNode* AstNode;

    /// This is intended to store any user-facing tooltip information that should be presented to the user.
    CUTF8String Tooltip;
};

/**
 * Compares two `SCompletionItem`s for semantic equality (not whether they live at the same address in memory).
 *
 * @param a 	The first completion candidate to compare.
 * @param b 	The second completion candidate to compare.
 *
 * @return 	`true` if they are the same completion semantically, `false` otherwise.
 */
VERSEASSIST_API bool AreSCompletionItemsEqual(const SCompletionItem& a, const SCompletionItem& b);

/**
 * Checks if the given LSP completion item kind is accepted by the given `VerseAssist` filters.
 *
 * @param Kind 		The LSP-compatible item kind filter to check.
 * @param Filters 		The `VerseAssist` filter(s) to check against.
 *
 * @return 			`true` if the item kind is accepted, `false` otherwise.
 */
VERSEASSIST_API bool IsECompletionItemKindValidForFilters(const LSP::ECompletionItemKind Kind, const ESearchFilters Filters);

/**
 * Checks if the given completion candidate is accepted by the given filter(s).
 *
 * @param Item 		The completion candidate to check.
 * @param Filters 		The `VerseAssist` filter(s) to check against.
 *
 * @return 			`true` if the completion candidate is accepted, `false` otherwise.
 */
VERSEASSIST_API bool IsSCompletionItemValidForFilters(const SCompletionItem& Item, const ESearchFilters Filters);

/**
 * For a given VST node, find out what appropriate auto-completions are available for it. (i.e. Adding after the node.)
 *
 * @param VstNode			A reference to the VST node to check.
 * @param Filters			Can be used to filter out results that only match those of the given type.
 * @param SemanticProgram	A reference to the already-parsed semantic hierarchy. This will be used to help determine symbols in
 * scope.
 * @param OutItems			This will be populated with the available completions for the given `VstNode`.
 *
 * @return					Returns the number of items that were newly-accumulated after the procedure returns.
 */
VERSEASSIST_API int AccumulateSCompletionItemsFromVstNode(const Verse::Vst::Node& VstNode, const ESearchFilters Filters, const CSemanticProgram& SemanticProgram, TArray<SCompletionItem>& OutItems);

/**
 * For a given VST node, find out what appropriate completions are available for replacing it.
 *
 * @param VstNode 				A reference to the VST node to check.
 * @param Filters 				Can be used to filter out results that only match those of the given type.
 * @param SemanticProgram 		A reference to the already-parsed semantic hierarchy. This will be used to help determine symbols in
 * @param OutItems 			This will be populated with the available completions for the given `VstNode`.
 *
 * @return 					Returns the number of items that were newly-accumulated after the procedure returns.
 */
VERSEASSIST_API int AccumulateSCompletionItemsForReplacingVstNode(const Verse::Vst::Node& VstNode, const ESearchFilters Filters, const CSemanticProgram& SemanticProgram, TArray<SCompletionItem>& OutItems);

/*
  For a given VST node, find the appropriate completion items available for it.

 * @param VstNode                A pointer to the node to find completion items for.
 * @param SemanticProgram        A pointer to the already-parsed semantic hierarchy. This will be used to help determine
 *                               symbols in scope.
 * @param EditContext            The type of context in which the completion is being requested. (Interline, edit/append mode, etc.)
 * @param Filters                Can be used to filter out results that only match those of the given type.
 * @param OutItems               This will be populated with the available completions for the given `VstNode`.
 */
VERSEASSIST_API int OnComplete(const Verse::Vst::Node& VstNode, const CSemanticProgram& SemanticProgram, const EVstNodeEditContext EditContext, const ESearchFilters Filters, TArray<SCompletionItem>& OutItems);

/**
 * For a given VST node, walks its ascendants until it finds the module that it was defined in.
 *
 * @param VstNode 				The VST node to find the module that it was defined in.
 * @param SemanticProgram 		The semantic program that was already created during semantic analysis.
 *
 * @return 					A pointer to the module that the VST node was defined in, or `nullptr` if one
 * 							 could not be found or an error otherwise occurred.
 */
VERSEASSIST_API const CModule* FindCModuleFromVstNode(const Verse::Vst::Node& VstNode, const CSemanticProgram& SemanticProgram);

/** Generates a string describing the attribute text for a given object. */
VERSEASSIST_API CUTF8String GetAttributeText(const CAttributable* Attributable, const CSemanticProgram& SemanticProgram);

/// @overload
VERSEASSIST_API CUTF8String GetAttributeText(const CClass* Class, const CSemanticProgram& SemanticProgram);

/**
 * Finds where a VST node was originally declared/defined.
 *
 * @param VstNode			The VST node to find the definition for.
 * @param SemanticProgram	The semantic program that was already created during semantic analysis.
 * @param OutDefinition	Storage for the result that will contain the information about the definition.
 *
 * @return					`true` if a definition could be found for the VST node, `false` otherwise.
 */
VERSEASSIST_API bool FindDefinitionOfNode(const Verse::Vst::Node& VstNode, const CSemanticProgram& SemanticProgram, SDefinition& OutDefinition);

/**
 * Get string representation of a signature.
 */
VERSEASSIST_API CUTF8String GetSignatureText(const SSignature& Signature);

/**
 * Find the VST node that maps to the given position in a Verse snippet.
 *
 * @param SnippetFilePath	The fully-qualified file path to the Verse snippet.
 * @param Position 		The position within the snippet to find the VST node that maps to it.
 *
 * @return 				The VST node if it can be found. If the position is out of range or a VST
 * 						node could not be found, returns `nullptr`.
 */
VERSEASSIST_API Verse::Vst::TNodePtr<Verse::Vst::Node> FindNodeByDocumentPosition(const CUTF8StringView& SnippetFilePath, const STextPosition& Position);

VERSEASSIST_API bool FindDefinition(const Verse::Vst::TNodeRef<Verse::Vst::Node>& InNode, const CUTF8String& InName, Verse::Vst::TNodeRef<Verse::Vst::Node>& OutNode);

};    // namespace VerseAssist
}    // namespace uLang

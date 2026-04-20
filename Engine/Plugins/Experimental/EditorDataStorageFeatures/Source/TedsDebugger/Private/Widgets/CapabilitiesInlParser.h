// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Tuple.h"
#include "Containers/StringView.h"

namespace UE::Editor::DataStorage::Debug
{
	/** A single member function of a capability. */
	struct FFunctionItem
	{
		FAnsiStringView Name;
		FAnsiStringView ReturnType;
		TArray<TPair<FAnsiStringView, FAnsiStringView>> Args;  // { TypeString, NameString } per parameter
		FAnsiStringView TemplateParams;
		int32 LineNumber = 0;
		bool bIsConst = false;
		FAnsiStringView DocComment;
	};

	/** A query context capability and all its member functions. */
	struct FCapabilityItem
	{
		FAnsiStringView Name;
		bool bSupportsSingle = false;
		bool bSupportsBatch = false;
		int32 LineNumber = 0;
		FAnsiStringView DocComment;
		TArray<FFunctionItem> Functions;
	};

	/** Result returned by FCapabilitiesInlParser::Parse(). */
	struct FCapabilitiesDocument
	{
		TArray<FCapabilityItem> Capabilities;
	};

	namespace InlParser
	{ 
		struct FInlContent; 
	}

	/**
	 * Parses the content of TypedElementQueryCapabilities.inl (embedded as a raw string literal)
	 * and produces a FCapabilitiesDocument containing all capability and function definitions.
	 */
	class FCapabilitiesInlParser
	{
	public:
		explicit FCapabilitiesInlParser(FAnsiStringView InlContent);

		/** Parses the inl content and returns the full capability document. */
		FCapabilitiesDocument Parse();

		/**
		 * Converts a raw doc-comment block (FAnsiStringView) to plain text.
		 * Strips the comment delimiter lines from body lines.
		 */
		static FString DocCommentToText(FAnsiStringView Comment);

		/** Builds a plain-text function signature string for clipboard use. */
		static FString BuildSignatureText(const FFunctionItem& Item);

	private:
		/** Macro-expands TypedElementQueryCapabilities.inl to populate Items. */
		void BuildTree();

		/** Parses #if defined(WithWrappers) sections and appends wrapper functions to Items. */
		void ParseWrappers(const InlParser::FInlContent& Inl);

		/** Populates DocComment on every capability and function node in Items. */
		void AttachDocComments(const InlParser::FInlContent& Inl);

		FAnsiStringView RawContent;
		TArray<FCapabilityItem> Items;  // working state, transferred to document on Parse()
	};

} // namespace UE::Editor::DataStorage::Debug

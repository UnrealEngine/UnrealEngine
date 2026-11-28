// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileHandle.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Memory/MemoryView.h"
#include "Misc/AssertionMacros.h"

#include "uLang/Syntax/VstNode.h"

#include <memory>

/**
 * Binary form of a parsed snippet. Equal trees save to equal bytes.
 * Parent links and mapped AST nodes are not saved. Project, Package, Module and ParseError nodes are not supported.
 */
TArray64<uint8> SaveVstSnippet(const Verse::Vst::Snippet& Snippet);

/** Null if the blob is not one that SaveVstSnippet wrote. */
Verse::Vst::TNodePtr<Verse::Vst::Snippet> LoadVstSnippet(FMemoryView Blob);

/** A data item holding a snippet is saved with the functions above, not Ness. The pointer must be set before the item is finalized. */
template <>
inline const FDataItemType TDataItemType<Verse::Vst::TNodePtr<Verse::Vst::Snippet>> = {
	[](void* DataItem) { std::destroy_at(static_cast<Verse::Vst::TNodePtr<Verse::Vst::Snippet>*>(DataItem)); },
	[](const void* DataItem)
	{
		const Verse::Vst::TNodePtr<Verse::Vst::Snippet>& Snippet = *static_cast<const Verse::Vst::TNodePtr<Verse::Vst::Snippet>*>(DataItem);
		checkf(Snippet.IsValid(), TEXT("A snippet data item was finalized without a snippet."));
		return SaveVstSnippet(*Snippet);
	},
	[](FMemoryView Blob, TArray64<uint8>& OutBlob)
	{
		const Verse::Vst::TNodePtr<Verse::Vst::Snippet> Snippet = LoadVstSnippet(Blob);
		if (!Snippet.IsValid())
		{
			return false;
		}
		OutBlob = SaveVstSnippet(*Snippet);
		return true;
	}};

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"
namespace uLang { class CSymbol; }

#include "uLang/Common/Containers/Set.h"
#include "uLang/Common/Text/UTF8String.h"
#include "Compiler/Legacy/Parser/ReservedSymbols.inl"
#include "Compiler/Legacy/SourceProject/UploadedAtFNVersion.h"
#include "Compiler/Legacy/SourceProject/VerseVersion.h"

namespace VerseLegacy
{

enum class EIsReservedSymbolResult : uint8_t
{
	NotReserved,
	Reserved,
	ReservedFuture
};

#define VISIT_RESERVED_SYMBOL(Name, Symbol, Reservation, VerseVersion, \
	FNVersion)                                                         \
	Name,
/// Represents the set of reserved symbols in the semantic analyzer (not the
/// parser!)
enum class EReservedSymbol : uint32_t
{
	VERSE_ENUMERATE_RESERVED_SYMBOLS(VISIT_RESERVED_SYMBOL)
};
#undef VISIT_RESERVED_SYMBOL

/// Gets the corresponding reserved string.
CUTF8StringView
GetReservedSymbol(const EReservedSymbol Identifier);

/// Gets the type of reservation this symbol has.
EIsReservedSymbolResult GetReservationForSymbol(
	const EReservedSymbol Identifier, const uint32_t CurrentVerseVersion,
	const uint32_t CurrentUploadedAtFNVersion);
/// @overload
EIsReservedSymbolResult GetReservationForSymbol(
	const CSymbol& Identifier, const uint32_t CurrentVerseVersion,
	const uint32_t CurrentUploadedAtFNVersion);

/// Gets all reserved tokens (both the parser and semantic analyzer).
TSet<CUTF8String>
GetReservedSymbols(const uint32_t CurrentVerseVersion,
	const uint32_t CurrentUploadedAtFNVersion);
} // namespace uLang

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/TypeDefs.h"

namespace n2io {

// Per-Unit flag bits (Index::flags). Position encodes the axis; a new flag
// picks its byte by axis and owner: of the OPTIONAL bits, 0-7 are n2io's
// (`n2io::flags::`) and 8-15 the schema layer's (its own `flags::`
// namespace).
//
//   Byte | Bits  | Axis                              | Mask
//   -----+-------+-----------------------------------+------------------------
//    0,1 |  0-15 | Persistent, OPTIONAL on wire      | kPersistentOptionalMask
//    2   | 16-23 | Persistent, REQUIRED on wire      | kPersistentRequiredMask
//    3   | 24-31 | Runtime (never on wire)           | kRuntimeFlagsMask
//
// Of n2io's OPTIONAL bits, 0-2 are the declared ones (kDeclaredFlagsMask),
// 3 the authored one and 4-7 free. Readers ignore unknown OPTIONAL bits and
// reject the file on unknown REQUIRED bits (reserved for decode-changing
// flags; none defined).
namespace flags {
constexpr FlagsType None{0u};

// The declared bits, in the order a UnitDef states its facts: each stamped
// from its unit's declaration (UnitMetadata::flags) at insert, convert,
// clean and a canonical write, which restamp a forged or missing one. A
// reader holding the declaration reads the query's bit, never the entry's.
// Required: the Unit's type is Required (UnitDef::kRequired). n2io's readers
// that need the schema's Required order ask the schema, never this bit. A
// filter reads the query's, which is the entry's claim where no schema at
// hand declares the unit: a filter that must not keep such a unit by its
// claim also drops flags::Unknown.
constexpr FlagsType Required{1u << 0};

// The Unit is made from other units of its fragment and may be evicted at
// any time: its reader makes it again or reads its sources.
constexpr FlagsType Derived{1u << 1};

// The Unit is one of its type's units along the unit-id axis; clear, its
// type's Singleton.
constexpr FlagsType Partitioned{1u << 2};

// The Unit may be omitted from size-constrained cooks; an unflagged Unit
// is kept. Authored (Unit::setFlags), never declared.
constexpr FlagsType Optional{1u << 3};

// An async fetch is in flight for the Unit, from its selection until its
// read settles or the fetch refuses: stated by a streaming backing's
// `flags()` beside its `UnitStatus::Pending`, never stored in an entry.
constexpr FlagsType Pending{1u << 24};

// The stored hash may not describe the Unit's bytes: set only by an
// operation that may change the Unit's own bytes or that inserts or remaps
// its entry (Buffer / OptionalProxy non-const ctors, resize, allocate,
// compact / remap writers, unit insertion), never by an evict, which writes
// no survivor's bytes. `clean` re-hashes only Dirty units.
constexpr FlagsType Dirty{1u << 25};

// Handle-overlay bit stamped by enumeration when no installed
// dispatcher recognises the entry's (type, version): "cannot decode;
// round-trip verbatim". Schema-relative, so never written to IndexTable.
constexpr FlagsType Unknown{1u << 26};

// Every slot map of the Unit is owned-consistent: each non-tombstone
// directory cell names the slot whose id carries the cell's ordinal in
// the table's space. Set when the engine creates the Unit; cleared on
// a converted destination; a checkpoint restore brings it back with the
// captured bytes. The first shrink of a Unit without it reads every
// directory of the Unit once in full, tombstones every cell no id owns and
// sets it.
constexpr FlagsType SlotMapsOwned{1u << 27};
}  // namespace flags

constexpr FlagsType kPersistentOptionalMask = 0x0000FFFFu;
constexpr FlagsType kPersistentRequiredMask = 0x00FF0000u;
constexpr FlagsType kPersistentMask = kPersistentOptionalMask | kPersistentRequiredMask;
constexpr FlagsType kRuntimeFlagsMask = 0xFF000000u;

// The persistent bits an entry carries by its unit's declaration
// (UnitMetadata::flags).
constexpr FlagsType kDeclaredFlagsMask = flags::Required | flags::Derived | flags::Partitioned;

// The runtime bits a load carries over from a file and a verbatim write
// ships into one: Dirty (an edited payload beside its stale hash) and the
// schema-relative Unknown. The other two never describe a file: Pending
// is a fetch in flight, and SlotMapsOwned asserts a directory the engine
// read - a file may not assert that. Every loader strips them (an eager
// load then refreshes the manifest hash the file computed over a stripped
// bit), every writer drops them, and clean drops the whole runtime byte
// after re-hashing.
constexpr FlagsType kLoadedRuntimeFlagsMask = kRuntimeFlagsMask & ~(flags::Pending | flags::SlotMapsOwned);

}  // namespace n2io

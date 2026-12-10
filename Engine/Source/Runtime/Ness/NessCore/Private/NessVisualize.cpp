// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessVisualize.h"
#include "NessInternalBuild.h"
#include "NessInternalFormat.h"
#include "Misc/Guid.h"
#include "Modules/VisualizerDebuggingState.h"
#include <type_traits>

#define NESS_DBGVIS_VERIFY_TYPE(Type) \
	static_assert(sizeof(Type) == sizeof(DbgVis::Type)); \
	static_assert(alignof(Type) == alignof(DbgVis::Type))

#define NESS_DBGVIS_VERIFY_MEMBER(Type, Member) \
	static_assert(offsetof(Type, Member) == offsetof(DbgVis::Type, Member)); \
	static_assert(std::is_same_v<decltype(Type::Member),decltype(DbgVis::Type::Member)>);

#define NESS_DBGVIS_VERIFY_BITFIELD(Type, Member) \
	static_assert(std::is_integral_v<decltype(Type::Member)> == std::is_integral_v<decltype(DbgVis::Type::Member)>); \
	static_assert(std::is_enum_v<decltype(Type::Member)> == std::is_enum_v<decltype(DbgVis::Type::Member)>);

#define NESS_DBGVIS_VERIFY_ENUMERATOR(Enum, Constant) \
	static_assert((uint64)Enum::Constant == (uint64)DbgVis::Enum::Constant);


namespace Ness
{

// Verify layouts for duplicated debug types for InternalBuild.h

NESS_DBGVIS_VERIFY_TYPE(FBuiltStruct);
NESS_DBGVIS_VERIFY_MEMBER(FBuiltStruct, NumMembers);
NESS_DBGVIS_VERIFY_MEMBER(FBuiltStruct, Members);

NESS_DBGVIS_VERIFY_TYPE(FBuiltRange);
NESS_DBGVIS_VERIFY_MEMBER(FBuiltRange, Num);
NESS_DBGVIS_VERIFY_MEMBER(FBuiltRange, Data);


// Verify layouts for duplicated debug types for InternalFormat.h

NESS_DBGVIS_VERIFY_TYPE(FSchemaBatch);
NESS_DBGVIS_VERIFY_MEMBER(FSchemaBatch, NumNestedScopes);
NESS_DBGVIS_VERIFY_MEMBER(FSchemaBatch, NestedScopesOffset);
NESS_DBGVIS_VERIFY_MEMBER(FSchemaBatch, NumParametricTypes);
NESS_DBGVIS_VERIFY_MEMBER(FSchemaBatch, NumSchemas);
NESS_DBGVIS_VERIFY_MEMBER(FSchemaBatch, NumStructSchemas);
NESS_DBGVIS_VERIFY_MEMBER(FSchemaBatch, SchemaOffsets);

NESS_DBGVIS_VERIFY_TYPE(ESuper);
NESS_DBGVIS_VERIFY_ENUMERATOR(ESuper, No);
NESS_DBGVIS_VERIFY_ENUMERATOR(ESuper, Unused);
NESS_DBGVIS_VERIFY_ENUMERATOR(ESuper, Used);
NESS_DBGVIS_VERIFY_ENUMERATOR(ESuper, Reused);

NESS_DBGVIS_VERIFY_TYPE(FStructSchema);
NESS_DBGVIS_VERIFY_MEMBER(FStructSchema, Type);
NESS_DBGVIS_VERIFY_MEMBER(FStructSchema, NumMembers);
NESS_DBGVIS_VERIFY_MEMBER(FStructSchema, NumRangeTypes);
NESS_DBGVIS_VERIFY_MEMBER(FStructSchema, NumInnerSchemas);
NESS_DBGVIS_VERIFY_MEMBER(FStructSchema, Version);
NESS_DBGVIS_VERIFY_BITFIELD(FStructSchema, Inheritance);
NESS_DBGVIS_VERIFY_BITFIELD(FStructSchema, IsDense);
NESS_DBGVIS_VERIFY_MEMBER(FStructSchema, Footer);

NESS_DBGVIS_VERIFY_TYPE(FEnumSchema);
NESS_DBGVIS_VERIFY_MEMBER(FEnumSchema, Type);
NESS_DBGVIS_VERIFY_BITFIELD(FEnumSchema, FlagMode);
NESS_DBGVIS_VERIFY_BITFIELD(FEnumSchema, ExplicitConstants);
NESS_DBGVIS_VERIFY_MEMBER(FEnumSchema, Width);
NESS_DBGVIS_VERIFY_MEMBER(FEnumSchema, Num);
NESS_DBGVIS_VERIFY_MEMBER(FEnumSchema, Footer);

// Verify layouts for duplicated debug types for Load.cpp

// NESS_DBGVIS_VERIFY_TYPE(FLoadStructPlan);
// NESS_DBGVIS_VERIFY_MEMBER(FLoadStructPlan, Handle);
//
// NESS_DBGVIS_VERIFY_TYPE(FLoadBatch);
// NESS_DBGVIS_VERIFY_MEMBER(FLoadBatch, BatchId);
// NESS_DBGVIS_VERIFY_MEMBER(FLoadBatch, NumReadSchemas);
// NESS_DBGVIS_VERIFY_MEMBER(FLoadBatch, NumPlans);
// NESS_DBGVIS_VERIFY_MEMBER(FLoadBatch, Plans);

////////////////////////////////////////////////////////////////////////////////

namespace DbgVis
{

// D4B455B7-7BAB-4F1D-A944-98EC086FB4AB => d4b455b77bab4f1da94498ec086fb4ab
static constexpr FGuid GIdVisualizerGuid = FGuid(0xD4B455B7, 0x7BAB4F1D, 0xA94498EC, 0x086FB4AB);
// 0A05D5A9-DE4E-492D-989E-7F936CC1C843 => 0a05d5a9de4e492d989e7f936cc1c843
static constexpr FGuid GBatchVisualizerGuid = FGuid(0x0A05D5A9, 0xDE4E492D, 0x989E7F93, 0x6CC1C843);

void FIdScope::AssignDebuggingState()
{
	FIdScope::Global = &Current;
	(void)::UE::Core::FVisualizerDebuggingState::Assign(GIdVisualizerGuid, Global);
}

FIdScope::~FIdScope()
{
	FIdScope::Global = Previous;
	(void)::UE::Core::FVisualizerDebuggingState::Assign(GIdVisualizerGuid, Global);
}

void AssignReadSchemasDebuggingState(FSchemaBatch** Slots)
{
	(void)::UE::Core::FVisualizerDebuggingState::Assign(GBatchVisualizerGuid, Slots);
}

} // namespace DbgVis

} // namespace Ness

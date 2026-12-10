// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessBind.h"

#define UE_API NESSCORE_API

namespace Ness 
{

// Iterates over member bindings
class FMemberVisitor
{
public:
	UE_API explicit FMemberVisitor(const FSchemaBinding& InSchema);

	bool							HasMore() const			{ return MemberIdx < NumMembers; }
	uint16							GetIndex() const		{ return MemberIdx; }
	
	UE_API EMemberKind				PeekKind() const;		// @pre HasMore()
	UE_API FMemberBindType			PeekType() const;		// @pre HasMore()
	UE_API int64					PeekOffset() const;		// @pre HasMore()

	UE_API FLeafMemberBinding		GrabLeaf();				// @pre PeekKind() == EMemberKind::Leaf
	UE_API FRangeMemberBinding		GrabRange();			// @pre PeekKind() == EMemberKind::Range
	UE_API FStructMemberBinding		GrabStruct();			// @pre PeekKind() == EMemberKind::Struct
	UE_API FBindId					GrabSuper();			// @pre First grab and has declared super
	UE_API void						SkipMember();

protected: // for unit tests
	const FSchemaBinding&		Schema;
	const uint16				NumMembers;
	uint16						MemberIdx = 0;
	uint16						InnerRangeIdx = 0;		// Types of [nested] ranges
	uint16						InnerIdIdx = 0;			// Types of static structs and enums

	using FMemberBindTypeRange = TConstArrayView<FMemberBindType>;

	UE_API int64					GrabMemberOffset();
	UE_API FMemberBindTypeRange		GrabInnerTypes();
	UE_API FInnerId					GrabInnerId();
	UE_API FBindId					GrabStructSchema(FStructType Type);
	UE_API FOptionalInnerId			GrabRangeSchema(FMemberType InnermostType);
	FEnumId							GrabEnumSchema()		{ return GrabInnerId().AsEnum(); }
};

// Iterates over named member bindings, i.e. all members except any super, together with their declared names
class FNamedMemberVisitor : public FMemberVisitor
{
public:
	UE_API FNamedMemberVisitor(const FSchemaBinding& InSchema, TConstArrayView<FMemberId> InNames);

	uint16						NumNamed() const		{ return static_cast<uint16>(NumMembers - NumSupers); }
	uint16						GetNamedIndex() const	{ return static_cast<uint16>(MemberIdx - NumSupers); }	// Index among named members
	FMemberId					PeekName() const		{ return Names[MemberIdx - NumSupers]; }				// @pre HasMore()

private:
	const FMemberId*			Names;
	const uint16				NumSupers;
};

} // namespace Ness

#undef UE_API

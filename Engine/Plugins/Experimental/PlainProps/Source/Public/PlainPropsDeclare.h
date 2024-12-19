// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Templates/UniquePtr.h"

namespace PlainProps
{

struct FEnumerator
{
	FNameId					Name;
	uint64					Constant;
};

enum class EEnumMode { Flat, Flag };

struct FEnumDeclaration
{
	FTypeId					Type;			// Could be removed
	EEnumMode				Mode;
	//EOptionalLeafWidth	Width;			// Possible approach to declare enums w/o any noted values
	uint16					NumEnumerators;
	FEnumerator				Enumerators[0];	// Constants must be unique, no aliases allowed

	TConstArrayView<FEnumerator> GetEnumerators() const
	{
		return MakeArrayView(Enumerators, NumEnumerators);
	}
};

enum class EMemberPresence : uint8 { RequireAll, AllowSparse };

struct FStructDeclaration
{
	uint32					RefCount;
	FStructSchemaId			Id;				// Could be removed, might allow declaration dedup among templated types
	FTypeId					Type;			// Could be removed, might allow declaration dedup among templated types
	FOptionalStructSchemaId	Super;
	EMemberPresence			Occupancy;
	uint16					NumMembers;
	FMemberId				MemberOrder[0];

	TConstArrayView<FMemberId> GetMemberOrder() const
	{
		return MakeArrayView(MemberOrder, NumMembers);
	}

	inline static constexpr uint16 MaxMembers = 0xFFFF;
};

// Enum values are stored as integers. Aliased enum values are illegal, including composite flags.
// Aliases can be automatically removed on declaration or detected and fail hard.
enum class EEnumAliases { Strip, Fail };

class FDeclarations
{
public:
	UE_NONCOPYABLE(FDeclarations);
	explicit FDeclarations(const FDebugIds& In) : Debug(In) {}

	PLAINPROPS_API const FEnumDeclaration&			DeclareEnum(FEnumSchemaId DeclId, FTypeId Type, EEnumMode Mode, TConstArrayView<FEnumerator> Enumerators, EEnumAliases Policy);
	// Declare struct with ref count 1 or increment it and check that previous declaration matches
	PLAINPROPS_API const FStructDeclaration&		DeclareStruct(FStructSchemaId DeclId, FTypeId Type, TConstArrayView<FMemberId> MemberOrder, EMemberPresence Occupancy, FOptionalStructSchemaId Super = {});
	PLAINPROPS_API const FStructDeclaration&		DeclareNumeralStruct(FStructSchemaId DeclId, FTypeId Type, TConstArrayView<FMemberId> Numerals, EMemberPresence Occupancy);
	
	void											DropEnum(FEnumSchemaId DeclId)			{ Check(DeclId); DeclaredEnums[DeclId.Idx].Reset(); }
	PLAINPROPS_API void								DropStructRef(FStructSchemaId DeclId);

	const FEnumDeclaration&							Get(FEnumSchemaId DeclId) const			{ Check(DeclId); return *DeclaredEnums[DeclId.Idx]; }
	const FStructDeclaration&						Get(FStructSchemaId DeclId) const		{ Check(DeclId); return *DeclaredStructs[DeclId.Idx]; }
	PLAINPROPS_API const FStructDeclaration*		Find(FStructSchemaId Id) const;
	
	TConstArrayView<TUniquePtr<FEnumDeclaration>>	GetEnums() const				{ return DeclaredEnums; }
	TConstArrayView<TUniquePtr<FStructDeclaration>>	GetStructs() const				{ return DeclaredStructs; }
	const FDebugIds&								GetDebug() const				{ return Debug; }

protected:
	TArray<TUniquePtr<FEnumDeclaration>>			DeclaredEnums;
	TArray<TUniquePtr<FStructDeclaration>>			DeclaredStructs;
	const FDebugIds&								Debug;

#if DO_CHECK
	PLAINPROPS_API void								Check(FEnumSchemaId Id) const;
	PLAINPROPS_API void								Check(FStructSchemaId Id) const;
#else
	void											Check(...) const {}
#endif
};

struct IStructBindIds
{
	virtual ~IStructBindIds() = default;
	virtual FStructSchemaId GetDeclId(FStructSchemaId BindId) const = 0;
};

} // namespace PlainProps
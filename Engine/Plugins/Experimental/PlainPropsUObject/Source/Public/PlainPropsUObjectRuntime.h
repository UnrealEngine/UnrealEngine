// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsBind.h"
#include "PlainPropsDeclare.h"
#include "PlainPropsIndex.h"
#include "PlainPropsTypes.h"
#include "Containers/Map.h"
#include "UObject/NameTypes.h"
#include "UObject/ScriptDelegateFwd.h"

struct FFieldPath;

namespace PlainProps::UE
{

struct FDefaultInstance { uint64 Ptr; };

class FDefaultStructs final : public IDefaultStructs
{
public:
	~FDefaultStructs();
	void									Bind(FStructSchemaId Id, const UScriptStruct* Struct);
	void									BindZeroes(FStructSchemaId Id, SIZE_T Size, uint32 Alignment);
	void									BindStatic(FStructSchemaId Id, const void* Struct);
	void									Drop(FStructSchemaId Id);
	virtual const void*						Get(FStructSchemaId Id) override;

private:
	FMutableMemoryView						Zeroes;
	TBitArray<>								Instanced;
	TMap<FStructSchemaId, FDefaultInstance>	Instances;
#if DO_CHECK
	TBitArray<>								Bound;
#endif

	void									ReserveFlags(uint32 Idx);
};

// todo split into FCommonStructs, FCommonScopes, FCommonTypenames, FCommonMembers, access via e.g. GUE.Members.Object
struct FCommonUObjectIds
{
	explicit FCommonUObjectIds(TIdIndexer<FName>& Names);
	
	FScopeId					Core;
	FScopeId					CoreUObject;

	FStructSchemaId				Name;
	FStructSchemaId				Text;
	FStructSchemaId				Guid;
	FStructSchemaId				FieldPath;
	FStructSchemaId				SoftObjectPath;
	FStructSchemaId				ObjectPtr;
	FStructSchemaId				WeakObjectPtr;
	FStructSchemaId				LazyObjectPtr;
	FStructSchemaId				SoftObjectPtr;
	FStructSchemaId				ScriptInterface;
	FStructSchemaId				Delegate;
	FStructSchemaId				MulticastDelegate;
	FStructSchemaId				MulticastInlineDelegate;
	FStructSchemaId				MulticastSparseDelegate;
	
	FConcreteTypenameId			Optional;
	FConcreteTypenameId			Map;
	FConcreteTypenameId			Set;
	FConcreteTypenameId			Pair;
	FMemberId					Key;
	FMemberId					Value;
	FMemberId					Add;
	FMemberId					Del;
	FMemberId					Id;
	FMemberId					Object;
	FMemberId					Function;
	FMemberId					Invocations;
	FMemberId					Path;
	FMemberId					Owner;
};

struct FGlobals
{
	FGlobals();

	TIdIndexer<FName>			Names;
	FDeclarations				Types;
	FSchemaBindings				Schemas;
	FCustomBindingsBottom		Customs;
	FCustomBindingsOverlay		DeltaCustoms;
	FCommonUObjectIds			CommonIds;
	FDefaultStructs				Defaults;
};
PLAINPROPSUOBJECT_API extern FGlobals GUE;

struct FIds
{
	static FNameId				IndexName(FAnsiStringView Name)			{ return GUE.Names.MakeName(FName(Name)); }
	static FMemberId			IndexMember(FAnsiStringView Name)		{ return GUE.Names.NameMember(FName(Name)); }
	static FConcreteTypenameId	IndexTypename(FAnsiStringView Name)		{ return GUE.Names.NameType(FName(Name)); }
	static FFlatScopeId			IndexScope(FAnsiStringView Name)		{ return GUE.Names.NameScope(FName(Name)); }
	static FEnumSchemaId		IndexEnum(FTypeId Type)					{ return GUE.Names.IndexEnum(Type); }
	static FStructSchemaId		IndexStruct(FTypeId Type)				{ return GUE.Names.IndexStruct(Type); }
	static FIdIndexerBase&		GetIndexer()							{ return GUE.Names; }
	static const FDebugIds&		GetDebug()								{ return GUE.Names; }
};

struct FDefaultRuntime
{
	using Ids = FIds;
	template<class T> using CustomBindings = TCustomBind<T>;

	static FDeclarations&		GetTypes()			{ return GUE.Types; }
	static FSchemaBindings&		GetSchemas()		{ return GUE.Schemas; }
	static FCustomBindings&		GetCustoms()		{ return GUE.Customs; }
	static IDefaultStructs*		GetDefaults()		{ return nullptr; }
};

struct FDeltaRuntime : FDefaultRuntime
{
	template<class T> using CustomBindings = TCustomDeltaBind<T>;

	static FCustomBindings&		GetCustoms()		{ return GUE.DeltaCustoms; }
	static IDefaultStructs*		GetDefaults()		{ return &GUE.Defaults; }
};


//////////////////////////////////////////////////////////////////////////

struct FFieldPathBinding : ICustomBinding
{
	using Type = FFieldPath;
	const FMemberId MemberIds[2];

	FFieldPathBinding(TCustomInit<FIds>) : MemberIds{GUE.CommonIds.Path, GUE.CommonIds.Owner} {}

	void			Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext&) const;
	void			Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	static bool		Diff(const Type& A, const Type& B);
};

struct FDelegateBinding : ICustomBinding
{
	using Type = FScriptDelegate;
	const FMemberId MemberIds[2];

	FDelegateBinding(TCustomInit<FIds>) : MemberIds{GUE.CommonIds.Object, GUE.CommonIds.Function} {}

	void			Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext&) const;
	void			Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	static bool		Diff(const Type& A, const Type& B);
};

struct FMulticastInlineDelegateBinding : ICustomBinding
{
	using Type = FMulticastScriptDelegate;
	const FMemberId MemberIds[1];

	FMulticastInlineDelegateBinding(TCustomInit<FIds>) : MemberIds{GUE.CommonIds.Invocations} {}

	void			Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext&) const;
	void			Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	static bool		Diff(const Type& A, const Type& B);
};


} // namespace PlainProps::UE

namespace PlainProps
{
template<> struct TCustomBind<FFieldPath> { using Type = UE::FFieldPathBinding; };
template<> struct TCustomBind<FScriptDelegate> { using Type = UE::FDelegateBinding; };
template<> struct TCustomBind<FMulticastScriptDelegate> { using Type = UE::FMulticastInlineDelegateBinding; };
}
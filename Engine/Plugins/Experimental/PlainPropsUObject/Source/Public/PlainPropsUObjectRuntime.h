// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsBind.h"
#include "PlainPropsDeclare.h"
#include "PlainPropsIndex.h"
#include "PlainPropsTypes.h"
#include "Containers/Map.h"
#include "UObject/NameTypes.h"

namespace PlainProps::UE
{

struct FDefaultStruct;

class FDefaultStructs final : IDefaultStructs
{
public:
	~FDefaultStructs();
	void								Bind(FStructSchemaId Id, const UScriptStruct* Struct);
	void								Drop(FStructSchemaId Id);
	virtual const void*					Get(FStructSchemaId Id) override;

private:
	FMutableMemoryView					Zeroes;
	TBitArray<>							Instanced;
	TMap<FStructSchemaId, uint8*>		Instances;
};

struct FCommonUObjectIds
{
	explicit FCommonUObjectIds(TIdIndexer<FName>& Names);
	
	FScopeId					Core;
	FScopeId					CoreUObject;

	FStructSchemaId				Name;
	FStructSchemaId				Text;
	FStructSchemaId				FieldPath;
	FStructSchemaId				SoftObjectPath;
	FStructSchemaId				ObjectPtr;
	FStructSchemaId				WeakObjectPtr;
	FStructSchemaId				LazyObjectPtr;
	FStructSchemaId				SoftObjectPtr;
	FStructSchemaId				ScriptInterface;
	
	FConcreteTypenameId			Optional;
	FConcreteTypenameId			Map;
	FConcreteTypenameId			Set;
	FConcreteTypenameId			Pair;
	FMemberId					Key;
	FMemberId					Value;
	FMemberId					Add;
	FMemberId					Del;	
};

struct FGlobals
{
	FGlobals();

	TIdIndexer<FName>			Names;
	FDeclarations				Types;
	FSchemaBindings				Schemas;
	FCustomBindings				Customs;
	FCustomBindings				DeltaCustoms;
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
};

struct FDeltaRuntime : FDefaultRuntime
{
	template<class T> using CustomBindings = TCustomDeltaBind<T>;

	static FCustomBindings&		GetCustoms()		{ return GUE.DeltaCustoms; }
};

} // namespace PlainProps::UE
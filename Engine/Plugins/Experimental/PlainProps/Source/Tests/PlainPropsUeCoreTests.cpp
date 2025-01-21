// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "PlainPropsBuildSchema.h"
#include "PlainPropsCtti.h"
#include "PlainPropsIndex.h"
#include "PlainPropsInternalBuild.h"
#include "PlainPropsInternalFormat.h"
#include "PlainPropsInternalParse.h"
#include "PlainPropsInternalPrint.h"
#include "PlainPropsInternalRead.h"
#include "PlainPropsInternalTest.h"
#include "PlainPropsLoad.h"
#include "PlainPropsRead.h"
#include "PlainPropsSave.h"
#include "PlainPropsWrite.h"
#include "PlainPropsUeCoreBindings.h"
#include "Algo/Compare.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "Containers/Map.h"
#include "Logging/LogMacros.h"
#include "Math/Transform.h"
#include "Templates/UnrealTemplate.h"
#include "Tests/TestHarnessAdapter.h"

DEFINE_LOG_CATEGORY_STATIC(LogPlainPropsUeCoreTests, Log, All);

namespace PlainProps::UE::Test
{

static TIdIndexer<FName>		GNames;
static FDebugIds				GDebug(GNames);
static FDeclarations			GTypes(GDebug);
static FSchemaBindings			GSchemas(GDebug);
static FCustomBindingsBottom	GCustoms(GDebug);
static FCustomBindingsOverlay	GDeltaCustoms(GCustoms);

struct FRuntimeIds
{
	static FNameId				IndexName(FAnsiStringView Name)		{ return GNames.MakeName(FName(Name)); }
	static FMemberId			IndexMember(FAnsiStringView Name)	{ return GNames.NameMember(FName(Name)); }
	static FConcreteTypenameId	IndexTypename(FAnsiStringView Name)	{ return GNames.NameType(FName(Name)); }
	static FScopeId				IndexScope(FAnsiStringView Name)	{ return GNames.MakeScope(FName(Name)); }
	static FEnumSchemaId		IndexEnum(FTypeId Type)				{ return GNames.IndexEnum(Type); }
	static FStructSchemaId		IndexStruct(FTypeId Type)			{ return GNames.IndexStruct(Type); }
	static FIdIndexerBase&		GetIndexer()						{ return GNames; }
};

////////////////////////////////////////////////////////////////////////////////////////////////

struct FDefaultRuntime
{
	using Ids = FRuntimeIds;
	template<class T> using CustomBindings = TCustomBind<T>;

	static FDeclarations&			GetTypes()			{ return GTypes; }
	static FSchemaBindings&			GetSchemas()		{ return GSchemas; }
	static FCustomBindings&			GetCustoms()		{ return GCustoms; }
};

////////////////////////////////////////////////////////////////////////////////////////////////

struct FDeltaRuntime : FDefaultRuntime
{
	template<class T> using CustomBindings = TCustomDeltaBind<T>;

	static FCustomBindings&			GetCustoms()		{ return GDeltaCustoms; }
};

////////////////////////////////////////////////////////////////////////////////////////////////

template<typename Enum, EEnumMode Mode, class Runtime = FDefaultRuntime>
struct TScopedEnumDeclaration
{
	using Ids = typename Runtime::Ids;
	using Ctti = CttiOf<Enum>;

	FEnumSchemaId Id;
	TScopedEnumDeclaration() : Id(DeclareNativeEnum<Ctti, Ids>(Runtime::GetTypes(), Mode)) {}
	~TScopedEnumDeclaration() { Runtime::GetTypes().DropEnum(Id); }
};

template<class T>
using TScopedDefaultStructBinding = TScopedStructBinding<T, FDefaultRuntime>;

////////////////////////////////////////////////////////////////////////////////////////////////

// Maybe replace with macro, e.g. PP_DECLARE_CUSTOM_DENSE_STRUCT(FRuntimeIds, FName, void, Idx)
struct FNameDeclaration 
{
	FStructSchemaId		Id;
	FMemberId			Idx;

	FNameDeclaration(FTypeId Type = IndexStructName<FRuntimeIds, ETypename::Decl, TTypename<FName>>())
	: Id(FRuntimeIds::IndexStruct(Type))
	, Idx(FRuntimeIds::IndexMember("Idx"))
	{
		GTypes.DeclareStruct(Id, Type, MakeArrayView(&Idx, 1), EMemberPresence::RequireAll);
	}

	~FNameDeclaration()
	{
		GTypes.DropStructRef(Id);
	}
};

struct FTestCustomBinding : ICustomBinding
{
//	virtual FDualStructSchemaId GetId() const = 0;
};

struct FNameBinding : FTestCustomBinding
{
	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, const void*, const FSaveContext& Ctx) override
	{
		FSetElementId Idx = Names.Add(*static_cast<const FName*>(Src));
		Dst.Add(Declaration.Idx, Idx.AsInteger());
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod) const override
	{
		FSetElementId Idx = FSetElementId::FromInteger(FMemberLoader(Src).GrabLeaf().AsS32());
		*static_cast<FName*>(Dst) = Names.Get(Idx);
	}

	virtual bool DiffCustom(const void* StructA, const void* StructB) const override
	{
		FName A = *static_cast<const FName*>(StructA);
		FName B = *static_cast<const FName*>(StructB);
		return A.IsEqual(B, ENameCase::CaseSensitive);
	}

//	virtual FDualStructSchemaId GetId() const override { return { Declaration.Id, Declaration.Id }; }

	FNameDeclaration	Declaration;
	TSet<FName>			Names;
};

////////////////////////////////////////////////////////////////////////////////////////////////

class FBatchSaver
{
public:
	explicit FBatchSaver(const FCustomBindings& CustomBase);

	template<class T>
	void						Save(T&& Object);
	template<class T>
	bool						SaveDelta(const T& Object, const T& Default);

	TArray64<uint8>				Write(TArray<FStructSchemaId>* OutMemoryIds) const;

private:
	using IdBuiltStructPair = TPair<FStructSchemaId, const FBuiltStruct*>;
	TArray<IdBuiltStructPair>	SavedObjects;
	FNameBinding				SavedNames;
	FCustomBindingsOverlay		Customs;
	mutable FScratchAllocator	Scratch;
};

FBatchSaver::FBatchSaver(const FCustomBindings& Underlay)
: Customs(Underlay)
{
	Customs.BindStruct(SavedNames.Declaration.Id, SavedNames, GTypes.Get(SavedNames.Declaration.Id), {});
}

template<class T>
void FBatchSaver::Save(T&& Object) 
{
	FDualStructSchemaId Id = IndexStructDualId<FRuntimeIds, TTypename<std::remove_reference_t<T>>>();
	SavedObjects.Emplace(Id.DeclId, SaveStruct(&Object, Id.BindId, {GTypes, GSchemas, Customs, Scratch}));
}

template<class T>
bool FBatchSaver::SaveDelta(const T& Object, const T& Default) 
{
	FDualStructSchemaId Id = IndexStructDualId<FRuntimeIds, TTypename<std::remove_reference_t<T>>>();
	if (const FBuiltStruct* Delta = SaveStructDeltaIfDiff(&Object, &Default, Id.BindId, {GTypes, GSchemas, Customs, Scratch}))
	{
		SavedObjects.Emplace(Id.DeclId, MoveTemp(Delta));
		return true;
	}
	return false;
}

template<typename ArrayType>
void WriteNumAndArray(TArray64<uint8>& Out, const ArrayType& Items)
{
	WriteInt(Out, IntCastChecked<uint32>(Items.Num()));
	WriteArray(Out, Items);
}

template<typename T>
TConstArrayView<T> GrabNumAndArray(/* in-out */ FByteReader& It)
{
	uint32 Num = It.Grab<uint32>();
	return MakeArrayView(reinterpret_cast<const T*>(It.GrabBytes(Num * sizeof(T))), Num);
}

inline constexpr uint32 Magics[] = { 0xFEEDF00D, 0xABCD1234, 0xDADADAAA, 0x99887766, 0xF0F1F2F3 , 0x00112233};

TArray64<uint8> FBatchSaver::Write(TArray<FStructSchemaId>* OutMemoryIds) const
{
	ESchemaFormat Format = OutMemoryIds ? ESchemaFormat::InMemoryNames : ESchemaFormat::StableNames;

	// Build partial schemas
	const FStructBindIds BindIds(Customs, GSchemas);
	FSchemasBuilder SchemaBuilders(GTypes, GNames, BindIds, Scratch, Format);
	for (const IdBuiltStructPair& Object : SavedObjects)
	{
		SchemaBuilders.NoteStructAndMembers(Object.Key, *Object.Value);
	}
	FBuiltSchemas Schemas = SchemaBuilders.Build();
	if (OutMemoryIds)
	{
		*OutMemoryIds = ExtractRuntimeIds(Schemas);
	}

	// Filter out declared but unused names and ids
	FWriter Writer(GNames, BindIds, Schemas, Format);
	TArray<FName> UsedNames;
	UsedNames.Reserve(Writer.GetUsedNames().Num());
	for (FNameId Name : Writer.GetUsedNames())
	{
		UsedNames.Add(GNames.ResolveName(Name));
	}
	
	// Write ids. Just copying in-memory FNames, a stable format might use SaveNameBatch().
	TArray64<uint8> Out;
	WriteInt(Out, Magics[0]);
	WriteNumAndArray(Out, TArrayView<const FName, int32>(UsedNames));

	// Write schemas
	WriteInt(Out, Magics[1]);
	WriteAlignmentPadding<uint32>(Out);
	TArray64<uint8> Tmp;
	Writer.WriteSchemas(/* Out */ Tmp);
	WriteNumAndArray(Out, TArrayView<const uint8, int64>(Tmp));
	Tmp.Reset();

	// Write objects
	WriteInt(Out, Magics[2]);
	for (const TPair<FStructSchemaId, const FBuiltStruct*>& Object : SavedObjects)
	{
		WriteInt(/* out */ Tmp, Magics[3]);
		WriteInt(/* out */ Tmp, Writer.GetWriteId(Object.Key).Get().Idx);
		Writer.WriteMembers(/* out */ Tmp, Object.Key, *Object.Value);
		WriteSkippableSlice(Out, Tmp);
		Tmp.Reset();
	}

	// Write object terminator
	WriteSkippableSlice(Out, TConstArrayView64<uint8>());
	WriteInt(Out, Magics[4]);
	
	// Write names
	WriteNumAndArray(Out, SavedNames.Names.Array());
	WriteInt(Out, Magics[5]);
		
	return Out;
}

////////////////////////////////////////////////////////////////////////////////////////////////

class FSchemaBatchIds : public FIds
{
public:
	FSchemaBatchIds(const FSchemaBatch& InSchemas) : Schemas(InSchemas) {}

	virtual uint32				NumEnums() const override final						{ return Schemas.NumSchemas - Schemas.NumStructSchemas; }
	virtual uint32				NumStructs() const override final					{ return Schemas.NumStructSchemas; }

	virtual FTypeId				Resolve(FEnumSchemaId Id) const override final		{ return ResolveEnumSchema(Schemas, Id).Type; }
	virtual FTypeId				Resolve(FStructSchemaId Id) const override final	{ return ResolveStructSchema(Schemas, Id).Type; }

protected:
	const FSchemaBatch& Schemas;
};

class FMemoryBatchIds final : public FSchemaBatchIds
{
public:
	using FSchemaBatchIds::FSchemaBatchIds;
	using FSchemaBatchIds::Resolve;

	virtual uint32				NumNames() const override final						{ return GNames.NumNames(); }
	virtual uint32				NumNestedScopes() const override final				{ return GNames.NumNestedScopes(); }
	virtual uint32				NumParametricTypes() const override final			{ return GNames.NumParametricTypes(); }

	virtual FNestedScope		Resolve(FNestedScopeId Id) const override			{ return GNames.Resolve(Id); }
	virtual FParametricTypeView	Resolve(FParametricTypeId Id) const override		{ return GNames.Resolve(Id); }
	virtual void				AppendString(FUtf8Builder& Out, FNameId Name) const override final { GNames.ResolveName(Name).AppendString(Out); }
};

class FStableBatchIds final : public FSchemaBatchIds
{
public:
	using FSchemaBatchIds::FSchemaBatchIds;
	using FSchemaBatchIds::Resolve;

	virtual uint32				NumNames() const override final						{ return IntCastChecked<uint32>(Names.Num()); }
	virtual uint32				NumNestedScopes() const override final				{ return Schemas.NumNestedScopes; }
	virtual uint32				NumParametricTypes() const override final			{ return Schemas.NumParametricTypes; }

	virtual FNestedScope		Resolve(FNestedScopeId Id) const override			{ return ResolveNestedScope(Schemas, Id); }
	virtual FParametricTypeView	Resolve(FParametricTypeId Id) const override		{ return ResolveParametricType(Schemas, Id); }
	virtual void				AppendString(FUtf8Builder& Out, FNameId Name) const override final { Names[Name.Idx].AppendString(Out); }

	TConstArrayView<FName> Names;
};

class FLoadBatchNames : public FIds
{
public:
	FLoadBatchNames(const FIdBinding& InBinding, const FSchemaBatch& InSchemas) : Ids(GNames), Binding(InBinding), Schemas(InSchemas) {}

	virtual uint32				NumNames() const override final						{ return Ids.NumNames(); }
	virtual uint32				NumNestedScopes() const override final				{ return IntCastChecked<uint32>(Binding.NestedScopes.Num()); }
	virtual uint32				NumParametricTypes() const override final			{ return IntCastChecked<uint32>(Binding.ParametricTypes.Num()); }
	virtual uint32				NumEnums() const override final						{ return Schemas.NumSchemas - Schemas.NumStructSchemas; }
	virtual uint32				NumStructs() const override final					{ return Schemas.NumStructSchemas; }

	virtual FNestedScope		Resolve(FNestedScopeId Id) const override final		{ return Ids.Resolve(Binding.Remap(Id)); }
	virtual FParametricTypeView	Resolve(FParametricTypeId Id) const override final	{ return Ids.Resolve(Binding.Remap(Id)); }
	virtual FTypeId				Resolve(FEnumSchemaId Id) const override final		{ return ResolveEnumSchema(Schemas, Id).Type; }
	virtual FTypeId				Resolve(FStructSchemaId Id) const override final	{ return ResolveStructSchema(Schemas, Id).Type; }

	using FIds::AppendString;
	virtual void AppendString(FUtf8Builder& Out, FNameId Name) const override final			{ Ids.AppendString(Out, Name); }
	virtual void AppendString(FUtf8Builder& Out, FTypenameId Typename) const override final	{ Ids.AppendString(Out, Typename); }
	virtual void AppendString(FUtf8Builder& Out, FScopeId Scope) const override final		{ Ids.AppendString(Out, Scope); }

private:
	const FIds& Ids;
	const FIdBinding& Binding;
	const FSchemaBatch& Schemas;
};

static void PrintBatch(
	FUtf8Builder& Out,
	const FSchemaBatchIds& Ids,
	const FSchemaBatch& Schemas,
	TArray<FStructView>&& Objects)
{
	FReadBatchId Batch = MountReadSchemas(&Schemas);
	for (FStructView& Struct : Objects)
	{
		Struct.Schema.Batch = Batch;
	}
	PrintYamlBatch(Out, Ids, Batch, Objects);
	UnmountReadSchemas(Batch);
}

static void PrintBatch(
	FUtf8Builder& Out,
	TConstArrayView<FName> Names,
	const FSchemaBatch& Schemas,
	TConstArrayView<FStructView> Objects)
{
	if (Names.IsEmpty())
	{
		FMemoryBatchIds Ids(Schemas);
		PrintBatch(Out, Ids, Schemas, TArray<FStructView>(Objects));
	}
	else
	{
		FStableBatchIds Ids(Schemas);
		Ids.Names = Names;
		PrintBatch(Out, Ids, Schemas, TArray<FStructView>(Objects));
	}

	FUtf8StringView YamlView = Out.ToView();
	auto Wide = StringCast<TCHAR>(YamlView.GetData(), YamlView.Len());
	UE_LOG(LogPlainPropsUeCoreTests, Log, TEXT("%s Schemas:\n%.*s"),
		Names.IsEmpty() ? TEXT("InMemory") : TEXT("StableNames"),
		Wide.Length(), Wide.Get());
}

static void ParseBatch(FUtf8StringView YamlView, FMemoryView BinaryView, ESchemaFormat Format)
{
	TArray64<uint8> Data;
	if (Format == ESchemaFormat::StableNames)
	{
		ParseYamlBatch(Data, YamlView);
		FMemoryView ParsedBinaryView(Data.GetData(), Data.Num());
		CHECK_FALSE(DiffSchemas(BinaryView, ParsedBinaryView));
	}
	else
	{
		ParseYamlBatch(Data, YamlView);
	}
}

static void PrintLoadStruct(const FIdBinding& Binding, FStructView StructView, int32 LoadIdx)
{
	TUtf8StringBuilder<4096> YamlString;
	{
		FYamlBuilderPtr YamlBuilder = MakeYamlBuilder(YamlString);
		FLoadBatchNames BatchNames(Binding, GetReadSchemas(StructView.Schema.Batch));
		FBatchPrinter Printer(*YamlBuilder, BatchNames);
		Printer.PrintObjects({StructView});
	}
	FUtf8StringView YamlView = YamlString.ToView();
	auto Wide = StringCast<TCHAR>(YamlView.GetData(), YamlView.Len());
	UE_LOG(LogPlainPropsUeCoreTests, Log, TEXT("LoadStruct %d:\n%.*s"), LoadIdx, Wide.Length(), Wide.Get());
}

////////////////////////////////////////////////////////////////////////////////////////////////

class FBatchLoader
{
public:
	FBatchLoader(FMemoryView Data, const FCustomBindings& Underlay, TConstArrayView<FStructSchemaId> InRuntimeIds)
	: Customs(Underlay)
	{
		ESchemaFormat Format = InRuntimeIds.IsEmpty() ? ESchemaFormat::StableNames : ESchemaFormat::InMemoryNames;

		// Read ids
		FByteReader It(Data);
		CHECK(It.Grab<uint32>() == Magics[0]);
		Ids = GrabNumAndArray<FName>(It);
		CHECK(Ids.IsEmpty() != InRuntimeIds.IsEmpty());
		
		// Read schemas
		CHECK(It.Grab<uint32>() == Magics[1]);
		It.SkipAlignmentPadding<uint32>();
		uint32 SchemasSize = It.Grab<uint32>();
		FMemoryView SavedSchemasView = It.GrabSlice(SchemasSize);
		const FSchemaBatch* SavedSchemas = ValidateSchemas(SavedSchemasView);
		CHECK(It.Grab<uint32>() == Magics[2]);


		FReadBatchId Batch;
		TOptional<FIdTranslator> RuntimeIds;
		if (InRuntimeIds.IsEmpty())
		{
			// Bind saved ids to runtime ids, make new schemas with new ids and mount them
			RuntimeIds.Emplace(GNames, Ids, *SavedSchemas);
			const FSchemaBatch* LoadSchemas = CreateTranslatedSchemas(*SavedSchemas, RuntimeIds->Translation);
			Batch = MountReadSchemas(LoadSchemas);

			// Store mappings required for structs printing of untranslated scopes and parametric types
			IdBinding.Emplace(RuntimeIds->Translation);
		}
		else
		{
			// Mount saved schemas as is
			Batch = MountReadSchemas(SavedSchemas);	

			TArray<FStructSchemaId> lala = IndexRuntimeIds(*SavedSchemas, GNames);
			check(EqualItems(lala, InRuntimeIds));
		}
		
		// Read objects
		while (uint64 NumBytes = It.GrabVarIntU())
		{	
			FByteReader ObjIt(It.GrabSlice(NumBytes));
			CHECK(ObjIt.Grab<uint32>() == Magics[3]);
			FStructSchemaId Schema = { ObjIt.Grab<uint32>() };
			Objects.Add({ { Schema, Batch }, ObjIt });
		}
		
		CHECK(It.Grab<uint32>() == Magics[4]);
		CHECK(!Objects.IsEmpty());

		// Read names and bind custom loader
		Names.Names.Append(GrabNumAndArray<FName>(It));
		Customs.BindStruct(Names.Declaration.Id, Names, GTypes.Get(Names.Declaration.Id), {});
		CHECK(It.Grab<uint32>() == Magics[5]);

		// Finally create load plans
		TConstArrayView<FStructSchemaId> LoadStructIds = RuntimeIds ? RuntimeIds->Translation.GetStructIds(SavedSchemas->NumStructSchemas) : InRuntimeIds;
		Plans = CreateLoadPlans(Batch, GTypes, Customs, GSchemas, LoadStructIds, Format);

		// Mount, print, unmount, and then parse the saved batch
		TUtf8StringBuilder<4096> YamlString;
		PrintBatch(YamlString, Ids, *SavedSchemas, Objects);
		ParseBatch(YamlString.ToView(), SavedSchemasView, Format);
	}

	~FBatchLoader()
	{
		CHECK(LoadIdx == Objects.Num()); // Test should load all saved objects
		Plans.Reset();
		const FSchemaBatch* LoadSchemas = UnmountReadSchemas(Objects[0].Schema.Batch);
		if (IdBinding)
		{
			DestroyTranslatedSchemas(LoadSchemas);
		}
	}

	template<class T>
	T Load()
	{
		T Out;
		LoadInto(Out);
		return MoveTemp(Out);
	}
	
	template<class T>
	T Load(const T& Original)
	{
		T Out = Original;
		LoadInto(Out);
		return MoveTemp(Out);
	}

	template<class T>
	void LoadInto(T& Out)
	{
		FStructView In = Objects[LoadIdx];
		if (IdBinding)
		{
			PrintLoadStruct(IdBinding.GetValue(), In, LoadIdx);
		}
		LoadStruct(&Out, In.Values, In.Schema.Id, *Plans);
		++LoadIdx;
	}

private:
	TConstArrayView<FName>		Ids;
	FNameBinding				Names;
	TOptional<FIdBinding>		IdBinding;
	FCustomBindingsOverlay		Customs;
	FLoadBatchPtr				Plans;
	TArray<FStructView>			Objects;
	int32						LoadIdx = 0;
};


static void Run(void (*Save)(FBatchSaver&), void (*Load)(FBatchLoader&), const FCustomBindings& Customs = GCustoms)
{
	for (ESchemaFormat Format : {ESchemaFormat::StableNames, ESchemaFormat::InMemoryNames})
	{
		TArray64<uint8> Data;
		TArray<FStructSchemaId>	RuntimeIds;
		{
			FBatchSaver Batch(Customs);
			Save(Batch);
			Data = Batch.Write(Format == ESchemaFormat::InMemoryNames ? &RuntimeIds : nullptr);
		}

		FBatchLoader Batch(MakeMemoryView(Data), Customs, MakeArrayView(RuntimeIds));
		Load(Batch);
	}
}

//////////////////////////////////////////////////////////////////////////

//struct FNestedStructs
//{
//	FPt Point;
//	FPt StaticPoints[2];
//};
//UE_REFLECT_STRUCT(FNestedStructs, Point, StaticPoints);
//
//struct FLeafRanges
//{
//	TArray<int32> IntArray;
//	TOptional<uint8> MaybeByte;
//	TUniquePtr<float> FloatPtr;
//	TSet<uint16> ShortSet;
//	TSparseArray<bool> SparseBools;
//};
//
//struct FSuper
//{
//	uint16 Pad;
//	bool A;
//};
//UE_REFLECT_STRUCT(FSuper, A);
//
//struct FSub : FSuper
//{
//	bool B;
//	uint32 Pad;
//};
//UE_REFLECT_SUBSTRUCT(FSub, FSuper, B);
//
//
//struct FSubs
//{
//	TArray<FSub> Subs;
//};

struct FInt { int32 X; };
PP_REFLECT_STRUCT(PlainProps::UE::Test, FInt, void, X);
static bool operator==(FInt A, FInt B) { return A.X == B.X; }
inline uint32 GetTypeHash(FInt I) { return ::GetTypeHash(I.X); }

enum class EFlat1 : uint8 { A = 1, B = 3 };
enum class EFlat2 : uint8 { A, B };
enum class EFlag1 : uint8 { A = 2, B = 8, AB = 10 };
enum class EFlag2 : uint8 { A = 1, B = 2, AB = 3 };
PP_REFLECT_ENUM(PlainProps::UE::Test, EFlat1, A, B);
PP_REFLECT_ENUM(PlainProps::UE::Test, EFlat2, A, B);
PP_REFLECT_ENUM(PlainProps::UE::Test, EFlag1, A, B);
PP_REFLECT_ENUM(PlainProps::UE::Test, EFlag2, A, B);

struct FEnums
{
	EFlat1 Flat1;
	EFlat2 Flat2;
	EFlag1 Flag1;
	EFlag2 Flag2;

	friend bool operator==(FEnums, FEnums) = default;
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FEnums, void, Flat1, Flat2, Flag1, Flag2);

struct FLeafArrays
{
	TArray<bool> Bits;
	TArray<int>	Bobs;

	bool operator==(const FLeafArrays&) const = default;
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FLeafArrays, void, Bits, Bobs);

struct FComplexArrays
{
	TArray<char> Str;
	TArray<EFlat1> Enums;
	TArray<FLeafArrays> Misc;
	TArray<TArray<EFlat1>> Nested;

	bool operator==(const FComplexArrays&) const = default;
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FComplexArrays, void, Str, Enums, Misc, Nested);

struct FNames
{
	FName Name;
	TArray<FName> Names;

	bool operator==(const FNames&) const = default;
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FNames, void, Name, Names);

struct FStr
{
	FString S;
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FStr, void, S);

struct FNDC
{
	int X = -1;
	explicit FNDC(int I) : X(I) {}
	friend bool operator==(FNDC A, FNDC B) = default;
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FNDC, void, X);

struct FNDCBinding : ICustomBinding
{
	using Type = FNDC;
	const FMemberId MemberIds[1];

	template<class Ids>
	FNDCBinding(TCustomInit<Ids>)
	: MemberIds{Ids::IndexMember("X")}
	{}

	void Save(FMemberBuilder& Dst, const FNDC& Src, const FNDC*, const FSaveContext&) const
	{
		Dst.Add(MemberIds[0], Src.X);
	}

	void Load(FNDC& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		int X = FMemberLoader(Src).GrabLeaf().AsS32();
		if (Method == ECustomLoadMethod::Construct)
		{
			new (&Dst) FNDC { X };
		}
		else
		{
			Dst.X = X;
		}
	}

	static bool Diff(FNDC A, FNDC B)
	{
		return !(A == B);
	}
};

} namespace PlainProps {
template<> struct TCustomBind<UE::Test::FNDC> {	using Type = UE::Test::FNDCBinding; };
} namespace PlainProps::UE::Test {

struct FSets
{
	TSet<char> Leaves;
	TSet<TArray<uint8>> Ranges;
	TSet<FInt> Structs;
	TSet<FString> Strings; // ILeafRangeBinding
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FSets, void, Leaves, Ranges, Structs, Strings);


template<typename T>
bool ContainsElem(const TSet<T>& Set, const T& Elem)
{
	return Set.Contains(Elem);
}

template<typename K, typename V>
bool ContainsElem(const TMap<K,V>& Map, const TPair<K,V>& Elem)
{
	const auto* Value = Map.Find(Elem.Key);
	return Value && *Value == Elem.Value;
}

enum ECompare { Order, Content };

template<ECompare Cmp, typename ContainerType>
inline bool Equals(const ContainerType& A, const ContainerType& B)
{
	if (A.Num() != B.Num())
	{
		return false;
	}

	typename ContainerType::TConstIterator ItB(B);
	for (const auto& ElemA : A)
	{
		if (Cmp == ECompare::Order ? ElemA != *ItB : !ContainsElem(B, ElemA))
		{
			return false;
		}
		++ItB;
	}
	return true;
}
template<ECompare Cmp>
bool Same(const FSets& A, const FSets& B)
{
	return Equals<Cmp>(A.Leaves, B.Leaves) && Equals<Cmp>(A.Ranges, B.Ranges) && Equals<Cmp>(A.Structs, B.Structs) && Equals<Cmp>(A.Strings, B.Strings);
}

struct FMaps
{
	TMap<bool, bool> Leaves;
	TMap<int, TArray<char>> Ranges;
	TMap<FInt, FNDC> Structs;
	TMap<FString, FString> Strings; // ILeafRangeBinding
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FMaps, void, Leaves, Ranges, Structs, Strings);

template<ECompare Cmp>
bool Same(const FMaps& A, const FMaps& B)
{
	return Equals<Cmp>(A.Leaves, B.Leaves) && Equals<Cmp>(A.Ranges, B.Ranges) && Equals<Cmp>(A.Structs, B.Structs) && Equals<Cmp>(A.Strings, B.Strings);
}

struct FIntAlias
{
	int X;
	bool operator==(const FIntAlias&) const = default;
};

struct FSame1
{
	int X = 1;
	bool operator==(const FSame1&) const = default;
};

struct FSame2
{ 
	int Unused;
	int X = 2;
	bool operator==(const FSame2& O) const { return X == O.X; };
};


PP_REFLECT_STRUCT(PlainProps::UE::Test, FIntAlias, void, X);
PP_REFLECT_STRUCT(PlainProps::UE::Test, FSame1, void, X);
PP_REFLECT_STRUCT(PlainProps::UE::Test, FSame2, void, X);

} namespace PlainProps {

template <> struct TTypename<PlainProps::UE::Test::FIntAlias>
{
	inline static constexpr std::string_view DeclName = "FInt";
	inline static constexpr std::string_view BindName = "IntAlias";
};
template <> struct TTypename<PlainProps::UE::Test::FSame1>
{
	inline static constexpr std::string_view DeclName = "Same";
	inline static constexpr std::string_view BindName = "Same1";
};
template <> struct TTypename<PlainProps::UE::Test::FSame2>
{
	inline static constexpr std::string_view DeclName = "Same";
	inline static constexpr std::string_view BindName = "Same2";
};

} namespace PlainProps::UE::Test {

struct FTypeErasure
{
	FSame1 A;
	FSame2 B;
	FIntAlias C;
	TPair<FString, TArray<char8_t>> D;
	TPair<TArray<char>, TArray<char, TInlineAllocator<8>>> E;
	bool operator==(const FTypeErasure&) const = default;
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FTypeErasure, void, A, B, C, D, E); 

//////////////////////////////////////////////////////////////////////////

struct FUniquePtrs
{
	TUniquePtr<bool> Bit;
	TUniquePtr<FInt> Struct;
	TUniquePtr<TUniquePtr<int>> IntPtr;
	TArray<TUniquePtr<double>> Doubles;
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FUniquePtrs, void, Bit, Struct, IntPtr, Doubles);

template<typename T>
bool SameValue(const TUniquePtr<T>& A, const TUniquePtr<T>& B)
{
	return !A == !B && (!A || *A == *B); 
}

static bool operator==(const FUniquePtrs& A, const FUniquePtrs& B) 
{ 
	return	SameValue(A.Bit, B.Bit) &&
			SameValue(A.Struct, B.Struct) &&
			!A.IntPtr == !B.IntPtr && (!A.IntPtr || SameValue(*A.IntPtr, *B.IntPtr)) && 
			Algo::Compare(A.Doubles, B.Doubles, [](auto& X, auto& Y) { return SameValue(X, Y); });
}

template<typename T>
TUniquePtr<T> MakeOne(T&& Value)
{
	return MakeUnique<T>(MoveTemp(Value));
}

template<typename T>
TArray<TUniquePtr<T>> MakeTwo(T&& A, T&& B)
{
	TArray<TUniquePtr<T>> Out;
	Out.Add(MakeOne(MoveTemp(A)));
	Out.Add(MakeOne(MoveTemp(B)));
	return Out;
}

//////////////////////////////////////////////////////////////////////////

struct FNDCIntrusive : FNDC
{
	FNDCIntrusive() : FNDC(-1) {}
	explicit FNDCIntrusive(FIntrusiveUnsetOptionalState) : FNDC(-1) {}
	explicit FNDCIntrusive(int I) : FNDC(I) {}
	friend bool operator==(FNDCIntrusive, FNDCIntrusive) = default;
	bool operator==(FIntrusiveUnsetOptionalState) const { return X == -1;}
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FNDCIntrusive, void, X);

struct FOpts
{
	TOptional<bool> Bit;
	TOptional<FNDC> NDC;
	TOptional<FNDCIntrusive> NDCI;

	friend bool operator==(const FOpts&, const FOpts&) = default;
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FOpts, void, Bit, NDC, NDCI);

//////////////////////////////////////////////////////////////////////////

struct FDelta
{
	bool		A = true;
	float		B = 1.0;
	FInt		C = { 2 };
	TArray<int> D;
	FString		E = "!";

	friend bool operator==(const FDelta& A, const FDelta& B) = default;
};
PP_REFLECT_STRUCT(PlainProps::UE::Test, FDelta, void, A, B, C, D, E);

//////////////////////////////////////////////////////////////////////////
//
//struct FObject
//{
//	virtual ~FObject() {}
//	char Rtti = '\0';
//	int Id = 0;
//};
//
//struct FObjectReferenceBinding : ICustomBinding
//{
//	using Type = FObject*;
//
//	static TConstArrayView<FMemberId> GetMemberIds()
//	{
//		static FMemberId Ids[] = {Ids::IndexMember("Type"), Ids::IndexMember("Id")};
//		return MakeArrayView(Ids, 2);
//	}
//
//	virtual void SaveStruct(FMemberBuilder& Dst, const void* Src, const void*, const FSaveContext&) const override
//	{
//		if (const FObject* Object = reinterpret_cast<const FObject*>(Src))
//		{
//			Dst.AddLeaf(GetMemberIds()[0], Object->Rtti);
//			Dst.AddLeaf(GetMemberIds()[1], Object->Id);
//		}
//	}
//
//	virtual void LoadStruct(void* Dst, FStructView Src, ECustomLoadMethod, const FLoadBatch&) const override
//	{
//		FMemberReader Members(Src);
//		check(Members.PeekName() == GetMemberIds()[0]);
//		char Rtti = static_cast<char>(Members.GrabLeaf().AsChar8());
//		check(Members.PeekName() == GetMemberIds()[1]);
//		int Id = Members.GrabLeaf().AsS32();
//		check(!Members.HasMore());
//
//	}
//}
//
//PP_REFLECT_STRUCT(PlainProps::UE::Test, FObject, void, Rtti, Sibling);
//
//struct FObjectX : public FObject
//{
//	FObjectX() { Rtti = 'x'; }
//	FObject* Sibling = nullptr;
//};
//PP_REFLECT_STRUCT(PlainProps::UE::Test, FObjectX, FObject, X);
//
//struct FObjectY : public FObject
//{
//	FObjectY() { Rtti = 'y'; }
//	FObject* Sibling = nullptr;
//};
//PP_REFLECT_STRUCT(PlainProps::UE::Test, FObjectY, FObject, X);
//
//struct FOwner
//{
//	TArray<TUniquePtr<FObject>> Objects;
//};
//PP_REFLECT_STRUCT(PlainProps::UE::Test, FOwner, void, Objects);

//////////////////////////////////////////////////////////////////////////

template<typename T>
TArray<T> MakeArray(const T* Str)
{
	return TArray<T>(Str, TCString<T>::Strlen(Str));
}

template<int N, typename T>
TArray<T, TInlineAllocator<N>> MakeInlArray(const T* Str)
{
	return TArray<T, TInlineAllocator<N>>(Str, TCString<T>::Strlen(Str));
}

TEST_CASE_NAMED(FPlainPropsUeCoreTest, "System::Core::Serialization::PlainProps::UE::Core", "[Core][PlainProps][SmokeFilter]")
{
	SECTION("Basic")
	{
		TScopedDefaultStructBinding<FInt> Int;
		Run([](FBatchSaver& Batch)
			{
				Batch.Save(FInt{1234});
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Batch.Load<FInt>().X == 1234);
			});
	}
	
	SECTION("Enum")
	{
		TScopedEnumDeclaration<EFlat1, EEnumMode::Flat> Flat1;
		TScopedEnumDeclaration<EFlat2, EEnumMode::Flat> Flat2;
		TScopedEnumDeclaration<EFlag1, EEnumMode::Flag> Flag1;
		TScopedEnumDeclaration<EFlag2, EEnumMode::Flag> Flag2;
		TScopedDefaultStructBinding<FEnums> Int;
		Run([](FBatchSaver& Batch)
			{
				Batch.Save(FEnums{EFlat1::A, EFlat2::A, EFlag1::A, EFlag2::A});
				Batch.Save(FEnums{EFlat1::A, EFlat2::A, EFlag1::B, EFlag2::B});
				Batch.Save(FEnums{EFlat1::B, EFlat2::B, EFlag1::A, EFlag2::A});
				Batch.Save(FEnums{EFlat1::B, EFlat2::B, EFlag1::B, EFlag2::B});
				Batch.Save(FEnums{EFlat1::B, EFlat2::B, EFlag1::AB, EFlag2::AB});
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Batch.Load<FEnums>() == FEnums{EFlat1::A, EFlat2::A, EFlag1::A, EFlag2::A});
				CHECK(Batch.Load<FEnums>() == FEnums{EFlat1::A, EFlat2::A, EFlag1::B, EFlag2::B});
				CHECK(Batch.Load<FEnums>() == FEnums{EFlat1::B, EFlat2::B, EFlag1::A, EFlag2::A});
				CHECK(Batch.Load<FEnums>() == FEnums{EFlat1::B, EFlat2::B, EFlag1::B, EFlag2::B});
				CHECK(Batch.Load<FEnums>() == FEnums{EFlat1::B, EFlat2::B, EFlag1::AB, EFlag2::AB});
			});
	}

	SECTION("TArray")
	{
		TScopedDefaultStructBinding<FLeafArrays> LeafArrays;
		Run([](FBatchSaver& Batch)
			{
				Batch.Save(FLeafArrays{{}, {}});
				Batch.Save(FLeafArrays{{false}, {1, 2}});
				Batch.Save(FLeafArrays{{true, false}, {3, 4, 5}});
				Batch.Save(FLeafArrays{{true,true,true,true,true,true,true,true,false,true}});
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Batch.Load<FLeafArrays>() == FLeafArrays{{}, {}});
				CHECK(Batch.Load<FLeafArrays>() == FLeafArrays{{false}, {1, 2}});
				CHECK(Batch.Load<FLeafArrays>() == FLeafArrays{{true, false}, {3, 4, 5}});
				CHECK(Batch.Load<FLeafArrays>() == FLeafArrays{{true,true,true,true,true,true,true,true,false,true}});
			});
	}

	SECTION("Nesting")
	{
		TScopedEnumDeclaration<EFlat1, EEnumMode::Flat> Flat1;
		TScopedDefaultStructBinding<FLeafArrays> LeafArrays;
		TScopedDefaultStructBinding<FComplexArrays> ComplexArrays;
		Run([](FBatchSaver& Batch)
			{
				Batch.Save(FComplexArrays{});
				Batch.Save(FComplexArrays{{'a', 'b'}, {EFlat1::A}, {{}, {{true}, {2}}}, {{EFlat1::B}, {}} });
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Batch.Load<FComplexArrays>() == FComplexArrays{});
				CHECK(Batch.Load<FComplexArrays>() == FComplexArrays{{'a', 'b'}, {EFlat1::A}, {{}, {{true}, {2}}}, {{EFlat1::B}, {}} });
			});
	}

	SECTION("TUniquePtr")
	{
		TScopedDefaultStructBinding<FInt> Int;
		TScopedDefaultStructBinding<FUniquePtrs> UniquePtrs;
		Run([](FBatchSaver& Batch)
			{
				Batch.Save(FUniquePtrs{});
				Batch.Save(FUniquePtrs{MakeOne(true), MakeOne(FInt{3}), MakeOne(MakeOne(2)), MakeTwo(1.0, 2.0)});
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Batch.Load<FUniquePtrs>() == FUniquePtrs{});
				CHECK(Batch.Load<FUniquePtrs>() == FUniquePtrs{MakeOne(true), MakeOne(FInt{3}), MakeOne(MakeOne(2)), MakeTwo(1.0, 2.0)});
			});
	}

	SECTION("TOptional")
	{
		TScopedDefaultStructBinding<FNDC> NDC;
		TScopedDefaultStructBinding<FNDCIntrusive> NDCI;
		TScopedDefaultStructBinding<FOpts> Opts;
		Run([](FBatchSaver& Batch)
			{
				Batch.Save(FOpts{});
				Batch.Save(FOpts{{true}, {FNDC{2}}, {FNDCIntrusive{3}}});
				Batch.Save(FOpts{{true}, {FNDC{2}}, {FNDCIntrusive{3}}});
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Batch.Load<FOpts>() == FOpts{});
				CHECK(Batch.Load<FOpts>() == FOpts{{true}, {FNDC{2}}, {FNDCIntrusive{3}}});
				CHECK(Batch.Load(FOpts{{false}, {FNDC{0}}, {FNDCIntrusive{1}}}) == FOpts{{true}, {FNDC{2}}, {FNDCIntrusive{3}}});
			});
	}

	SECTION("FName")
	{
		TScopedDefaultStructBinding<FNames> Names;
		Run([](FBatchSaver& Batch)
			{
				Batch.Save(FNames{ FName("A"), {FName("Y"), FName("A")} });
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Batch.Load<FNames>() == FNames{ FName("A"), {FName("Y"), FName("A")}});
			});
	}

	SECTION("FString")
	{
		TScopedDefaultStructBinding<FStr> Str;
		Run([](FBatchSaver& Batch)
			{
				Batch.Save(FStr{});
				Batch.Save(FStr{"ABC"});
				if constexpr (sizeof(TCHAR) > 1)
				{
					Batch.Save(FStr{TEXT("\x7FF")});
					Batch.Save(FStr{TEXT("\x3300")});
					Batch.Save(FStr{TEXT("\xFE30")});
					Batch.Save(FStr{TEXT("\xD83D\xDC69")});
				}
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Batch.Load<FStr>().S.IsEmpty());
				CHECK(Batch.Load<FStr>().S == "ABC");
				if constexpr (sizeof(TCHAR) > 1)
				{
					CHECK(Batch.Load<FStr>().S == TEXT("\x7FF"));
					CHECK(Batch.Load<FStr>().S == TEXT("\x3300"));
					CHECK(Batch.Load<FStr>().S == TEXT("\xFE30"));
					CHECK(Batch.Load<FStr>().S == TEXT("\xD83D\xDC69"));
				}
			});	
	}

	SECTION("TypeErasure")
	{
		TScopedDefaultStructBinding<FSame1> Same1;
		TScopedDefaultStructBinding<FSame2> Same2;	
		TScopedDefaultStructBinding<FIntAlias> IntAlias;
		TScopedDefaultStructBinding<TPair<FString, TArray<char8_t>>> X;
		TScopedDefaultStructBinding<TPair<TArray<char>, TArray<char, TInlineAllocator<8>>>> Y;
		TScopedDefaultStructBinding<FTypeErasure> TypeErasure;

		Run([](FBatchSaver& Batch)
			{
				Batch.Save(FTypeErasure{});
				Batch.Save(FTypeErasure{{10}, {0,20}, {30}, {"a", TArray<char8_t>({u8'b'})}, {MakeArray("c"), MakeInlArray<8>("d")}});
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Batch.Load<FTypeErasure>() == FTypeErasure{});
				CHECK(Batch.Load<FTypeErasure>() == FTypeErasure{FTypeErasure{{10}, {0,20}, {30}, {"a", TArray<char8_t>({u8'b'})}, {MakeArray("c"), MakeInlArray<8>("d")}}});
			});
	}

	SECTION("TSet")
	{
		TScopedDefaultStructBinding<FInt> Int;
		TScopedDefaultStructBinding<FSets> Sets;
		Run([](FBatchSaver& Batch)
			{
				Batch.Save(FSets{{'H','i'}, {{uint8(10)}, {}}, {{123}}});
				
				// Test order preservation
				Batch.Save(FSets{{'a','b'}});
				Batch.Save(FSets{{'b','a'}});

				// Test non-compact set
				FSets Sparse = FSets{{'w','z','a','p','?','!'}};
				Sparse.Leaves.Remove('w');
				Sparse.Leaves.Remove('p');
				Sparse.Leaves.Remove('!');
				Batch.Save(Sparse);
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Same<ECompare::Order>(Batch.Load<FSets>(), FSets{{'H','i'}, {{uint8(10)}, {}}, {{123}}}));
				CHECK(!Same<ECompare::Order>(FSets{{'a','b'}}, FSets{{'b','a'}}));
				CHECK(Same<ECompare::Order>(Batch.Load<FSets>(), FSets{{'a','b'}}));
				CHECK(Same<ECompare::Order>(Batch.Load<FSets>(), FSets{{'b','a'}}));
				CHECK(Same<ECompare::Order>(Batch.Load<FSets>(), FSets{{'z','a','?'}}));
			});
	}

	SECTION("TMap")
	{
		TScopedDefaultStructBinding<FInt> Int;
		TScopedDefaultStructBinding<FNDC> NDC;
		TScopedDefaultStructBinding<FMaps> Maps;
		// Todo: Recursive auto-bind mechanism?
		TScopedDefaultStructBinding<TPair<bool, bool>> BoolBoolPair;
		TScopedDefaultStructBinding<TPair<int, TArray<char>>> IntStringPair;
		TScopedDefaultStructBinding<TPair<FInt, FNDC>> IntNDCPair;
		TScopedDefaultStructBinding<TPair<FString, FString>> StrStrPair;
		
		Run([](FBatchSaver& Batch)
			{
				TPair<FString, FString> abc = {"a", "bc"};
				Batch.Save(FMaps{});
				Batch.Save(FMaps{{{true, true}, {false, false}}, {{5, {'h', 'i'}}}, {{{7}, FNDC{8}}}, {{"a", "bc"}}});
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Same<ECompare::Order>(Batch.Load<FMaps>(), FMaps{}));
				CHECK(Same<ECompare::Order>(Batch.Load<FMaps>(), FMaps{{{true, true}, {false, false}}, {{5, {'h', 'i'}}}, {{{7}, FNDC{8}}}, {{"a", "bc"}}}));
			});
	}

	SECTION("Delta")
	{
		TScopedDefaultStructBinding<FInt> Int;
		TScopedDefaultStructBinding<FDelta> Delta;
		Run([](FBatchSaver& Batch)
			{
				FDelta Zero = {false, 0, {}, {}, {}};
				CHECK(!Batch.SaveDelta(FInt{123},FInt{123}));
				CHECK(!Batch.SaveDelta(FDelta{},FDelta{}));
				CHECK(!Batch.SaveDelta(Zero, Zero));
					
				Batch.SaveDelta({}, Zero);
				Batch.SaveDelta(Zero, {});
				Batch.SaveDelta(FDelta{.B = 123}, {});
				Batch.SaveDelta(FDelta{.C = {321}}, {});
				Batch.SaveDelta(FDelta{.D = {0}}, {});
				Batch.SaveDelta(FDelta{.E = "!!"}, {});
			}, 
			[](FBatchLoader& Batch)
			{
				const FDelta Zero = {false, 0, {}, {}, {}};
				CHECK(Batch.Load(Zero) == FDelta{});
				CHECK(Batch.Load<FDelta>() == Zero);
				CHECK(Batch.Load<FDelta>() == FDelta{.B = 123});
				CHECK(Batch.Load<FDelta>() == FDelta{.C = {321}});
				CHECK(Batch.Load<FDelta>() == FDelta{.D = {0}});
				CHECK(Batch.Load<FDelta>() == FDelta{.E = "!!"});
			});
	}

	SECTION("TSetDelta")
	{
		TScopedDefaultStructBinding<FInt> Int;
		TScopedStructBinding<FSets, FDeltaRuntime> Sets;
		Run([](FBatchSaver& Batch)
			{
				Batch.Save(FSets{});
				Batch.Save(FSets{{'l'}, {{1}}, {{2}}, {"s"}});
				const FSets Default = {{'a'}, {{1}}, {{1}}, {"a"}};
				CHECK(!Batch.SaveDelta(FSets{}, FSets{}));
				CHECK(Batch.SaveDelta(Default, FSets{}));
				CHECK(Batch.SaveDelta(FSets{}, Default)); // Wipe
				CHECK(!Batch.SaveDelta(Default, Default));
				CHECK(Batch.SaveDelta(FSets{{'a'}, {{0,1,2}}, {{2}}, {}}, Default)); // Mixed changes
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Same<ECompare::Content>(Batch.Load<FSets>(), FSets{}));
				CHECK(Same<ECompare::Content>(Batch.Load<FSets>(), FSets{{'l'}, {{1}}, {{2}}, {"s"}}));
				
				const FSets Default = {{'a'}, {{1}}, {{1}}, {"a"}};
				CHECK(Same<ECompare::Content>(Batch.Load<FSets>(), Default));
				CHECK(Same<ECompare::Content>(Batch.Load(Default), FSets{})); // Wipe
				CHECK(Same<ECompare::Content>(Batch.Load(Default), FSets{{'a'}, {{0,1,2}}, {{2}}, {}})); // Mixed changes
			},
			GDeltaCustoms);
	}

	SECTION("TMapDelta")
	{
		TScopedDefaultStructBinding<FInt> Int;
		TScopedDefaultStructBinding<FNDC> NDC;
		// Todo: Recursive auto-bind mechanism?
		TScopedDefaultStructBinding<TPair<bool, bool>> BoolBoolPair;
		TScopedDefaultStructBinding<TPair<int, TArray<char>>> IntStringPair;
		TScopedDefaultStructBinding<TPair<FInt, FNDC>> IntNDCPair;
		TScopedDefaultStructBinding<TPair<FString, FString>> StrStrPair;
		TScopedStructBinding<FMaps, FDeltaRuntime> Maps;

		Run([](FBatchSaver& Batch)
			{
				const FMaps Default = {{{true,true}}, {{1, {'a'}}},	{{{2}, FNDC{3}}},	{{"hi", "lo"}}};
				const FMaps Changes = {{},	{{0,{'a'}}, {2,{'a'}}},	{{{2}, FNDC{4}}},	{{"hi", "hi"}}};
				CHECK(!Batch.SaveDelta(FMaps{}, FMaps{}));
				CHECK(Batch.SaveDelta(Default, FMaps{}));
				CHECK(Batch.SaveDelta(FMaps{}, Default)); // Wipe defaults
				CHECK(!Batch.SaveDelta(Default, Default));
				CHECK(Batch.SaveDelta(Changes, Default));
			}, 
			[](FBatchLoader& Batch)
			{
				const FMaps Default = {{{true,true}}, {{1, {'a'}}},	{{{2}, FNDC{3}}},	{{"hi", "lo"}}};
				const FMaps Changes = {{},	{{0,{'a'}}, {2,{'a'}}},	{{{2}, FNDC{4}}},	{{"hi", "hi"}}};
				CHECK(Same<ECompare::Content>(Batch.Load<FMaps>(), Default));
				CHECK(Same<ECompare::Content>(Batch.Load<FMaps>(), FMaps{})); // Wipe defaults
				CHECK(Same<ECompare::Content>(Batch.Load(Default), Changes));
			},
			GDeltaCustoms);
	}

	SECTION("Transform")
	{
		TScopedDefaultStructBinding<FVector> Vector;
		TScopedDefaultStructBinding<FQuat> Quat;
		TScopedDefaultStructBinding<FTransform> Transform;

		Run([](FBatchSaver& Batch)
			{
				CHECK(!Batch.SaveDelta(FTransform(),FTransform()));
				CHECK(!Batch.SaveDelta(FTransform(FVector::UnitY()), FTransform(FVector::UnitY())));

				Batch.Save(FTransform());

				// This should only save translation
				Batch.SaveDelta(FTransform(FVector::UnitY()), FTransform());
			}, 
			[](FBatchLoader& Batch)
			{
				CHECK(Batch.Load<FTransform>().Equals(FTransform(), 0.0));

				FTransform TranslateY(				FQuat(1, 2, 3, 4), FVector(5, 5, 5), FVector(6, 7, 8));
				Batch.LoadInto(TranslateY);
				CHECK(TranslateY.Equals(FTransform(	FQuat(1, 2, 3, 4), FVector::UnitY(), FVector(6, 7, 8)), 0.0));
			});
	}

	SECTION("Reference")
	{}
}

} // namespace PlainProps::UE::Test

#endif // WITH_TESTS

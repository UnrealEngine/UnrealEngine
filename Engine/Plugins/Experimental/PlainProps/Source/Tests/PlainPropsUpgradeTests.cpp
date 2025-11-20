// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS
#include "PlainPropsCtti.h"
#include "PlainPropsIndex.h"
#include "PlainPropsInternalBind.h"
#include "PlainPropsInternalBuild.h"
#include "PlainPropsInternalDiff.h"
#include "PlainPropsInternalFormat.h"
#include "PlainPropsInternalRead.h"
#include "PlainPropsInternalTest.h"
#include "PlainPropsDiff.h"
#include "PlainPropsBuild.h"
#include "PlainPropsBuildSchema.h"
#include "PlainPropsLoad.h"
#include "PlainPropsRead.h"
#include "PlainPropsSave.h"
#include "PlainPropsUpgrade.h"
#include "PlainPropsVisualize.h"
#include "PlainPropsUeCoreBindings.h"
#include "PlainPropsWrite.h"
#include "Containers/AnsiString.h"
#include "Containers/Map.h"
#include "Templates/UnrealTemplate.h"
#include "Tests/TestHarnessAdapter.h"

namespace PlainProps::Upgrade::Test
{

static TIdIndexer<FAnsiString>	GIds;
static FDebugIds				GDebug(GIds);
static FEnumDeclarations		GEnums(GDebug);
static FSchemaBindings			GSchemas(GDebug);
static FCustomBindingsBottom	GCustoms(GDebug);
static FCustomBindingsOverlay	GDeltaCustoms(GCustoms);
static FBindDeclarations		GDeltaDeclarations(GEnums, GDeltaCustoms, GSchemas);
static FHistory*				GHistory;
static FScratchAllocator*		GScratch;

struct FFixture
{
	FFixture() : History(MakeHistory(GDeltaDeclarations, GIds)), Vis(GIds, "AnsiStr")
	{
		GHistory = &*History;
		GScratch = &Scratch;
	}

	~FFixture()
	{
		GHistory = nullptr;
		GScratch = nullptr;
	}
	
	FHistoryPtr	History;
	FScratchAllocator Scratch;
	DbgVis::FIdScope Vis;
};

struct FRuntimeIds
{
	static FNameId				IndexName(FAnsiStringView Name)		{ return GIds.MakeName(Name); }
	static FMemberId			IndexMember(FAnsiStringView Name)	{ return GIds.NameMember(Name); }
	static FConcreteTypenameId	IndexTypename(FAnsiStringView Name)	{ return GIds.NameType(Name); }
	static FFlatScopeId			IndexScope(FAnsiStringView Name)	{ return GIds.NameScope(Name); }
	static FEnumId				IndexEnum(FType Type)				{ return GIds.IndexEnum(Type); }
	static FStructId			IndexStruct(FType Type)				{ return GIds.IndexStruct(Type); }
	static FIdIndexerBase&		GetIndexer()						{ return GIds; }
};

struct FDefaultRuntime
{
	using Ids = FRuntimeIds;
	template<class T> using CustomBindings = TCustomBind<T>;

	static FEnumDeclarations&		GetEnums()			{ return GEnums; }
	static FSchemaBindings&			GetSchemas()		{ return GSchemas; }
	static FCustomBindings&			GetCustoms()		{ return GCustoms; }
};

struct FDeltaRuntime : FDefaultRuntime
{
	template<class T> using CustomBindings = TCustomDeltaBind<T>;

	static FCustomBindings&			GetCustoms()		{ return GDeltaCustoms; }
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Temporarily bind obsolete test type to save it
struct ITempBinding { virtual ~ITempBinding() {} };

template<class T>
struct TTempBinding : ITempBinding, TScopedStructBinding<T, FDefaultRuntime> {};

using FTempBindingPtr = TUniquePtr<ITempBinding>;

inline constexpr uint32 TestMagics[] = { 0xFEEDF00D, 0xABCD1234, 0xDADADAAA, 0x99887766, 0xF0F1F2F3 };

class FBatchSaver
{
public:
	FBatchSaver(FScratchAllocator& InScratch) : Scratch(InScratch), Types(GEnums, GCustoms, GSchemas) {}

	template<class T>
	void						Save(T&& Object) 
	{
		FDualStructId Id = IndexStructDualId<FRuntimeIds, TTypename<std::remove_reference_t<T>>>();
		BindObsolete<T>(Id);
		Roots.Emplace(FDeclId(Id), SaveStruct(&Object, Id, {{GSchemas, GCustoms}, {Scratch}}));
	}

	void						SetRoots(TArray<FUpgradedInstance>&& In) { Roots = In; }
	TArray64<uint8>				Write() const;

private:
	TArray<FUpgradedInstance>	Roots;
	FScratchAllocator&			Scratch;
	const FBindDeclarations		Types;
	TArray<FTempBindingPtr>		Obsoletes;

	template<typename T>
	void BindObsolete(FDualStructId Id)
	{
		if (!Types.Find(Id))
		{
			Obsoletes.Emplace(new TTempBinding<T>);
		}
	}
};

TArray64<uint8> FBatchSaver::Write() const
{
	// Build partial schemas
	FSchemasBuilder SchemaBuilders(GIds, Types, Scratch, ESchemaFormat::InMemoryNames);
	for (FUpgradedInstance Root : Roots)
	{
		SchemaBuilders.NoteStructAndMembers(Root.Type, *Root.Value);
	}
	FBuiltSchemas Schemas = SchemaBuilders.Build(); 

	// Filter out declared but unused names and ids
	FWriter Writer(GIds, Types, Schemas, ESchemaFormat::InMemoryNames);

	// Write schemas
	TArray64<uint8> Out;
	TArray64<uint8> Tmp;
	WriteInt(Out, TestMagics[1]);
	Writer.WriteSchemas(/* Out */ Tmp);
	WriteAlignmentPadding<uint32>(Out);
	WriteInt(Out, IntCastChecked<uint32>(Tmp.Num()));
	WriteArray(Out, Tmp);
	Tmp.Reset();

	// Write roots
	WriteInt(Out, TestMagics[2]);
	for (FUpgradedInstance Root : Roots)
	{
		WriteInt(/* out */ Tmp, TestMagics[3]);
		WriteInt(/* out */ Tmp, Writer.GetWriteId(Root.Type).Get().Idx);
		Writer.WriteMembers(/* out */ Tmp, Root.Type, *Root.Value);
		WriteSkippableSlice(Out, Tmp);
		Tmp.Reset();
	}

	// Write object terminator
	WriteSkippableSlice(Out, TConstArrayView64<uint8>());
	WriteInt(Out, TestMagics[4]);
		
	return Out;
}

////////////////////////////////////////////////////////////////////////////////////////////////

class FBatchLoader
{
public:
	FBatchLoader(FMemoryView Data)
	{
		// Read schemas
		FByteReader It(Data);
		CHECK(It.Grab<uint32>() == TestMagics[1]);
		It.SkipAlignmentPadding<uint32>();
		uint32 SchemasSize = It.Grab<uint32>();
		FMemoryView SchemasView = It.GrabSlice(SchemasSize);
		Schemas = ValidateSchemas(SchemasView);
		FSchemaBatchId Batch = MountReadSchemas(Schemas);
		CHECK(It.Grab<uint32>() == TestMagics[2]);
		
		// Read roots
		while (uint64 NumBytes = It.GrabVarIntU())
		{	
			FByteReader RootIt(It.GrabSlice(NumBytes));
			CHECK(RootIt.Grab<uint32>() == TestMagics[3]);
			FStructSchemaId Schema = { RootIt.Grab<uint32>() };
			Roots.Add({ { Schema, Batch }, RootIt });
		}
		
		CHECK(It.Grab<uint32>() == TestMagics[4]);
		check(!Roots.IsEmpty());

		// Finally create load plans
		RuntimeIds = { IndexAllRuntimeIds(*Schemas, GIds) };
		TConstArrayView<FStructId> StructIds = FInnerIds{RuntimeIds}.GetStructIds(Schemas->NumStructSchemas);
		Plans = CreateLoadPlans(Batch, GCustoms, GSchemas, StructIds, ESchemaFormat::InMemoryNames);
	}

	~FBatchLoader()
	{
		UnmountReadSchemas(Roots[0].Schema.Batch);
	}
	
	const FSchemaBatch&					GetSchemas() const			{ return *Schemas; }
	TConstArrayView<FInnerId>			GetRuntimeIds() const		{ return RuntimeIds; }
	TConstArrayView<FStructView>		GetRoots() const			{ return Roots;	}

	template<class T>
	T Load(int32 Idx) const
	{
		T Out;
		LoadStruct(&Out, Roots[Idx].Values, Roots[Idx].Schema.Id, *Plans);
		return MoveTemp(Out);
	}

private:
	const FSchemaBatch*			Schemas = nullptr;
	TArray<FStructView>			Roots;
	TArray<FInnerId>			RuntimeIds;
	FLoadBatchPtr				Plans;
};

////////////////////////////////////////////////////////////////////////////////////////////////


static void Run(void (*SaveOld)(FBatchSaver&), void (*TestNew)(FBatchLoader&))
{
	// Generate old data
	TArray64<uint8> OldData;
	{
		FScratchAllocator Scratch;
		FBatchSaver OldBatch(Scratch);
		SaveOld(OldBatch);
		OldData = OldBatch.Write();
	}

	TArray64<uint8> NewData;
	{
		// Mount old schemas
		FBatchLoader OldBatch(MakeMemoryView(OldData));

		// Upgrade old instances
		FBatchUpgrader Upgrader(OldBatch.GetSchemas(), OldBatch.GetRuntimeIds(), GIds);
		FBindDeclarations Declarations(GEnums, GCustoms, GSchemas);
		CHECK(!Upgrader.MatchSchemas(Declarations));
		FScratchAllocator Scratch;
		TArray<FUpgradedInstance> NewRoots = Upgrader.Upgrade(OldBatch.GetRoots(), *GHistory, Scratch);

		// Write new schemas and instances
		FBatchSaver NewBatch(Scratch);
		NewBatch.SetRoots(MoveTemp(NewRoots));
		NewData = NewBatch.Write();
	}
	
	// Test new data
	FBatchLoader NewBatch(MakeMemoryView(NewData));
	TestNew(NewBatch);
}

////////////////////////////////////////////////////////////////////////////////////////////////

// Tests that everything was read
struct FTestMemberReader : public FMemberReader
{
	using FMemberReader::FMemberReader;
	
	~FTestMemberReader()
	{
		CHECK(MemberIdx == NumMembers); // Must read all members
		CHECK(RangeTypeIdx == NumRangeTypes); // Must read all ranges
#if DO_CHECK
		CHECK(InnerSchemaIdx == NumInnerSchemas); // Must read all schema ids
#endif
	}
};

template<typename OutType, typename InType>
TArray<OutType> MakeArray(const InType& Items)
{
	TArray<OutType> Out;
	Out.Reserve(IntCastChecked<int32>(Items.Num()));
	for (const auto& Item : Items)
	{
		Out.Emplace(Item);
	}
	return Out;
}

////////////////////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////

// No ordering impact - only helps compile out old upgraders
enum ERelease { R0, R1, R2, R3 };

enum class ERename0 : uint8 {Same, OldA, OldB1, OldB2};
enum class ERename : uint8 {Same, NewA, NewB};
enum class EFlagify : uint8 {A, B};
enum class EFlatten : uint8 {None, A, B, AB};
PP_REFLECT_ENUM(PlainProps::Upgrade::Test, ERename0, Same, OldA, OldB1, OldB2);
PP_REFLECT_ENUM(PlainProps::Upgrade::Test, ERename, Same, NewA, NewB);
PP_REFLECT_ENUM(PlainProps::Upgrade::Test, EFlagify, A, B);
PP_REFLECT_ENUM(PlainProps::Upgrade::Test, EFlatten, A, B, AB);
//
//template<> PlainProps::Upgrade::Chronicle<ERename>(FHistory& Out)
//{
//	FEnumChronicle Rename(Out, "", "ERename");
//
//	//Rename<R0>.Rename("OldA", "NewA");
//	//Rename<R0>.Rename("OldB1", "NewB");
//	//Rename<R0>.Rename("OldB2", "NewB");
//}
//
//template<> PlainProps::Upgrade::Chronicle<EFlagify>(FHistory& Out)
//{
//	FEnumChronicle Flagify(Out, "", "EFlagify");
//	Flagify.Record<R0>([](FEnumChronicle& Out)
//		{
//			//Out.
//		});
//	//Flagify<R0>.Flagify("None", {});
//	//Flagify<R0>.Flagify("AB", {"A", "B"});
//}
//
//template<> PlainProps::Upgrade::Chronicle<EFlatten>(FHistory& Out)
//{
//	FEnumChronicle Flatten(Out, "", "EFlatten");
//	//Flatten<R0>.Flatten({}, "None");
//	//Flatten<R0>.Flatten({"A", "B"}, "AB");
//}

////////////////////////////////////////////////////////////////////////////////////////////////

enum class EFlag : uint8 {A = 8, B = 32};
PP_REFLECT_ENUM(PlainProps::Upgrade::Test, EFlag, A, B);

struct FPoint { float X, Y; };
PP_REFLECT_STRUCT(PlainProps::Upgrade::Test, FPoint, void, X, Y); 
inline bool operator==(FPoint A, FPoint B) { return A.X == B.X && A.Y == B.Y; }

struct FBasicOld
{
	uint32		Widen; // Could be handled automatically by loosen + fasten
	int32		Rename;
	uint16		Reorder; // Handled automatically by loosen + fasten
	double		Drop;
	double		Unchanged;
	bool		FlagA;
	bool		FlagB;
	float		PointX;
	float		PointY;
	FGuid		Guid; // Renamed to GuidRenamed to test struct renaming
};
PP_REFLECT_STRUCT(PlainProps::Upgrade::Test, FBasicOld, void, Widen, Rename, Reorder, Drop, Unchanged, FlagA, FlagB, PointX, PointY, Guid); 

struct FBasic
{
	uint64		Widen;
	uint16		Reorder;
	int32		Renamed;
	double		Unchanged;
	EFlag		Flags;
	FPoint		Point;
	uint64		GuidAB; // Todo: Switch to uint64 Guid[2] once static array support is built out
	uint64		GuidCD;

	bool operator==(const FBasic&) const = default;
};
PP_REFLECT_STRUCT(PlainProps::Upgrade::Test, FBasic, void, Widen, Reorder, Renamed, Unchanged, Flags, Point, GuidAB, GuidCD);


// Sugar-free API
void Record(TChroniclesOf<FBasic> Out)
{
	FChronicler BasicOld(Out, "PlainProps::Upgrade::Test", "FBasicOld");

	BasicOld.In<R1>([](IOps& Out)
	{	
		Out.Add({"Widen"_U32}, {"Widen"_U64}, [](FIns In, FOuts Out, FContext Ctx)
			{
				Out[0].U64() = In[0].U32();
			});
		
		Out.Add({"Rename"_S32}, {"Renamed"_S32}, [](FIns In, FOuts Out, FContext Ctx) 
			{ 
				Out[0].S32() = In[0].S32();
			});

		Out.Add({"Drop"_F64}, {}, [](FIns, FOuts, FContext) {});
		
		// Partial declaration of the members / enumerators that will be accessed
		// Note a chronicle might need multiple declarations for a type if it changed during chronicle
		FEnumFlagNames AB = Out.NameFlags({"PlainProps::Upgrade::Test", "EFlag"}, {"A", "B"});

		// Executed last if only FlagA or FlagB was sparsely saved
		Out.Add({~"FlagA"_B1, ~"FlagB"_B1}, {"Flags"_Enum(AB)}, [](FIns In, FOuts Out, FContext)
			{
				FOutEnumFlags& Flags = Out[0].EnumFlags();
				Flags[/* A */ 0] = In[/* FlagA */ 0].OptBool();
				Flags[/* B */ 1] = In[/* FlagB */ 1].OptBool();
			});
	});
	
	FChronicler Basic(Out, "PlainProps::Upgrade::Test", "FBasic");
	BasicOld.Rename<R1>(Basic.GetName());
	Basic.In<R1>([](IOps& Out)
	{
		// Partial declaration of the members / enumerators that will be accessed
		// Note a chronicle might need multiple declarations for a type if it changed during chronicle
		
		FStructMemberNames XY = Out.NameMembers({"PlainProps::Upgrade::Test", "FPoint"}, {"X"_F32, "Y"_F32});
		Out.Add({ ~"PointX"_F32, ~"PointY"_F32 }, { "Point"_Struct(XY) }, [](FIns In, FOuts Out, FContext)
			{
				TOuts<2> Point = Out[0].StructMembers<2>();
				Point[/* X */ 0].F32() = In[/* PointX */ 0].OptF32().Get(0.f);
				Point[/* Y */ 1].F32() = In[/* PointY */ 1].OptF32().Get(0.f);
			});
		
		FStructId GuidId = Out.NameStruct({/*"/Script/CoreUObject"*/ "", "Guid"});
		Out.Add({"Guid"_Struct(GuidId)}, {"GuidRenamed"_Struct(GuidId)}, [](FIns In, FOuts Out, FContext Ctx) 
			{ 
				Out[0].Struct() = In[0].Struct();
			});

		FStructMemberNames ABCD = Out.NameMembers(GuidId, {"A"_U32, "B"_U32, "C"_U32, "D"_U32});
		Out.Add({ "GuidRenamed"_Struct(ABCD) }, { "GuidAB"_U64, "GuidCD"_U64 }, [](FIns In, FOuts Out, FContext)
			{
				TIns<4> ABCD = In[0].StructMembers<4>();

				uint64 A = ABCD[0].U32();
				uint64 B = ABCD[1].U32();
				uint64 C = ABCD[2].U32();
				uint64 D = ABCD[3].U32();
				
				Out[/* GuidAB */ 0].U64() = (A << 32) | B;
				Out[/* GuidCD */ 1].U64() = (C << 32) | D;
			});
	});
}

// Sugar / template sorcery (up to a few members) for type-safety & usability
//void Record(TChroniclesOf<FBasic> Out)
//{
//	FChronicler BasicOld(Out, "PlainProps::Upgrade::Test", "FBasicOld");	
//	BasicOld.In<R1>([](IOps& Out)
//	{
//		Out.Convert<uint32>("Widen"_U64);
//		Out.Rename("Rename"_S32, "Renamed");
//		Out.Drop("Drop"_F64);
//
//		FEnumFlagNames Flag = Out.NameFlags({"PlainProps::Upgrade::Test", "EFlag"}, {"A", "B"});
//		Out.Enumify({~"FlagA"_B1, ~"FlagB"_B1}, "Flags"_Enum(Flag));
//	});
//	
//	FChronicler Basic(Out, "PlainProps::Upgrade::Test", "FBasic");
//	BasicOld.Rename<R1>(Basic.GetName());
//	Basic.In<R1>([](IOps& Out)
//	{
//		FStructMemberNames XY = Out.NameMembers({"PlainProps::Upgrade::Test", "FPoint"}, {"X"_F32, "Y"_F32});
//		Out.Structify({ ~"PointX"_F32, ~"PointY"_F32 }, "Point"_Struct(XY));
//		
//		FStructId GuidId = Out.NameStruct({/*"/Script/CoreUObject"*/ "", "Guid"});
//		Out.Rename("Guid"_Struct(GuidId), "GuidRenamed");
//
//		FStructMemberNames ABCD = Out.NameMembers(GuidId, {"A"_U32, "B"_U32, "C"_U32, "D"_U32});
//		Out.Destructify("GuidRenamed"_Struct(ABCD), { "GuidAB"_U64, "GuidCD"_U64 }, 
//			[](uint32 A, uint32 B, uint32 C, uint32 D, TOut<2, uint64> Out, FContext Ctx)
//			{
//				Out[/* GuidAB */ 0].U64() = (A << 32) | B;
//				Out[/* GuidCD */ 1].U64() = (C << 32) | D;
//			});
//	});
//}


// Sugar-free but with type-checked inputs
//
// Can type-check inputs and outputs too if we specify number of input params, i.e. AddTypechecked<4>
//
//void Record(TChroniclesOf<FBasic> Out)
//{
//	FChronicler BasicOld(Out, "PlainProps::Upgrade::Test", "FBasicOld");
//
//	BasicOld.In<R1>([](IOps& Out)
//	{	
//		Out.AddTypechecked({"Widen"_U32}, {"Widen"_U64}, [](uint32 Widen, FOuts Out, FContext Ctx)
//			{
//				Out[0].U64() = Widen;
//			});
//		
//		Out.AddTypechecked({"Rename"_S32}, {"Renamed"_S32}, [](int32 Rename, FOuts Out, FContext Ctx) 
//			{ 
//				Out[0].S32() = Rename;
//			});
//
//		Out.AddTypechecked({"Drop"_F64}, {}, [](double Drop, FOuts, FContext) {});
//		
//		FEnumFlagNames AB = Out.NameFlags({"PlainProps::Upgrade::Test", "EFlag"}, {"A", "B"});
//		Out.AddTypechecked({~"FlagA"_B1, ~"FlagB"_B1}, {"Flags"_Enum(AB)}, 
//			[](TOptional<bool> FlagA, TOptional<bool> FlagB, FOuts Out, FContext)
//			{
//				FOutEnumFlags& Flags = Out[0].EnumFlags();
//				Flags[/* A */ 0] = FlagA;
//				Flags[/* B */ 1] = FlagB;
//			});
//	});
//	
//	FChronicler Basic(Out, "PlainProps::Upgrade::Test", "FBasic");
//	BasicOld.Rename<R1>(Basic.GetName());
//	Basic.In<R1>([](IOps& Out)
//	{
//		// Partial declaration of the members / enumerators that will be accessed
//		// Note a chronicle might need multiple declarations for a type if it changed during chronicle
//		
//		FStructMemberNames XY = Out.NameMembers({"PlainProps::Upgrade::Test", "FPoint"}, {"X"_F32, "Y"_F32});
//		Out.AddTypechecked({ ~"PointX"_F32, ~"PointY"_F32 }, { "Point"_Struct(XY) },
//			[](TOptional<float> PointX, TOptional<float> PointY, FOuts Out, FContext)
//			{
//				TOuts<2> Point = Out[0].StructMembers<2>();
//				Point[/* X */ 0].F32() = PointX.Get(0.f);
//				Point[/* Y */ 1].F32() = PointY.Get(0.f);
//			});
//		
//		FStructId GuidId = Out.NameStruct({/*"/Script/CoreUObject"*/ "", "Guid"});
//		Out.AddTypechecked({"Guid"_Struct(GuidId)}, {"GuidRenamed"_Struct(GuidId)}, [](FInStruct Guid, FOuts Out, FContext Ctx) 
//			{ 
//				Out[0].Struct() = Guid;
//			});
//
//		FStructMemberNames ABCD = Out.NameMembers(GuidId, {"A"_U32, "B"_U32, "C"_U32, "D"_U32});
//		Out.AddTypechecked({ "GuidRenamed"_Struct(ABCD) }, { "GuidAB"_U64, "GuidCD"_U64 }, [](TIns<4> ABCD, FOuts Out, FContext)
//			{
//				uint64 A = ABCD[0].U32();
//				uint64 B = ABCD[1].U32();
//				uint64 C = ABCD[2].U32();
//				uint64 D = ABCD[3].U32();
//				
//				Out[/* GuidAB */ 0].U64() = (A << 32) | B;
//				Out[/* GuidCD */ 1].U64() = (C << 32) | D;
//			});
//	});
//}

////////////////////////////////////////////////////////////////////////////////////////////////

struct FStr
{
	TArray<char8_t> Data;
};

struct FPoints
{
	TArray<float> Xs;
	TArray<float> Ys;
};

// Test convert FRangesA into FRangesB and vice versa
struct FRangesA
{
	TArray<uint8>			Leaves;	// Int <-> Enum
	TArray<char8_t>			String; // Structify <-> Destructify
	TArray<FPoint>			Points; // SoA <-> AoS
	TArray<TArray<FPoint>>	Series; // Join <-> Split
	TArray<char>			Unterminated; // Add <-> Remove null terminator
};
PP_REFLECT_STRUCT(PlainProps::Upgrade::Test, FRangesA, void, Leaves, String, Points, Series, Unterminated); 

struct FRangesB
{
	TArray<EFlag>			Leaves;
	FStr					String;
	FPoints					Points;
	TArray<FPoint>			Series;
	TArray<int32>			SeriesLengths;
	TArray<char>			Terminated;
};
PP_REFLECT_STRUCT(PlainProps::Upgrade::Test, FRangesB, void, Leaves, String, Points, Series, SeriesLengths, Terminated);

//
//// Sugar
//template<> PlainProps::Upgrade::Chronicle<FRangesA>(FHistory& Out)
//{
//	TEnum<2, R0> Flag(Out, "", "EFlag", {"A", "B"});
//	TStruct<2, R0> Point(Out, "", "FPoint", {"X", "Y"});
//	TStruct<2, R0> Points(Out, "", "FPoints", {"Xs", "Ys"});
//	TStruct<2, R0> Str(Out, "", "FStr", {"Data"});
//
//	FChronicle RangesA(Out, "", "FRangesA"); // ~ registers chronicle once we've collected all member names
//	RangesA.Transform("Leaves"_U8, "Leaves"_Enum(Flag)),
//		[](uint8 In, FOutEnum Out)
//		{
//			Out.EmitIf(/* A */ 0, !!(In & 1));
//			Out.EmitIf(/* B */ 1, !!(In & 2));
//		});
//	RangesA.Structify("String"_UTF8, "String"_Struct(Str));  // overload without lambda
//	RangesA.Structify("Points"_Range.Of(Point), "Points"_Struct(Points),
//		[](FInStructs Points, FOutFloats Xs, FOutFloats Ys)
//		{
//			FFloatWriter XIt = Xs.Emit(In.Num());
//			FFloatWriter YIt = Ys.Emit(In.Num());
//			for (FInStruct Point : Points)
//			{
//				XIt.Add(Point[/* X */ 0].AsRequired<float>());
//				YIt.Add(Point[/* Y */ 1].AsRequired<float>());
//			}
//		});
//
//	RangesA.Upgrade("Series"_Range.Nest().Of(Point), "Series"_Range.Of(Point), "SeriesLengths"_Range.Of<int32>(),
//		[](FInNestedStructs SeriesOfSeries, FOutStructs Series, FOutI32s SeriesLengths)
//		{
//			FStructWriter SeriesIt = Series.Emit(SumNums(SeriesOfSeries));
//			FI32Writer LengthsIt = SeriesLengths.Emit(SeriesOfSeries.Num());
//			for (FInStructRange Points : SeriesOfSeries)
//			{
//				LengthsIt.Add(IntCastChecked<int32>(Points.Num()));
//				for (FInStruct Point : Points)
//				{
//					SeriesIt.Add(Point);
//				}
//			}
//		});
//
//	RangesA.Upgrade<FInUtf8s>("Unterminated", "Terminated"),
//		[](FInUtf8s Unterminated, FOutUtf8s Terminated)
//		{
//			FUtf8s OutData = Terminated.Emit(Unterminated.Num() + 1);
//			OutData.EmitSlice(0, Unterminated);
//			OutData.EmitItem(Unterminated.Num, '\0');
//		});
//}
//
//// Sugar (move down)
//template<> PlainProps::Upgrade::Chronicle<FRangesB>(FUpgrades& Out)
//{
//	TEnum<2, R0> Flag(Out, "", "EFlag", {"A", "B"});
//	TStruct<2, R0> Point(Out, "", "FPoint", {"X", "Y"});
//	TStruct<2, R0> Points(Out, "", "FPoints", {"Xs", "Ys"});
//	TStruct<2, R0> Str(Out, "", "FStr", {"Data"});
//
//	FChronicle RangesB(Out, "", "FRangesB"); // ~ registers chronicle once we've collected all member names
//	
//	RangesB.Transform<FInEnum>(MakeIn(Flag, "Leaves"), "Leaves"),
//		[](FInEnum In, FOutU8 Out)
//		{
//			OutU8.Emit(uint8(In[/* A */ 0]) + uint8(In[/* B */ 1])*2);
//		});
//	RangesB.Destructify<FInUtf8s>(MakeInStruct("String"), "String"); // overload without lambda
//	
//	RangesB.Destructify<FInFloats, FInFloats>(MakeInStruct(Points, "Points"), MakeOutStructs(Point, "Points")),
//		[](FInFloats Xs, FInFloats Ys, FOutNestedStructs Points)
//		{
//			uint64 Num = Xs.Num();
//			if (Num != Ys.Num())
//			{
//				Ctx.LogDataLoss();
//				Num = FMath::Min(Xs.Num(), Ys.Num());
//			}
//
//			FStructsWriter Out = Points.Emit(Xs.Num());
//			for (uint64 Idx = 0; Idx < Num; ++Idx)
//			{
//				Out[Idx][0].Emit(Xs[Idx]);
//				Out[Idx][1].Emit(Ys[Idx]);
//			}
//		});
//	
//	RangesB.Upgrade<FInStructs, FI32s>(MakeIn(Point, "Series"), "SeriesLengths", MakeOutStructs(Point, "Series"),
//		[](FInStructs Series, FInI32s SeriesLengths, FOutStructs Out)
//		{
//			FStructWriter* OutIt = Out.Emit(SeriesOfSeries.Num()).GetData();
//			uint64 SeriesIdx = 0;
//			for (uint64 Len : SeriesOfSeries)
//			{
//				FOutStruct OutPoint = *OutIt++;
//				OutPoint[0].Emit(Series.Slice(SeriesIdx, Len));
//				SeriesIdx += Len;
//			}
//		});
//
//	RangesB.Upgrade<FInUtf8s>("Terminated", "Unterminated"),
//		[](FInUtf8s Terminated, FOutUtf8s Unterminated)
//		{
//			check(Terminated.Num());
//			check(Terminated.Last() == '\0');
//			FUtf8s OutData = Unterminated.Emit(Terminated.Num() - 1);
//			OutData.EmitSlice(0, Terminated, Terminated.Num() - 1);
//		});
//}

template<class T>
struct TScopedStructUpgradeBinding 
{
	TScopedStructUpgradeBinding()
	{
		Record(static_cast<TChroniclesOf<T>>(FChronicles(/* out */ *GHistory, Binding.DeclId)));
	}
	
	~TScopedStructUpgradeBinding()
	{
		EraseChroniclesOf(*GHistory, Binding.DeclId);
	}

	TScopedStructBinding<T, FDefaultRuntime> Binding;
};

////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE_NAMED(FPlainPropsUpgradeTest, "System::PlainProps::Upgrade", "[PlainProps][SmokeFilter]")
{
	FFixture Fixture;

	SECTION("Enums")
	{
	}

	SECTION("Basics")
	{
		TScopedStructUpgradeBinding<FBasic> Basic;
		TScopedEnumDeclaration<EFlag, EEnumMode::Flag, FDefaultRuntime> Flag;
		TScopedStructBinding<FPoint, FDefaultRuntime> Point;

		Run([](FBatchSaver& Batch)
		{
			Batch.Save(FBasicOld{
				.Widen=1, .Rename=2, .Reorder=3, .Drop=4, .Unchanged=5, .FlagA=false, .FlagB=true, 
				.PointX=6.f, .PointY=7.f, .Guid=FGuid(0x01234567, 0x89ABCDEF,0,0xFFFFFFFF)});
		}, 
		[](FBatchLoader& Batch)
		{
			CHECK(Batch.Load<FBasic>(0) == FBasic{
				.Widen=1, .Reorder=3, .Renamed=2, .Unchanged=5, .Flags=EFlag::B, 
				.Point={6.f, 7.f}, .GuidAB=0x0123456789ABCDEF, .GuidCD=0xFFFFFFFF});
		});
	}

	SECTION("Ranges")
	{
	}
	
	SECTION("Versions")
	{
	}

	SECTION("Inheritance")
	{
	}

	SECTION("Unknowns")
	{
	}

	SECTION("Errors")
	{
	}

	SECTION("Defaults")
	{
	}
}

} // namespace PlainProps::Upgrade::Test
#endif // WITH_TESTS
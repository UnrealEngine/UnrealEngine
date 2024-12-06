// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlainPropsPrint.h"
#include "PlainPropsDiff.h"
#include "PlainPropsIndex.h"
#include "Containers/StringConv.h"
#include "Containers/Utf8String.h"
#include "PlainPropsInternalFormat.h"
#include "PlainPropsInternalPrint.h"
#include "PlainPropsInternalRead.h"
#include "Misc/StringBuilder.h"

namespace PlainProps
{

static constexpr bool PrintWithComments = true;

//////////////////////////////////////////////////////////////////////////

struct FLiterals
{
	FAnsiStringView Super = "__super__";
	FAnsiStringView Dynamic = "__dynamic__";
	FAnsiStringView Ranges[9] = { 
		("Uni"), ("i8"), ("u8"), ("i16"), ("u16"), ("i32"), ("u32"), ("i64"), ("u64") };
	FAnsiStringView Leaves[8][4] = {
		{("bool"),		("ERR_b16"),	("ERR_b32"),	("ERR_b64")},
		{("i8"),		("i16"),		("i32"),		("i64")},
		{("u8"),		("u16"),		("u32"),		("u64")},
		{("ERR_fp8"),	("ERR_fp16"),	("float"),		("double")},
		{("hex8"),		("hex16"),		("hex32"),		("hex64")},
		{("enum8"),		("enum16"),		("enum32"),		("enum64")},
		{("utf8"),		("utf16"),		("utf32"),		("ERR_utf64")},
		{("ERR_oob"),	("ERR_oob"),	("ERR_oob"),	("ERR_oob")}};
};
static const FLiterals GLiterals;

//////////////////////////////////////////////////////////////////////////

FAnsiStringView ToString(ERangeSizeType Width)
{
	return GLiterals.Ranges[(uint8)Width];
}

FAnsiStringView ToString(FUnpackedLeafType Leaf)
{
	return GLiterals.Leaves[(uint8)Leaf.Type][(uint8)Leaf.Width];
}

//////////////////////////////////////////////////////////////////////////

void FIdIndexerBase::InitParameterNames()
{
	for (uint32 T = 0; T < 8; ++T)
	{
		for (uint32 W = 0; W < 4; ++W)
		{
			Leaves[T][W] = InitParameterName(GLiterals.Leaves[T][W].GetData());
		}
	}

	for (uint32 S = 0; S < 9; ++S)
	{
		Ranges[S] = InitParameterName(GLiterals.Ranges[S].GetData());
	}
}

///////////////////////////////////////////////////////////////////////////////

template<typename IntType>
static TConstArrayView<IntType> GetConstants(const FEnumSchema& Schema)
{
	check(Schema.Width == ReflectLeaf<IntType>.Width);
	return MakeConstArrayView<IntType>(
		reinterpret_cast<const IntType*>(Schema.Footer + Schema.Num),
		Schema.ExplicitConstants ? Schema.Num : 0);
}

///////////////////////////////////////////////////////////////////////////////

FUtf8StringView PrintMemberSchemaImpl(
	FUtf8StringBuilderBase& Out,
	const FDebugIds& Names,
	FMemberType Type,
	FOptionalSchemaId InnerSchema = NoId,
	TConstArrayView<FMemberType> InnerRangeTypes = {})
{
	FMemberType InnermostType = InnerRangeTypes.Num() > 0 ? InnerRangeTypes.Last() : Type;
	check(!InnermostType.IsRange());
	if (InnerSchema)
	{
		check(IsStructOrEnum(InnermostType));
		if (InnermostType.IsLeaf())
		{
			check(IsEnum(InnermostType));
			Names.AppendString(Out, static_cast<FEnumSchemaId>(InnerSchema.Get()));
		}
		else
		{
			check(InnermostType.IsStruct());
			Names.AppendString(Out, static_cast<FStructSchemaId>(InnerSchema.Get()));
		}
	}
	else if (InnermostType.IsLeaf())
	{
		check(!IsEnum(InnermostType));
		Out.Append(ToString(InnermostType.AsLeaf()));
	}
	else if (InnermostType.IsStruct())
	{
		check(InnermostType.AsStruct().IsDynamic);
		Out.Append(GLiterals.Dynamic);
	}

	if (Type.IsRange())
	{
		Out.AppendChar('[');
		Out.Append(ToString(Type.AsRange().MaxSize));
		Out.AppendChar(']');
		for (FMemberType MemberType : InnerRangeTypes.LeftChop(1))
		{
			Out.AppendChar('[');
			Out.Append(ToString(MemberType.AsRange().MaxSize));
			Out.AppendChar(']');
		}
	}
	return Out.ToView();
}

void PrintMemberSchema(
	FUtf8StringBuilderBase& Out,
	const FDebugIds& Names, 
	FMemberType Type,
	FOptionalSchemaId InnerSchema,
	TConstArrayView<FMemberType> InnerRangeTypes)
{
	PrintMemberSchemaImpl(Out, Names, Type, InnerSchema, InnerRangeTypes);
}

///////////////////////////////////////////////////////////////////////////////

struct FMemberSchemaView
{
	using FMemberTypeRange = TConstArrayView<FMemberType>;

	FMemberType				Type;
	FReadBatchId			Batch;
	FOptionalSchemaId		InnerSchema;
	FMemberTypeRange		InnerRangeTypes;

	FMemberType GetInnermostType() const
	{
		return InnerRangeTypes.Num() > 0 ? InnerRangeTypes.Last() : Type;
	}
};

///////////////////////////////////////////////////////////////////////////////

class FStructSchemaReader
{
public:
	FStructSchemaReader(const FStructSchema& Schema, FReadBatchId InBatch);

	FTypeId					GetTypeId() const		{ return TypeId; }
	bool					IsDense() const			{ return bIsDense; }
	bool					HasSuper() const		{ return bHasSuper; }

	bool					HasMore() const			{ return MemberIdx < NumMembers; }
	
	FOptionalMemberId		PeekName() const;		// @pre HasMore()
	EMemberKind				PeekKind() const;		// @pre HasMore()
	FMemberType				PeekType() const;		// @pre HasMore()

	FStructSchemaHandle		GetSuper() const;		// @pre HasSuper()
	FMemberSchemaView 		GrabMember();			// @pre HasMore()

private:
	const FMemberType*		Footer;
	const FReadBatchId		Batch;					// Needed to resolve schemas
	const FTypeId			TypeId;
	const bool				bIsDense : 1;
	const bool				bHasSuper : 1;
	const bool				bUsesSuper : 1;
	const uint32			NumMembers;
	const uint32			NumRangeTypes;			// Number of ranges and nested ranges
	const uint32			NumInnerSchemas;		// Number of static structs and enums

	uint32					MemberIdx = 0;
	uint32					RangeTypeIdx = 0;		// Types of [nested] ranges
	uint32					InnerSchemaIdx = 0;		// Types of static structs and enums

	void					AdvanceToNextMember()	{ ++MemberIdx; }

	using FMemberTypeRange = TConstArrayView<FMemberType>;

	FMemberTypeRange		GrabRangeTypes();
	FSchemaId				GrabInnerSchema();
	FOptionalSchemaId		GrabLeafSchema(FLeafType Leaf);
	FOptionalSchemaId		GrabStructSchema(FStructType Struct);
	FOptionalSchemaId		GrabRangeSchema(FMemberType InnermostType);

	const FMemberType*		GetMemberTypes() const;
	const FMemberType*		GetRangeTypes() const;
	const FSchemaId*		GetInnerSchemas() const;
	const FMemberId*		GetMemberNames() const;
};

///////////////////////////////////////////////////////////////////////////////

class FYamlBuilder
{
public:
	FYamlBuilder(FUtf8StringBuilderBase& InStringBuilder);
	~FYamlBuilder();

	void BeginDocument();
	void EndDocument();

	void BeginStruct(FUtf8StringView Id);
	void BeginStruct();
	void EndStruct();

	void BeginRange(FUtf8StringView Id);
	void BeginRange();
	void EndRange();

	void AddLeafId(FUtf8StringView Id);
	template<typename T>
	void AddLeafValue(T Value);
	template<typename T>
	void AddLeaf(FUtf8StringView Id, T Value) { AddLeafId(Id); AddLeafValue(Value); }
	template<typename T>
	void AddLeaf(T Value);

	void AddComment(FUtf8StringView Comment);

private:
	void AppendNewLine();
	void AppendIndentation();
	void AppendIdentifier(FUtf8StringView Id);

	struct FStackInfo
	{
		bool IsEmpty = true;
		bool IsInStruct = true;
	};

	FUtf8StringBuilderBase& Text;
	TArray<FStackInfo, TInlineAllocator<32>> Stack;
	uint32 IndentLevel = 0;
	bool IsNewLine = true;
};

///////////////////////////////////////////////////////////////////////////////

class FMemberPrinter
{
public:
	FMemberPrinter(FYamlBuilder& InTextBuilder, const FDebugIds& InNames)
	: TextBuilder(InTextBuilder)
	, Names(InNames)
	{}

	void PrintMembers(const FStructView& StructView);

private:
	void PrintLeaf(FMemberId Id, const FLeafView& LeafView);
	void PrintStruct(FOptionalMemberId Id, FStructType StructType, const FStructView& StructView);
	void PrintRange(FMemberId Id, ERangeSizeType NumType, const FRangeView& RangeView);

	void PrintLeaves(FUnpackedLeafType Leaf, const FLeafRangeView& LeafRange);
	void PrintStructs(FStructType StructType, const FStructRangeView& StructRange);
	void PrintRanges(ERangeSizeType NumType, const FNestedRangeView& NestedRange);

	void PrintMembersInternal(FStructType StructType, const FStructView& StructView, const FStructSchema& Schema);
	void PrintRangeInternal(ERangeSizeType NumType, const FRangeView& RangeView);

	bool IsUnicodeString(const FRangeView& RangeView);
	void PrintUnicodeLeafValue(const FLeafView& LeafView);
	void PrintUnicodeRangeAsLeafValue(ERangeSizeType NumType, const FRangeView& RangeView);

	FYamlBuilder& TextBuilder;
	const FDebugIds& Names;
};

///////////////////////////////////////////////////////////////////////////////

void PrintBatchAsYamlDoc(
	FUtf8StringBuilderBase& Out,
	const FDebugIds& Names,
	FReadBatchId Batch,
	TConstArrayView<FStructView> Objects)
{
	FYamlBuilder YamlBuilder(Out);
	FBatchPrinter Printer(YamlBuilder, Names);
	YamlBuilder.BeginDocument();
	Printer.PrintSchemas(Batch);
	Printer.PrintObjects(Objects);
	YamlBuilder.EndDocument();
}

///////////////////////////////////////////////////////////////////////////////

FStructSchemaReader::FStructSchemaReader(const FStructSchema& Schema, FReadBatchId InBatch)
: Footer(Schema.Footer)
, Batch(InBatch)
, TypeId(Schema.Type)
, bIsDense(Schema.IsDense)
, bHasSuper(Schema.Inheritance != ESuper::No)
, bUsesSuper(UsesSuper(Schema.Inheritance))
, NumMembers(Schema.NumMembers)
, NumRangeTypes(Schema.NumRangeTypes)
, NumInnerSchemas(Schema.NumInnerSchemas)
, InnerSchemaIdx(SkipDeclaredSuperSchema(Schema.Inheritance))
{
	check(InnerSchemaIdx <= NumInnerSchemas);
	checkf(NumRangeTypes != 0xFFFFu, TEXT("GrabRangeTypes() doesn't check for wrap-around"));
}

FOptionalMemberId FStructSchemaReader::PeekName() const
{
	int32 MemberNameIdx = MemberIdx - bUsesSuper;
	return MemberNameIdx >= 0 ? ToOptional(GetMemberNames()[MemberNameIdx]) : NoId;
}

EMemberKind FStructSchemaReader::PeekKind() const
{
	return PeekType().GetKind();
}

FMemberType	FStructSchemaReader::PeekType() const
{
	check(HasMore());
	return GetMemberTypes()[MemberIdx];
}

FStructSchemaHandle FStructSchemaReader::GetSuper() const
{
	check(HasSuper());
	check(NumInnerSchemas > 0);
	return { static_cast<FStructSchemaId>(GetInnerSchemas()[0]), Batch };
}

FMemberSchemaView FStructSchemaReader::GrabMember()
{
	check(HasMore());
	FMemberType Type = PeekType();
	FMemberSchemaView Out{ Type, Batch };

	switch (PeekKind())
	{
		case EMemberKind::Leaf:
			Out.InnerSchema = GrabLeafSchema(Type.AsLeaf());
			break;
		case EMemberKind::Struct:
			Out.InnerSchema = GrabStructSchema(Type.AsStruct());
			break;
		case EMemberKind::Range:
			Out.InnerRangeTypes = GrabRangeTypes();
			Out.InnerSchema = GrabRangeSchema(Out.InnerRangeTypes.Last());
			break;
	}

	AdvanceToNextMember();

	return Out;
}

FStructSchemaReader::FMemberTypeRange FStructSchemaReader::GrabRangeTypes()
{
	return GrabInnerRangeTypes(MakeArrayView(GetRangeTypes(), NumRangeTypes), /* in-out */ RangeTypeIdx);
}

FSchemaId FStructSchemaReader::GrabInnerSchema()
{
	check(InnerSchemaIdx < NumInnerSchemas);
	uint32 Idx = InnerSchemaIdx++;
	return GetInnerSchemas()[Idx];
}

FOptionalSchemaId FStructSchemaReader::GrabLeafSchema(FLeafType Leaf)
{
	return Leaf.Type == ELeafType::Enum ? ToOptional(GrabInnerSchema()) : NoId;
}

FOptionalSchemaId FStructSchemaReader::GrabStructSchema(FStructType Struct)
{
	return Struct.IsDynamic ? NoId : ToOptional(GrabInnerSchema());
}

FOptionalSchemaId FStructSchemaReader::GrabRangeSchema(FMemberType InnermostType)
{
	check(!InnermostType.IsRange());
	return InnermostType.IsStruct() ?
		GrabStructSchema(InnermostType.AsStruct()) :
		GrabLeafSchema(InnermostType.AsLeaf());
}

const FMemberType* FStructSchemaReader::GetMemberTypes() const
{
	return FStructSchema::GetMemberTypes(Footer);
}

const FMemberType* FStructSchemaReader::GetRangeTypes() const
{
	return FStructSchema::GetRangeTypes(Footer, NumMembers);
}

const FSchemaId* FStructSchemaReader::GetInnerSchemas() const
{
	return FStructSchema::GetInnerSchemas(Footer, NumMembers, NumRangeTypes, NumMembers - bUsesSuper);
}

const FMemberId* FStructSchemaReader::GetMemberNames() const
{
	return FStructSchema::GetMemberNames(Footer, NumMembers, NumRangeTypes);
}

///////////////////////////////////////////////////////////////////////////////

void FYamlBuilderDeleter::operator()(FYamlBuilder* YamlBuilder) const
{
	delete YamlBuilder;
}

FYamlBuilderPtr MakeYamlBuilder(FUtf8StringBuilderBase& StringBuilder)
{
	return FYamlBuilderPtr(new FYamlBuilder(StringBuilder));
}

///////////////////////////////////////////////////////////////////////////////

FYamlBuilder::FYamlBuilder(FUtf8StringBuilderBase& InStringBuilder)
: Text(InStringBuilder)
{
	Stack.Emplace();
}

FYamlBuilder::~FYamlBuilder()
{
	Stack.Pop(EAllowShrinking::No);
	check(Stack.IsEmpty());
}

void FYamlBuilder::BeginDocument()
{
	Text << "---";
	IsNewLine = false;
	AppendNewLine();
	Stack.Emplace();
}

void FYamlBuilder::EndDocument()
{
	AppendNewLine();
	Text << "...";
	Stack.Pop(EAllowShrinking::No);
}

void FYamlBuilder::BeginStruct(FUtf8StringView Id)
{
	AppendNewLine();
	AppendIndentation();
	AppendIdentifier(Id);
	Stack.Last().IsEmpty = false;
	Stack.Emplace();
	++IndentLevel;
}

void FYamlBuilder::BeginStruct()
{
	AppendNewLine();
	AppendIndentation();
	Stack.Last().IsEmpty = false;
	Stack.Emplace();
	++IndentLevel;
}

void FYamlBuilder::EndStruct()
{
	--IndentLevel;
	if (Stack.Last().IsEmpty)
	{
		Text << " {}";
		IsNewLine = false;
	}
	Stack.Pop(EAllowShrinking::No);
}

void FYamlBuilder::BeginRange(FUtf8StringView Id)
{
	AppendNewLine();
	AppendIndentation();
	AppendIdentifier(Id);
	Stack.Last().IsEmpty = false;
	Stack.Emplace_GetRef().IsInStruct = false;
	++IndentLevel;
}

void FYamlBuilder::BeginRange()
{
	AppendNewLine();
	AppendIndentation();
	Stack.Last().IsEmpty = false;
	Stack.Emplace_GetRef().IsInStruct = false;
	++IndentLevel;
}

void FYamlBuilder::EndRange()
{
	if (Stack.Last().IsEmpty)
	{
		Text << " []";
		IsNewLine = false;
	}
	Stack.Pop(EAllowShrinking::No);
	--IndentLevel;
}

void FYamlBuilder::AddLeafId(FUtf8StringView Id)
{
	AppendNewLine();
	AppendIndentation();
	AppendIdentifier(Id);
	IsNewLine = false;
	Stack.Last().IsEmpty = false;
}

template<typename T>
void FYamlBuilder::AddLeafValue(T Value)
{
	Text << " '" << Value << '\'';
	IsNewLine = false;
	Stack.Last().IsEmpty = false;
}

template<typename T>
void FYamlBuilder::AddLeaf(T Value)
{
	AppendNewLine();
	AppendIndentation();
	Text << '\'' << Value << '\'';
	IsNewLine = false;
	Stack.Last().IsEmpty = false;
}

void FYamlBuilder::AddComment(FUtf8StringView Comment)
{
	Text << " #" << Comment;
	AppendNewLine();
}

void FYamlBuilder::AppendNewLine()
{
	if (!IsNewLine)
	{
		Text << '\n';
		IsNewLine = true;
	}
}

void FYamlBuilder::AppendIndentation()
{
	for (uint32 I = 0; I < IndentLevel; ++I)
	{
		Text << "  ";
	}
	if (!Stack.Last().IsInStruct)
	{
		Text << "- ";
	}
	IsNewLine = false;
}

void FYamlBuilder::AppendIdentifier(FUtf8StringView Id)
{
	Text << '\'' << Id << "':";
	IsNewLine = false;
}

///////////////////////////////////////////////////////////////////////////////


FBatchPrinter::FBatchPrinter(FYamlBuilder& InTextBuilder, const FDebugIds& InNames)
: TextBuilder(InTextBuilder)
, Names(InNames)
{
}

FBatchPrinter::~FBatchPrinter()
{}

void FBatchPrinter::PrintSchemas(FReadBatchId Batch)
{
	PrintSchemas(GetReadSchemas(Batch), Batch);
}

void FBatchPrinter::PrintSchemas(const FSchemaBatch& Batch, FReadBatchId BatchId)
{
	TextBuilder.BeginRange("Structs");
	for (const FStructSchema& Struct : GetStructSchemas(Batch))
	{
		PrintStructSchema(Struct, BatchId);
	}
	TextBuilder.EndRange();

	TextBuilder.BeginRange("Enums");
	for (const FEnumSchema& EnumSchema : GetEnumSchemas(Batch))
	{
		PrintEnumSchema(EnumSchema);
	}
	TextBuilder.EndRange();
}

void FBatchPrinter::PrintObjects(TConstArrayView<FStructView> Objects)
{
	TextBuilder.BeginRange("Objects");
	for (FStructView Object : Objects)
	{
		FMemberPrinter(TextBuilder, Names).PrintMembers(Object);
	}
	TextBuilder.EndRange();
}

static FUtf8StringView PrintMemberSchema(
	FUtf8StringBuilderBase& Out,
	const FDebugIds& Names,
	const FMemberSchemaView& Schema)
{
	return PrintMemberSchemaImpl(Out, Names, Schema.Type, Schema.InnerSchema, Schema.InnerRangeTypes);
}

template <int32 BufferSize>
class FPrintId
{
	TUtf8StringBuilder<BufferSize>			Buffer;
public:
	template <typename T>
	FPrintId(const FDebugIds& Names, T Id)	{ Names.AppendString(Buffer, Id); }
	FUtf8StringView operator*() const		{ return Buffer.ToView(); }
};

void FBatchPrinter::PrintStructSchema(const FStructSchema& Struct, FReadBatchId BatchId)
{
	FStructSchemaReader Reader(Struct, BatchId);

	TextBuilder.BeginStruct(*FPrintId<128>(Names, Reader.GetTypeId()));

	if (Reader.HasSuper())
	{
		const FStructSchema& SuperSchema = Reader.GetSuper().Resolve();
		TextBuilder.AddLeaf("Super", *FPrintId<128>(Names, SuperSchema.Type));
	}

	TextBuilder.BeginRange("Members");
	while (Reader.HasMore())
	{
		TUtf8StringBuilder<256> Buf;
		FOptionalMemberId MemberId = Reader.PeekName();
		TextBuilder.AddLeaf(*FPrintId<128>(Names, MemberId), PrintMemberSchema(Buf, Names, Reader.GrabMember()));
	}
	TextBuilder.EndRange();

	TextBuilder.EndStruct();
}

void FBatchPrinter::PrintEnumSchema(const FEnumSchema& Enum)
{
	TextBuilder.BeginStruct(*FPrintId<128>(Names, Enum.Type));
	TextBuilder.AddLeaf("FlagMode", !!Enum.FlagMode);

	TextBuilder.BeginRange("Constants");
	TConstArrayView<FNameId> EnumNames = MakeConstArrayView(Enum.Footer, Enum.Num);
	switch (Enum.Width)
	{
		case ELeafWidth::B8:
			PrintEnumConstants(EnumNames, GetConstants<uint8>(Enum), Enum.FlagMode);
			break;
		case ELeafWidth::B16:
			PrintEnumConstants(EnumNames, GetConstants<uint16>(Enum), Enum.FlagMode);
			break;
		case ELeafWidth::B32:
			PrintEnumConstants(EnumNames, GetConstants<uint32>(Enum), Enum.FlagMode);
			break;
		case ELeafWidth::B64:
			PrintEnumConstants(EnumNames, GetConstants<uint64>(Enum), Enum.FlagMode);
			break;
	}
	TextBuilder.EndRange();

	TextBuilder.EndStruct();
}

template<typename IntType>
void FBatchPrinter::PrintEnumConstants(
	TConstArrayView<FNameId> EnumNames,
	TConstArrayView<IntType> Constants,
	bool bFlagMode)
{
	uint16 NamesNum = IntCastChecked<uint16>(EnumNames.Num());
	if (Constants.Num() > 0)
	{
		check(EnumNames.Num() == Constants.Num());
		for (uint16 Idx = 0; Idx < NamesNum; ++Idx)
		{
			TextBuilder.AddLeaf(*FPrintId<128>(Names, EnumNames[Idx]), (uint64)Constants[Idx]);
		}
	}
	else if (bFlagMode)
	{
		uint64 Value = 1;
		for (uint16 Idx = 0; Idx < NamesNum; ++Idx)
		{
			TextBuilder.AddLeaf(*FPrintId<128>(Names, EnumNames[Idx]), Value);
			Value <<= 1;
		}
	}
	else
	{
		for (uint16 Idx = 0; Idx < NamesNum; ++Idx)
		{
			TextBuilder.AddLeaf(*FPrintId<128>(Names, EnumNames[Idx]), (uint64)Idx);
		}
	}
}

///////////////////////////////////////////////////////////////////////////////

void FMemberPrinter::PrintMembers(const FStructView& StructView)
{
	const FStructSchema& Schema = StructView.Schema.Resolve();
	TextBuilder.BeginStruct(*FPrintId<128>(Names, Schema.Type));
	PrintMembersInternal({ EMemberKind::Struct }, StructView, Schema);
}

void FMemberPrinter::PrintLeaf(FMemberId Id, const FLeafView& LeafView)
{
	TextBuilder.AddLeafId(*FPrintId<128>(Names, Id));

	switch (LeafView.Leaf.Type)
	{
	case ELeafType::Bool:
		TextBuilder.AddLeafValue(LeafView.AsBool());
		break;
	case ELeafType::IntS:
		switch (LeafView.Leaf.Width)
		{
			case ELeafWidth::B8:	TextBuilder.AddLeafValue(LeafView.AsS8()); break;
			case ELeafWidth::B16:	TextBuilder.AddLeafValue(LeafView.AsS16()); break;
			case ELeafWidth::B32:	TextBuilder.AddLeafValue(LeafView.AsS32()); break;
			case ELeafWidth::B64:	TextBuilder.AddLeafValue(LeafView.AsS64()); break;
		}
		break;
	case ELeafType::IntU:
		switch (LeafView.Leaf.Width)
		{
			case ELeafWidth::B8:	TextBuilder.AddLeafValue(LeafView.AsU8()); break;
			case ELeafWidth::B16:	TextBuilder.AddLeafValue(LeafView.AsU16()); break;
			case ELeafWidth::B32:	TextBuilder.AddLeafValue(LeafView.AsU32()); break;
			case ELeafWidth::B64:	TextBuilder.AddLeafValue(LeafView.AsU64()); break;
		}
		break;
	case ELeafType::Float:
		if (LeafView.Leaf.Width == ELeafWidth::B32)
		{
			TextBuilder.AddLeafValue(LeafView.AsFloat());
		}
		else
		{
			check(LeafView.Leaf.Width == ELeafWidth::B64);
			TextBuilder.AddLeafValue(LeafView.AsDouble());
		}
		break;
	case ELeafType::Hex:
		check(LeafView.Leaf.Type != ELeafType::Hex);
		break;
	case ELeafType::Enum:
		switch (LeafView.Leaf.Width)
		{
			case ELeafWidth::B8:	TextBuilder.AddLeafValue(LeafView.AsUnderlyingValue<uint8>()); break;
			case ELeafWidth::B16:	TextBuilder.AddLeafValue(LeafView.AsUnderlyingValue<uint16>()); break;
			case ELeafWidth::B32:	TextBuilder.AddLeafValue(LeafView.AsUnderlyingValue<uint32>()); break;
			case ELeafWidth::B64:	TextBuilder.AddLeafValue(LeafView.AsUnderlyingValue<uint64>()); break;
		}
		break;
	case ELeafType::Unicode:
		PrintUnicodeLeafValue(LeafView);
		break;
	}

	if constexpr(PrintWithComments)
	{
		TUtf8StringBuilder<256> Buf;
		PrintMemberSchemaImpl(Buf, Names, FMemberType(LeafView.Leaf.Pack()), static_cast<FOptionalSchemaId>(LeafView.Enum));
		TextBuilder.AddComment(Buf);
	}
}

void FMemberPrinter::PrintStruct(FOptionalMemberId MemberId, FStructType StructType, const FStructView& StructView)
{
	TextBuilder.BeginStruct(*FPrintId<128>(Names, MemberId));
	PrintMembersInternal(StructType, StructView, StructView.Schema.Resolve());
}

void FMemberPrinter::PrintRange(FMemberId Id, ERangeSizeType NumType, const FRangeView& RangeView)
{
	if (IsUnicodeString(RangeView))
	{
		TextBuilder.AddLeafId(*FPrintId<128>(Names, Id));
		PrintUnicodeRangeAsLeafValue(NumType, RangeView);
	}
	else
	{
		TextBuilder.BeginRange(*FPrintId<128>(Names, Id));
		PrintRangeInternal(NumType, RangeView);
	}
}

void FMemberPrinter::PrintLeaves(FUnpackedLeafType Leaf, const FLeafRangeView& LeafRange)
{
	switch (Leaf.Type)
	{
	case ELeafType::Bool:
		for (bool b : LeafRange.AsBools()) { TextBuilder.AddLeaf(b); } break;
	case ELeafType::IntS:
		switch (Leaf.Width)
		{
			case ELeafWidth::B8:  for (const int8&  I : LeafRange.AsS8s())  { TextBuilder.AddLeaf(I); } break;
			case ELeafWidth::B16: for (const int16& I : LeafRange.AsS16s()) { TextBuilder.AddLeaf(I); } break;
			case ELeafWidth::B32: for (const int32& I : LeafRange.AsS32s()) { TextBuilder.AddLeaf(I); } break;
			case ELeafWidth::B64: for (const int64& I : LeafRange.AsS64s()) { TextBuilder.AddLeaf(I); } break;
		}
		break;
	case ELeafType::IntU:
		switch (Leaf.Width)
		{
			case ELeafWidth::B8:  for (const uint8&  U : LeafRange.AsU8s())  { TextBuilder.AddLeaf(U); } break;
			case ELeafWidth::B16: for (const uint16& U : LeafRange.AsU16s()) { TextBuilder.AddLeaf(U); } break;
			case ELeafWidth::B32: for (const uint32& U : LeafRange.AsU32s()) { TextBuilder.AddLeaf(U); } break;
			case ELeafWidth::B64: for (const uint64& U : LeafRange.AsU64s()) { TextBuilder.AddLeaf(U); } break;
		}
		break;
	case ELeafType::Float:
		if (Leaf.Width == ELeafWidth::B32)
		{
			for (const float& f : LeafRange.AsFloats()) { TextBuilder.AddLeaf(f); }
		}
		else
		{
			check(Leaf.Width == ELeafWidth::B64);
			for (const double& d : LeafRange.AsDoubles()) { TextBuilder.AddLeaf(d); }
		}
		break;
	case ELeafType::Hex:
		// TODO: Implement AddLeaf(Hex)
		check(Leaf.Type != ELeafType::Hex);
		break;
	case ELeafType::Enum:
		switch (Leaf.Width)
		{
			case ELeafWidth::B8:  for (const uint8&  U : LeafRange.AsUnderlyingValues<uint8>())  { TextBuilder.AddLeaf(U); } break;
			case ELeafWidth::B16: for (const uint16& U : LeafRange.AsUnderlyingValues<uint16>()) { TextBuilder.AddLeaf(U); } break;
			case ELeafWidth::B32: for (const uint32& U : LeafRange.AsUnderlyingValues<uint32>()) { TextBuilder.AddLeaf(U); } break;
			case ELeafWidth::B64: for (const uint64& U : LeafRange.AsUnderlyingValues<uint64>()) { TextBuilder.AddLeaf(U); } break;
		}
		break;
	case ELeafType::Unicode:
		checkf(LeafRange.Num() == 0, TEXT("Should have been handled by PrintUnicodeRangeAsLeafValue"));
		break;
	}
}

void FMemberPrinter::PrintStructs(FStructType StructType, const FStructRangeView& StructRange)
{
	for (FStructView StructView : StructRange)
	{
		TextBuilder.BeginStruct();
		PrintMembersInternal(StructType, StructView, StructView.Schema.Resolve());
	}
}

void FMemberPrinter::PrintRanges(ERangeSizeType NumType, const FNestedRangeView& NestedRange)
{
	for (FRangeView RangeView : NestedRange)
	{
		if (IsUnicodeString(RangeView))
		{
			TextBuilder.AddLeafId({});
			PrintUnicodeRangeAsLeafValue(NumType, RangeView);
		}
		else
		{
			TextBuilder.BeginRange();
			PrintRangeInternal(NumType, RangeView);
		}
	}
}

void FMemberPrinter::PrintMembersInternal(FStructType StructType, const FStructView& StructView, const FStructSchema& Schema)
{
	FMemberReader It(Schema, StructView.Values, StructView.Schema.Batch);

	const bool HasMembers = StructType.IsDynamic || It.HasMore();
	if constexpr(PrintWithComments)
	{
		if (HasMembers)
		{
			TUtf8StringBuilder<256> Buf;
			TextBuilder.AddComment(PrintMemberSchemaImpl(Buf, Names, FMemberType(StructType), StructView.Schema.Id));
		}
	}

	if (StructType.IsDynamic)
	{
		TextBuilder.AddLeaf(GLiterals.Dynamic, *FPrintId<128>(Names, Schema.Type));
	}
	while (It.HasMore())
	{
		FOptionalMemberId Id = It.PeekName();
		FMemberType Type = It.PeekType();
		switch (Type.GetKind())
		{
			case EMemberKind::Leaf:
				PrintLeaf(Id.Get(), It.GrabLeaf());
				break;
			case EMemberKind::Struct:
				PrintStruct(Id, Type.AsStruct(), It.GrabStruct());
				break;
			case EMemberKind::Range:
				PrintRange(Id.Get(), Type.AsRange().MaxSize, It.GrabRange());
				break;
		}
	}
	TextBuilder.EndStruct();

	if constexpr(PrintWithComments)
	{
		if (!HasMembers)
		{
			TUtf8StringBuilder<256> Buf;
			TextBuilder.AddComment(PrintMemberSchemaImpl(Buf, Names, FMemberType(StructType), StructView.Schema.Id));
		}
	}
}

static TArray<FMemberType, TInlineAllocator<16>> GetInnerRangeTypes(const FRangeSchema& Schema)
{
	TArray<FMemberType, TInlineAllocator<16>> InnerRangeTypes;
	InnerRangeTypes.Add(Schema.ItemType);
	if (Schema.ItemType.IsRange())
	{
		const FMemberType* It = Schema.NestedItemTypes;
		do { InnerRangeTypes.Add(*It); } while ((It++)->IsRange());
	}
	return InnerRangeTypes;
}

static void AddRangeSchemaComment(
	FYamlBuilder& TextBuilder,
	const FDebugIds& Names,
	FMemberType Type,
	const FRangeSchema& Schema)
{
	TUtf8StringBuilder<256> Comment;
	TextBuilder.AddComment(PrintMemberSchemaImpl(Comment, Names, Type, Schema.InnermostSchema, GetInnerRangeTypes(Schema)));
}

void FMemberPrinter::PrintRangeInternal(ERangeSizeType NumType, const FRangeView& RangeView)
{
	const FRangeSchema& Schema = RangeView.Schema;
	if constexpr(PrintWithComments)
	{
		if (RangeView.Num() > 0)
		{
			AddRangeSchemaComment(TextBuilder, Names, FMemberType(NumType), Schema);
		}
	}

	switch (Schema.ItemType.GetKind())
	{
		case EMemberKind::Leaf:
			PrintLeaves(Schema.ItemType.AsLeaf(), RangeView.AsLeaves());
			break;
		case EMemberKind::Struct:
			PrintStructs(Schema.ItemType.AsStruct(), RangeView.AsStructs());
			break;
		case EMemberKind::Range:
			PrintRanges(Schema.ItemType.AsRange().MaxSize, RangeView.AsRanges());
			break;
	}
	TextBuilder.EndRange();

	if constexpr(PrintWithComments)
	{
		if (RangeView.Num() == 0)
		{
			AddRangeSchemaComment(TextBuilder, Names, FMemberType(NumType), Schema);
		}
	}
}

bool FMemberPrinter::IsUnicodeString(const FRangeView& RangeView)
{
	FMemberType Type = RangeView.Schema.ItemType;
	return RangeView.Num() > 0 && Type.IsLeaf() && Type.AsLeaf().Type == ELeafType::Unicode;
}

void FMemberPrinter::PrintUnicodeLeafValue(const FLeafView& LeafView)
{
	if (LeafView.Leaf.Width == ELeafWidth::B8)
	{
		UTF8CHAR Char8 = static_cast<UTF8CHAR>(LeafView.AsChar8());
		check(Char8 <= 127);
		if (Char8 == 0)
		{
			TextBuilder.AddLeafValue(FUtf8StringView{});
		}
		else
		{
			TextBuilder.AddLeafValue(Char8);
		}
	}
	else if (LeafView.Leaf.Width == ELeafWidth::B16)
	{
		UTF16CHAR Char16 = static_cast<UTF16CHAR>(LeafView.AsChar16());
		if (Char16 == 0)
		{
			TextBuilder.AddLeafValue(FUtf8StringView{});
		}
		else if (Char16 <= 127)
		{
			TextBuilder.AddLeafValue(static_cast<UTF8CHAR>(Char16));
		}
		else
		{
			TextBuilder.AddLeafValue(FUtf8StringView(StringCast<UTF8CHAR>(&Char16, 1)));
		}
	}
	else // ELeafWidth::B32
	{
		check(LeafView.Leaf.Width != ELeafWidth::B64);
		UTF32CHAR Char32 = static_cast<UTF32CHAR>(LeafView.AsChar32());
		if (Char32 == 0)
		{
			TextBuilder.AddLeafValue(FUtf8StringView{});
		}
		else if (Char32 <= 127)
		{
			TextBuilder.AddLeafValue(static_cast<UTF8CHAR>(Char32));
		}
		else
		{
			TextBuilder.AddLeafValue(FUtf8StringView(StringCast<UTF8CHAR>(&Char32, 1)));
		}
	}
}

void FMemberPrinter::PrintUnicodeRangeAsLeafValue(ERangeSizeType NumType, const FRangeView& RangeView)
{
	check(IsUnicodeString(RangeView));

	const FLeafRangeView LeafRange = RangeView.AsLeaves();
	FUnpackedLeafType Leaf = RangeView.Schema.ItemType.AsLeaf();

	if (Leaf.Width == ELeafWidth::B8)
	{
		TRangeView<char8_t> Utf8 = LeafRange.AsUtf8();
		check(Utf8.Num() > 0);
		const UTF8CHAR* Src = reinterpret_cast<const UTF8CHAR*>(Utf8.begin());
		int32 Len = IntCastChecked<int32>(Utf8.Num());
		// explicitly strip null terminator, no StringCast required
		Len -= (Utf8[Len-1] == UTF8CHAR(0));
		TextBuilder.AddLeafValue(FUtf8StringView(Src, Len));
	}
	else if (Leaf.Width == ELeafWidth::B16)
	{
		TRangeView<char16_t> Utf16 = LeafRange.AsUtf16();
		check(Utf16.Num() > 0);
		const UTF16CHAR* Src = reinterpret_cast<const UTF16CHAR*>(Utf16.begin());
		const int32 Len = IntCastChecked<int32>(Utf16.Num());
		// null terminator is excluded by length of StringCast result
		TextBuilder.AddLeafValue(FUtf8StringView(StringCast<UTF8CHAR>(Src, Len)));
	}
	else // ELeafWidth::B32
	{
		check(Leaf.Width != ELeafWidth::B64);
		TRangeView<char32_t> Utf32 = LeafRange.AsUtf32();
		check(Utf32.Num() > 0);
		const UTF32CHAR* Src = reinterpret_cast<const UTF32CHAR*>(Utf32.begin());
		const int32 Len = IntCastChecked<int32>(Utf32.Num());
		// null terminator is excluded by length of StringCast result
		TextBuilder.AddLeafValue(FUtf8StringView(StringCast<UTF8CHAR>(Src, Len)));
	}

	if constexpr(PrintWithComments)
	{
		AddRangeSchemaComment(TextBuilder, Names, FMemberType(NumType), RangeView.Schema);
	}
}

///////////////////////////////////////////////////////////////////////////////

void FDebugIds::AppendString(FUtf8StringBuilderBase& Out, FMemberId Name) const
{
	AppendString(Out, Name.Id);
}

void FDebugIds::AppendString(FUtf8StringBuilderBase& Out, FOptionalMemberId Name) const
{
	if (Name)
	{
		AppendString(Out, Name.Get().Id);
	}
	else
	{
		Out.Append(GLiterals.Super);
	}
}

void FDebugIds::AppendString(FUtf8StringBuilderBase& Out, FScopeId Scope) const
{
	if (Scope.IsFlat())
	{
		AppendString(Out, Scope.AsFlat().Name);
	}
	else if (Scope)
	{
		FNestedScope Nested = Resolve(Scope.AsNested());
		AppendString(Out, Nested.Outer);
		Out.AppendChar('.');
		AppendString(Out, Nested.Inner.Name);
	}
}

void FDebugIds::AppendString(FUtf8StringBuilderBase& Out, FTypenameId Typename) const
{
	if (Typename.IsConcrete())
	{
		AppendString(Out, Typename.AsConcrete().Id);
	}
	else
	{
		FParametricTypeView ParametricType = Resolve(Typename.AsParametric());
		TConstArrayView<FTypeId> Parameters = ParametricType.GetParameters();
	
		if (ParametricType.Name)
		{
			AppendString(Out, ParametricType.Name.Get().Id);
		}

		Out.AppendChar(ParametricType.Name ? '<' : '[');
		for (FTypeId Parameter : Parameters.LeftChop(1))
		{
			AppendString(Out, Parameter);
			Out.AppendChar(',');
		}
		if (Parameters.Num() > 0)
		{
			AppendString(Out, Parameters.Last());
		}
		Out.AppendChar(ParametricType.Name ? '>' : ']');
	}
}

void FDebugIds::AppendString(FUtf8StringBuilderBase& Out, FTypeId Type) const
{
	if (Type.Scope)
	{
		AppendString(Out, Type.Scope);
		Out.AppendChar('.');
	}
	AppendString(Out, Type.Name);
}

void FDebugIds::AppendString(FUtf8StringBuilderBase& Out, FEnumSchemaId Name) const
{
	AppendString(Out, Resolve(Name));
}

void FDebugIds::AppendString(FUtf8StringBuilderBase& Out, FStructSchemaId Name) const
{
	AppendString(Out, Resolve(Name));
}

FString FDebugIds::Print(FNameId Name) const
{
	TUtf8StringBuilder<128> Out;
	AppendString(Out, Name);
	return FString(FStringView(StringCast<TCHAR>(Out.GetData(), Out.Len())));
}

FString FDebugIds::Print(FMemberId Name) const
{
	TUtf8StringBuilder<128> Out;
	AppendString(Out, Name.Id);
	return FString(FStringView(StringCast<TCHAR>(Out.GetData(), Out.Len())));
}

FString FDebugIds::Print(FOptionalMemberId Name) const
{
	TUtf8StringBuilder<128> Out;
	AppendString(Out, Name);
	return FString(FStringView(StringCast<TCHAR>(Out.GetData(), Out.Len())));
}

FString FDebugIds::Print(FTypeId Type) const
{
	TUtf8StringBuilder<128> Out;
	AppendString(Out, Type);
	return FString(FStringView(StringCast<TCHAR>(Out.GetData(), Out.Len())));
}

FString FDebugIds::Print(FEnumSchemaId Name) const
{
	TUtf8StringBuilder<128> Out;
	AppendString(Out, Name);
	return FString(FStringView(StringCast<TCHAR>(Out.GetData(), Out.Len())));
}

FString FDebugIds::Print(FStructSchemaId Name) const
{
	TUtf8StringBuilder<128> Out;
	AppendString(Out, Name);
	return FString(FStringView(StringCast<TCHAR>(Out.GetData(), Out.Len())));
}

///////////////////////////////////////////////////////////////////////////////

void PrintDiff(FUtf8Builder& Out, const FDiffPath& Diff, const FDebugIds& Names)
{
	check(Diff.Num());

	for (FDiffNode Node : ReverseIterate(Diff))
	{
		Names.AppendString(Out, Node.Name);
		Out << '.';
	}
	Out.RemoveSuffix(1);
	Out << ' ';
	Out << '(';
	for (FDiffNode Node : ReverseIterate(Diff))
	{
		if (Node.Type.IsStruct())
		{
			Names.AppendString(Out, Names.Resolve(Node.Meta.Struct).Name);		
		}
		else if (Node.Type.IsRange())
		{
			Out << Node.Meta.Range.GetId();	
		}
		else if (FOptionalEnumSchemaId Enum = Node.Meta.Leaf)
		{
			Names.AppendString(Out, Names.Resolve(Enum.Get()).Name);
		}
		else
		{
			Out << ToString(ToLeafType(Node.Type.AsLeaf()));
		}
		Out << ' ';
	}
	Out.RemoveSuffix(1);
	Out << ')';
}

} // namespace PlainProps

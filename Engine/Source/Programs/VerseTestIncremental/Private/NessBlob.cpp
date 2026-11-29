// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBlob.h"

#include "IO/IoHash.h"
#include "Misc/AssertionMacros.h"
#include "Misc/StringBuilder.h"
#include "NessBuild.h"
#include "NessBuildSchema.h"
#include "NessLoad.h"
#include "NessLoadMember.h"
#include "NessMount.h"
#include "NessRead.h"
#include "NessSave.h"
#include "NessSpecify.h"
#include "NessWrite.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8String.h"

FNessGlobals& GetNessGlobals()
{
	static FNessGlobals Globals;
	return Globals;
}

// Registrations link themselves here during static init, so this must not need dynamic initialization.
static constinit Ness::FStaticRegistrations GNessStaticRegistrations;

Ness::FStaticRegistrations& FNessRuntime::GetStaticRegistrations()
{
	return GNessStaticRegistrations;
}

void BindRegisteredNessTypes()
{
	Ness::DrainAndBind(GNessStaticRegistrations);
}

// FIoHash: one member, a range of the 20 bytes.
struct FIoHashNessBinding : Ness::ICustomBinding
{
	using Type = FIoHash;
	const Ness::FMemberId MemberIds[1];

	static constexpr uint64 NumBytes = sizeof(FIoHash::ByteArray);

	template <class Ids>
	FIoHashNessBinding(Ness::TCustomSpecifier<Ids, 1>& Spec)
		: MemberIds{Ids::IndexMember("Bytes")}
	{
		Spec.Members[0] = Ness::FMemberSpec(Ness::ESizeType::U8, Ness::FMemberSpec(Ness::SpecU8));
	}

	void Save(Ness::FMemberBuilder& Dst, const FIoHash& Src, const FIoHash* Default, const Ness::FSaveContext& Context) const
	{
		const uint8* Bytes = Src.GetBytes();
		Dst.AddRange(MemberIds[0], Ness::BuildLeafRange(Context.Scratch, Ness::ESizeType::U8, Bytes, NumBytes));
	}

	void Load(FIoHash& Dst, Ness::FStructLoadView Src, Ness::ECustomLoadMethod Method) const
	{
		const Ness::FLeafRangeLoadView Bytes = Ness::FMemberLoader(Src).GrabRange().AsLeaves();
		check(Bytes.Num() == NumBytes);

		int32 Index = 0;
		for (const uint8 Byte : Bytes.As<uint8>())
		{
			Dst.GetBytes()[Index++] = Byte;
		}
	}

	static bool Diff(const FIoHash& A, const FIoHash& B, const Ness::FBindContext&) { return A != B; }
};

// uLang::CUTF8String: one member, a range of the UTF-8 code units, with no terminator.
struct FULangStringNessBinding : Ness::ICustomBinding
{
	using Type = uLang::CUTF8String;
	const Ness::FMemberId MemberIds[1];

	template <class Ids>
	FULangStringNessBinding(Ness::TCustomSpecifier<Ids, 1>& Spec)
		: MemberIds{Ids::IndexMember("Text")}
	{
		Spec.Members[0] = Ness::FMemberSpec(Ness::ESizeType::S32, Ness::FMemberSpec(Ness::SpecUtf8));
	}

	void Save(Ness::FMemberBuilder& Dst, const uLang::CUTF8String& Src, const uLang::CUTF8String* Default, const Ness::FSaveContext& Context) const
	{
		const UTF8CHAR* Text = reinterpret_cast<const UTF8CHAR*>(Src.AsCString());
		Dst.AddRange(MemberIds[0], Ness::BuildLeafRange(Context.Scratch, Ness::ESizeType::S32, Text, static_cast<uint64>(Src.ByteLen())));
	}

	void Load(uLang::CUTF8String& Dst, Ness::FStructLoadView Src, Ness::ECustomLoadMethod Method) const
	{
		const auto Text = Ness::FMemberLoader(Src).GrabRange().AsLeaves().As<UTF8CHAR>();
		Dst = uLang::CUTF8String(uLang::CUTF8StringView(reinterpret_cast<const char*>(Text.begin()), static_cast<size_t>(Text.Num())));
	}

	static bool Diff(const uLang::CUTF8String& A, const uLang::CUTF8String& B, const Ness::FBindContext&) { return A != B; }
};
NESS_BLOB_BIND_CUSTOM_STRUCT(FIoHashNessBinding);
NESS_BLOB_BIND_CUSTOM_STRUCT(FULangStringNessBinding);

// Layout: uint32 size of names, names (each null terminated), padding to 4 bytes,
// uint32 struct schema count, uint32 size of schemas, schemas, uint32 schema index of the struct, members.

TArray64<uint8> SaveNessBlobUntyped(const void* Struct, Ness::FSplitStructId Id)
{
	FNessGlobals& Globals = GetNessGlobals();
	Ness::FScratchAllocator Scratch;

	const Ness::FBuiltStruct* Built = Ness::SaveStruct(Struct, Id.BindId, {Ness::FBindContext{{Globals.Schemas, Globals.Customs}, Ness::GNoDynamicIds}, Scratch});

	const Ness::FBindDeclarations Declarations(Globals.Enums, {Globals.Schemas, Globals.Customs});
	Ness::FSchemasBuilder SchemasBuilder(Globals.Names, Declarations, Scratch, Ness::ESchemaFormat::StableNames);
	SchemasBuilder.NoteStructAndMembers(Id.DeclId, *Built);
	const Ness::FBuiltSchemas Schemas = SchemasBuilder.Build();

	// Only the names and schemas this struct uses are written
	const Ness::FWriter Writer(Globals.Names, Declarations, Schemas, Ness::ESchemaFormat::StableNames);

	TArray64<uint8> Out;
	TArray64<uint8> Section;

	TUtf8StringBuilder<256> Name;
	for (const Ness::FNameId NameId : Writer.GetUsedNames())
	{
		Name.Reset();
		Globals.Names.ResolveName(NameId).AppendString(Name);
		Ness::WriteData(Section, Name.GetData(), Name.Len());
		Section.Add(0);
	}
	Ness::WriteInt(Out, IntCastChecked<uint32>(Section.Num()));
	Ness::WriteArray(Out, Section);
	Section.Reset();

	// The struct schema count is needed to load, and Ness only exposes it on the built schemas
	Writer.WriteSchemas(Section);
	Ness::WriteAlignmentPadding<uint32>(Out);
	Ness::WriteInt(Out, IntCastChecked<uint32>(Ness::ExtractRuntimeIds(Schemas).Num()));
	Ness::WriteInt(Out, IntCastChecked<uint32>(Section.Num()));
	Ness::WriteArray(Out, Section);
	Section.Reset();

	const Ness::FStructSchemaId SchemaId = Writer.WriteMembers(Section, Id.DeclId, *Built);
	Ness::WriteInt(Out, SchemaId.Idx);
	Ness::WriteArray(Out, Section);

	return Out;
}

bool LoadNessBlobUntyped(FMemoryView Blob, void* Struct)
{
	FNessGlobals& Globals = GetNessGlobals();
	Ness::FByteReader Reader(Blob);

	// The saved names, as names of this process
	const uint32 NamesSize = Reader.Grab<uint32>();
	const FMemoryView NamesView = Reader.GrabSlice(NamesSize);
	TArray<Ness::UE::FSensitiveName> Names;
	const UTF8CHAR* NameBegin = static_cast<const UTF8CHAR*>(NamesView.GetData());
	const UTF8CHAR* const NamesEnd = static_cast<const UTF8CHAR*>(NamesView.GetDataEnd());
	for (const UTF8CHAR* It = NameBegin; It != NamesEnd; ++It)
	{
		if (*It == 0)
		{
			Names.Add(Ness::UE::FSensitiveName(FName(FUtf8StringView(NameBegin, static_cast<int32>(It - NameBegin)))));
			NameBegin = It + 1;
		}
	}

	Reader.SkipAlignmentPadding<uint32>();
	const int32 NumStructSchemas = static_cast<int32>(Reader.Grab<uint32>());
	const uint32 SchemasSize = Reader.Grab<uint32>();
	const Ness::FSchemaBatch* SavedSchemas = Ness::ValidateSchemas(Reader.GrabSlice(SchemasSize));
	if (SavedSchemas == nullptr)
	{
		return false;
	}

	// The saved schemas refer to names by index in the blob; translate them to the ids of this process
	const Ness::FIdTranslator Translator(Globals.Names, TConstArrayView<Ness::UE::FSensitiveName>(Names), *SavedSchemas);
	const Ness::FSchemaBatch* TranslatedSchemas = Ness::CreateTranslatedSchemas(*SavedSchemas, Translator.Translation);
	const Ness::FSchemaBatchId Batch = Ness::MountReadSchemas(TranslatedSchemas);
	{
		const Ness::FLoadBatchPtr Plans = Ness::CreateLoadPlans(Batch, {Globals.Schemas, Globals.Customs}, Translator.Translation.GetStructIds(NumStructSchemas), Ness::ESchemaFormat::StableNames);
		const Ness::FStructSchemaId SchemaId{Reader.Grab<uint32>()};
		Ness::LoadStruct(Struct, Reader, SchemaId, *Plans);
	}
	Ness::UnmountReadSchemas(Batch);
	Ness::DestroyTranslatedSchemas(TranslatedSchemas);
	return true;
}

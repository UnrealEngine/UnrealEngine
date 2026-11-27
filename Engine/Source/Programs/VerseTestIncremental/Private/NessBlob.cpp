// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBlob.h"

#include "Misc/StringBuilder.h"
#include "NessBuild.h"
#include "NessBuildSchema.h"
#include "NessLoad.h"
#include "NessMount.h"
#include "NessRead.h"
#include "NessSave.h"
#include "NessWrite.h"
#include "Templates/UnrealTemplate.h"

FNessGlobals& GetNessGlobals()
{
	static FNessGlobals Globals;
	return Globals;
}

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

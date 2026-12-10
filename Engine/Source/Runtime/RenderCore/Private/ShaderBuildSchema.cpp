// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderBuildSchema.h"

#include "Hash/xxhash.h"
#include "Misc/Char.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Shader.h"
#include "ShaderCompileWorkerUtil.h"
#include "ShaderCompilerCore.h"
#include "ShaderCompilerJobTypes.h"
#include "ShaderParameterMetadata.h"

namespace UE::ShaderBuild
{

void WriteParameterStructure(FArchive& Ar, TNotNull<const FShaderParametersMetadata*> Struct,
	TFunctionRef<void(FArchive&, const FShaderParametersMetadata*)> WriteStructReference)
{
	FString LayoutName = Struct->GetLayout().GetDebugName();
	FString StructTypeName = Struct->GetStructTypeName();
	FString ShaderVariableName = Struct->GetShaderVariableName();
	uint8 UseCase = uint8(Struct->GetUseCase());
	FString StructFileName = FString(ANSI_TO_TCHAR(Struct->GetFileName()));
	int32 StructFileLine = Struct->GetFileLine();
	uint32 Size = Struct->GetSize();
	int32 MemberCount = Struct->GetMembers().Num();

	static_assert(sizeof(UseCase) == sizeof(FShaderParametersMetadata::EUseCase), "Cast failure.");

	Ar << LayoutName;
	Ar << StructTypeName;
	Ar << ShaderVariableName;
	Ar << UseCase;
	Ar << StructFileName;
	Ar << StructFileLine;
	Ar << Size;
	Ar << MemberCount;

	for (const FShaderParametersMetadata::FMember& Member : Struct->GetMembers())
	{
		FString Name = Member.GetName();
		FString ShaderType = Member.GetShaderType();
		int32 FileLine = Member.GetFileLine();
		uint32 Offset = Member.GetOffset();
		uint8 BaseType = uint8(Member.GetBaseType());
		uint8 PrecisionModifier = uint8(Member.GetPrecision());
		uint32 NumRows = Member.GetNumRows();
		uint32 NumColumns = Member.GetNumColumns();
		uint32 NumElements = Member.GetNumElements();

		static_assert(sizeof(BaseType) == sizeof(EUniformBufferBaseType), "Cast failure.");
		static_assert(sizeof(PrecisionModifier) == sizeof(EShaderPrecisionModifier::Type), "Cast failure.");

		Ar << Name;
		Ar << ShaderType;
		Ar << FileLine;
		Ar << Offset;
		Ar << BaseType;
		Ar << PrecisionModifier;
		Ar << NumRows;
		Ar << NumColumns;
		Ar << NumElements;
		WriteStructReference(Ar, Member.GetStructMetadata());
	}
}

#if WITH_EDITORONLY_DATA

TUniquePtr<FShaderParametersMetadata> ReadParameterStructure(
	FArchive& Ar,
	TArray<TUniquePtr<FString>>& AllocatedStrings,
	TArray<TUniquePtr<FAnsiString>>& AllocatedAnsiStrings,
	TFunctionRef<const FShaderParametersMetadata* (FArchive&)> ReadStructReference)
{
	// Strings are kept as allocated const TCHAR*/ANSICHAR* to avoid switching runtime FShaderParametersMetadata to FString.
	auto DeserializeConstTCHAR = [&AllocatedStrings](FArchive& Archive)
	{
		FString Name;
		Archive << Name;

		const TCHAR* CharName = nullptr;
		if (Name.Len() != 0)
		{
			if (AllocatedStrings.GetSlack() == 0)
			{
				AllocatedStrings.Reserve(AllocatedStrings.Num() + 1024);
			}
			CharName = **AllocatedStrings.Add_GetRef(MakeUnique<FString>(MoveTemp(Name)));
		}
		return CharName;
	};

	auto DeserializeConstANSICHAR = [&AllocatedAnsiStrings](FArchive& Archive)
	{
		FString Name;
		Archive << Name;

		const ANSICHAR* CharName = nullptr;
		if (Name.Len() != 0)
		{
			if (AllocatedAnsiStrings.GetSlack() == 0)
			{
				AllocatedAnsiStrings.Reserve(AllocatedAnsiStrings.Num() + 1024);
			}
			CharName = **AllocatedAnsiStrings.Add_GetRef(MakeUnique<FAnsiString>(MoveTemp(Name)));
		}
		return CharName;
	};

	const TCHAR* LayoutName;
	const TCHAR* StructTypeName;
	const TCHAR* ShaderVariableName;
	FShaderParametersMetadata::EUseCase UseCase;
	const ANSICHAR* StructFileName;
	int32 StructFileLine;
	uint32 Size;
	int32 MemberCount;

	LayoutName = DeserializeConstTCHAR(Ar);
	StructTypeName = DeserializeConstTCHAR(Ar);
	ShaderVariableName = DeserializeConstTCHAR(Ar);
	Ar << UseCase;
	StructFileName = DeserializeConstANSICHAR(Ar);
	Ar << StructFileLine;
	Ar << Size;
	Ar << MemberCount;

	TArray<FShaderParametersMetadata::FMember> Members;
	Members.Reserve(MemberCount);

	for (int32 MemberIndex = 0; MemberIndex < MemberCount; MemberIndex++)
	{
		const TCHAR* Name;
		const TCHAR* ShaderType;
		int32 FileLine;
		uint32 Offset;
		uint8 BaseType;
		uint8 PrecisionModifier;
		uint32 NumRows;
		uint32 NumColumns;
		uint32 NumElements;

		static_assert(sizeof(BaseType) == sizeof(EUniformBufferBaseType), "Cast failure.");
		static_assert(sizeof(PrecisionModifier) == sizeof(EShaderPrecisionModifier::Type), "Cast failure.");

		Name = DeserializeConstTCHAR(Ar);
		ShaderType = DeserializeConstTCHAR(Ar);
		Ar << FileLine;
		Ar << Offset;
		Ar << BaseType;
		Ar << PrecisionModifier;
		Ar << NumRows;
		Ar << NumColumns;
		Ar << NumElements;
		const FShaderParametersMetadata* StructMetadata = ReadStructReference(Ar);

		if (ShaderType == nullptr)
		{
			ShaderType = TEXT("");
		}

		FShaderParametersMetadata::FMember Member(
			Name,
			ShaderType,
			FileLine,
			Offset,
			EUniformBufferBaseType(BaseType),
			EShaderPrecisionModifier::Type(PrecisionModifier),
			NumRows,
			NumColumns,
			NumElements,
			StructMetadata);
		Members.Add(Member);
	}

	// A member structure that failed to read is null, which the constructor does not allow.
	if (Ar.IsError())
	{
		return nullptr;
	}

	return MakeUnique<FShaderParametersMetadata>(
		UseCase,
		EUniformBufferBindingFlags::Shader,
		/* InLayoutName = */ LayoutName,
		/* InStructTypeName = */ StructTypeName,
		/* InShaderVariableName = */ ShaderVariableName,
		/* InStaticSlotName = */ nullptr,
		StructFileName,
		StructFileLine,
		Size,
		Members,
		/* bForceCompleteInitialization = */ true);
}

bool ValidateExternalizedSharedInput(FMemoryView Blob, uint32 ExpectedMagic, FStringView Name, FString& OutError)
{
	auto MagicString = [](uint32 Magic)
	{
		FString Result;
		for (int32 Shift = 24; Shift >= 0; Shift -= 8)
		{
			const TCHAR Char = TCHAR((Magic >> Shift) & 0xff);
			Result.AppendChar(FChar::IsPrint(Char) ? Char : TEXT('?'));
		}
		return Result;
	};

	const uint64 BlobSize = Blob.GetSize();
	if (BlobSize < uint64(FExternalizedSharedInputHeader::SerializedSize))
	{
		OutError = WriteToString<128>("Shared input '", Name, "' is smaller (", BlobSize, " bytes) than the verification header.");
		return false;
	}

	FExternalizedSharedInputHeader Header;
	FMemoryReaderView Reader(Blob);
	Reader << Header;

	if (Header.Magic != ExpectedMagic)
	{
		OutError = WriteToString<128>("Shared input '", Name, "' was served the wrong content: expected magic ", MagicString(ExpectedMagic),
			", found ", MagicString(Header.Magic), " (", BlobSize, " bytes).");
		return false;
	}

	const uint64 ActualPayloadSize = BlobSize - uint64(FExternalizedSharedInputHeader::SerializedSize);
	if (Header.PayloadSize != ActualPayloadSize)
	{
		OutError = WriteToString<128>("Shared input '", Name, "' is truncated or padded: header declares ", Header.PayloadSize,
			" payload bytes, it contains ", ActualPayloadSize, ".");
		return false;
	}

	const uint64 ActualPayloadHash = FXxHash64::HashBuffer(static_cast<const uint8*>(Blob.GetData()) + FExternalizedSharedInputHeader::SerializedSize, ActualPayloadSize).Hash;
	if (Header.PayloadHash != ActualPayloadHash)
	{
		OutError = WriteToString<128>("Shared input '", Name, "' content is corrupt: payload hash ", FXxHash64{ActualPayloadHash},
			" does not match header hash ", FXxHash64{Header.PayloadHash}, ".");
		return false;
	}

	return true;
}

FUtf8SharedString MakeShaderBuildFunctionName(FName Format, EShaderBuildFunction Kind)
{
	TUtf8StringBuilder<64> Name;
	Name << "Compile";
	for (const TCHAR Char : WriteToString<64>(Format))
	{
		// ASCII only: FChar::IsAlnum accepts letters outside the [A-Za-z0-9] that build function names require.
		if ((Char >= 'A' && Char <= 'Z') || (Char >= 'a' && Char <= 'z') || (Char >= '0' && Char <= '9'))
		{
			Name.AppendChar(char(Char));
		}
	}
	Name << (Kind == EShaderBuildFunction::Pipeline ? "ShaderPipeline" : "Shader");
	return FUtf8SharedString(Name.ToView());
}

static void WriteJobConstantFields(FCbWriter& Writer, FShaderCompileJob& Job, uint32 FormatVersion)
{
	TArray<uint8> Data;
	{
		FMemoryWriter DataWriter(Data);
		Job.SerializeWorkerInputNoSource(DataWriter);
	}

	Writer.AddString("Format", *Job.Input.ShaderFormat.ToString());
	Writer.AddInteger("Frequency", uint32(Job.Input.Target.Frequency));
	Writer.AddString("ShaderName", *Job.Input.ShaderName);
	Writer.AddInteger("FormatVersion", FormatVersion);
	Writer.AddInteger("InputVersion", int32(ShaderCompileWorkerInputVersion));
	Writer.AddBinary("Data", MakeMemoryView(Data));
}

FCbObject WriteConstants(FShaderCompileJob& Job, uint32 FormatVersion)
{
	FCbWriter Writer;
	Writer.BeginObject();
	WriteJobConstantFields(Writer, Job, FormatVersion);
	Writer.EndObject();
	return Writer.Save().AsObject();
}

FCbObject WritePipelineConstants(FShaderPipelineCompileJob& Job, uint32 FormatVersion)
{
	FCbWriter Writer;
	Writer.BeginObject();
	if (Job.Key.ShaderPipeline)
	{
		Writer.AddString("PipelineName", Job.Key.ShaderPipeline->GetName());
	}
	Writer.BeginArray("Stages");
	for (const TRefCountPtr<FShaderCompileJob>& StageJob : Job.StageJobs)
	{
		Writer.BeginObject();
		WriteJobConstantFields(Writer, *StageJob, FormatVersion);
		Writer.EndObject();
	}
	Writer.EndArray();
	Writer.EndObject();
	return Writer.Save().AsObject();
}

bool ReadConstants(FCbObjectView Constants, FShaderCompileJob& OutJob, uint32& OutFormatVersion, FString& OutError)
{
	const int32 InputVersion = Constants["InputVersion"].AsInt32(-1);
	if (InputVersion != ShaderCompileWorkerInputVersion)
	{
		OutError = WriteToString<64>("Expected shader compile input version ", ShaderCompileWorkerInputVersion, ", got ", InputVersion, ".");
		return false;
	}

	const FMemoryView Data = Constants["Data"].AsBinaryView();
	if (Data.IsEmpty())
	{
		OutError = "Missing job data in the constants.";
		return false;
	}

	OutFormatVersion = Constants["FormatVersion"].AsUInt32();

	FMemoryReaderView Reader(Data, /*bIsPersistent*/ true);
	OutJob.SerializeWorkerInput(Reader);
	if (Reader.IsError() || Reader.Tell() != Reader.TotalSize())
	{
		OutError = "The job data in the constants is corrupt.";
		return false;
	}
	return true;
}

TUniquePtr<FShaderPipelineCompileJob> ReadPipelineConstants(FCbObjectView Constants, FString& OutPipelineName, uint32& OutFormatVersion, FString& OutError)
{
	OutPipelineName = FString(Constants["PipelineName"].AsString());

	const FCbArrayView Stages = Constants["Stages"].AsArrayView();
	const int32 NumStages = int32(Stages.Num());
	if (NumStages == 0)
	{
		OutError = WriteToString<128>("Pipeline '", OutPipelineName, "' has no stages in the constants.");
		return nullptr;
	}

	TUniquePtr<FShaderPipelineCompileJob> Job = MakeUnique<FShaderPipelineCompileJob>(NumStages);
	int32 StageIndex = 0;
	for (FCbFieldView Stage : Stages)
	{
		FShaderCompileJob& StageJob = *Job->StageJobs[StageIndex];
		uint32 StageFormatVersion = 0;
		if (!ReadConstants(Stage.AsObjectView(), StageJob, StageFormatVersion, OutError))
		{
			OutError = WriteToString<256>("Pipeline '", OutPipelineName, "' stage ", StageIndex, ": ", OutError);
			return nullptr;
		}

		if (StageIndex == 0)
		{
			OutFormatVersion = StageFormatVersion;
		}
		else if (StageJob.Input.ShaderFormat != Job->StageJobs[0]->Input.ShaderFormat || StageFormatVersion != OutFormatVersion)
		{
			OutError = WriteToString<256>("Pipeline '", OutPipelineName, "' stage ", StageIndex,
				" has format ", StageJob.Input.ShaderFormat, " version ", StageFormatVersion,
				" but stage 0 has format ", Job->StageJobs[0]->Input.ShaderFormat, " version ", OutFormatVersion, ".");
			return nullptr;
		}
		++StageIndex;
	}
	return Job;
}

FSharedBuffer WriteOutput(FShaderCompileJob& Job)
{
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Job.SerializeWorkerOutput(Writer);
	return MakeSharedBufferFromArray(MoveTemp(Bytes));
}

bool ReadOutput(FMemoryView Output, FShaderCompileJob& Job, FString& OutError)
{
	FMemoryReaderView Reader(Output, /*bIsPersistent*/ true);
	Job.SerializeWorkerOutput(Reader);
	if (Reader.IsError() || Reader.Tell() != Reader.TotalSize())
	{
		OutError = "The job data in the output is corrupt.";
		return false;
	}
	return true;
}

bool ReadSharedEnvironment(FMemoryView Blob, FShaderCompilerEnvironment& Out, FString& OutError)
{
	if (!ValidateExternalizedSharedInput(Blob, FExternalizedSharedInputHeader::EnvironmentMagic, TEXTVIEW("SharedEnvironment"), OutError))
	{
		return false;
	}

	FMemoryReaderView Reader(Blob, /*bIsPersistent*/ true);
	Reader.Seek(FExternalizedSharedInputHeader::SerializedSize);
	Out.SerializeCompilationDependencies(Reader);
	if (Reader.IsError())
	{
		OutError = "The shared environment is corrupt.";
		return false;
	}
	return true;
}

FSharedBuffer WriteParameterStructures(const FShaderParametersMetadata& Root)
{
	// The post-order iteration guarantees nested structures precede the structures referencing them, and the root is last.
	TArray<const FShaderParametersMetadata*> AllStructures;
	Root.IterateStructureMetadataDependencies([&AllStructures](const FShaderParametersMetadata* Struct)
	{
		AllStructures.AddUnique(Struct);
	});
	check(!AllStructures.IsEmpty() && AllStructures.Last() == &Root);

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	BeginExternalizedSharedInput(Writer, FExternalizedSharedInputHeader::ParameterStructureMagic);

	int32 NumStructures = AllStructures.Num();
	Writer << NumStructures;
	for (const FShaderParametersMetadata* Struct : AllStructures)
	{
		WriteParameterStructure(Writer, Struct,
			[&AllStructures](FArchive& Ar, const FShaderParametersMetadata* NestedStruct)
			{
				int32 StructIndex = INDEX_NONE;
				if (NestedStruct)
				{
					StructIndex = AllStructures.Find(NestedStruct);
					check(StructIndex != INDEX_NONE);
				}
				Ar << StructIndex;
			});
	}

	FinalizeExternalizedSharedInput(Writer, Bytes, FExternalizedSharedInputHeader::ParameterStructureMagic);
	return MakeSharedBufferFromArray(MoveTemp(Bytes));
}

TSharedPtr<const FParameterStructures> FParameterStructures::Read(FMemoryView Blob, FString& OutError)
{
	if (!ValidateExternalizedSharedInput(Blob, FExternalizedSharedInputHeader::ParameterStructureMagic, TEXTVIEW("ParameterStructures"), OutError))
	{
		return nullptr;
	}

	FMemoryReaderView Reader(Blob, /*bIsPersistent*/ true);
	Reader.Seek(FExternalizedSharedInputHeader::SerializedSize);

	int32 NumStructures = 0;
	Reader << NumStructures;
	if (NumStructures <= 0 || Reader.IsError())
	{
		OutError = "The parameter structures are corrupt: no structures.";
		return nullptr;
	}

	TSharedRef<FParameterStructures> Result = MakeShared<FParameterStructures>();
	Result->Structures.Reserve(NumStructures);
	for (int32 Index = 0; Index < NumStructures; ++Index)
	{
		TUniquePtr<FShaderParametersMetadata> Struct = ReadParameterStructure(Reader, Result->Strings, Result->AnsiStrings,
			[&Result](FArchive& Ar) -> const FShaderParametersMetadata*
			{
				int32 StructIndex;
				Ar << StructIndex;
				if (StructIndex == INDEX_NONE)
				{
					return nullptr;
				}
				// Only earlier structures can be referenced.
				if (!Result->Structures.IsValidIndex(StructIndex))
				{
					// Stops ReadParameterStructure from constructing a structure with a missing member structure.
					Ar.SetError();
					return nullptr;
				}
				return Result->Structures[StructIndex].Get();
			});
		if (!Struct || Reader.IsError())
		{
			OutError = "The parameter structures are corrupt.";
			return nullptr;
		}
		Result->Structures.Add(MoveTemp(Struct));
	}
	return Result;
}

#endif // WITH_EDITORONLY_DATA

} // UE::ShaderBuild

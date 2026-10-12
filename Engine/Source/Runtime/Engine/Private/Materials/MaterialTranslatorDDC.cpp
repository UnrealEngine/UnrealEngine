// Copyright Epic Games, Inc. All Rights Reserved.
#include "MaterialTranslatorDDC.h"

#if WITH_EDITOR

#include "DerivedDataCache.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataRequestOwner.h"
#include "MaterialShader.h"
#include "MaterialShaderType.h"
#include "MaterialSharedPrivate.h"
#include "MaterialTranslator.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Optional.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ShaderKeyGenerator.h"

// MIR translator DDC versioning.
//
// The base shader-map key string already encodes:
//   - The template hash (FMaterialSourceTemplate::GetTemplateHashString)
//   - The legacy FDevSystemGuids::MaterialTranslationDDCVersion
// both via FHLSLMaterialTranslator::AppendVersion()
//
// This local FGuid is an MIR-specific cache invalidation lever, independent of the legacy bump path.
// Bump this GUID when changing anything that affects what we serialize into MIR DDC entries
//
// When MIR is no longer experimental, promote this to FDevSystemGuids::MaterialIRTranslationDDCVersion for branch-overridable versioning.
static FGuid const GMaterialIRTranslationDDCVersion(0x9FE05EC6, 0x1A334C1E, 0x9C8AAB26, 0xFEC5EFC2);

static UE::DerivedData::FCacheBucket const GMaterialIRTranslationDDCBucket = UE::DerivedData::FCacheBucket(TEXT("MaterialIRTranslation"));
static UE::DerivedData::FValueId const GMaterialIRCompilationOutputId      = UE::DerivedData::FValueId::FromName("FMaterialIR_CompilationOutput");
static UE::DerivedData::FValueId const GMaterialIRShaderParamsId           = UE::DerivedData::FValueId::FromName("FMaterialIR_ShaderParams");
static UE::DerivedData::FValueId const GMaterialIREnvironmentId            = UE::DerivedData::FValueId::FromName("FMaterialIR_Environment");

void AppendMaterialIRTranslationVersion(FShaderKeyGenerator& KeyGen)
{
	KeyGen.AppendDebugText(TEXT("_MIRVer_"));
	KeyGen.Append(GMaterialIRTranslationDDCVersion);
	KeyGen.AppendSeparator();
}

// Same policy as the legacy translator (HLSLMaterialTranslator.cpp:1200-1208).
bool IsMIRTranslationDDCAllowed(const FMaterial& Material)
{
	static bool const bNoMaterialTranslationDDC = FParse::Param(FCommandLine::Get(), TEXT("nomaterialtranslationddc"));
	return !bNoMaterialTranslationDDC && !Material.IsPreview() && Material.IsPersistent();
}

static FString GetMIRTranslationRequestName(const FMaterial& Material)
{
	const UMaterialInterface* MaterialInterface = Material.GetMaterialInterface();
	return MaterialInterface ? MaterialInterface->GetName() : Material.GetFriendlyName();
}

// The shader map key string plus a MIR-specific suffix. Bumping the local GMaterialIRTranslationDDCVersion invalidates only
// MIR entries, bumping the legacy MaterialTranslationDDCVersion invalidates both.
FIoHash ComputeMIRTranslationDDCKeyHash(const FMaterial& Material, const FMaterialShaderMapId& ShaderMapId)
{
	TUtf8StringBuilder<2048> MirKeyBuilder;
	MirKeyBuilder << GetMaterialShaderMapKeyString(ShaderMapId, FConservativeShaderParameters(&Material), Material.GetShaderPlatform(), false);
	MirKeyBuilder << UTF8TEXTVIEW("_MIR_");
	GMaterialIRTranslationDDCVersion.AppendString(MirKeyBuilder, EGuidFormats::Digits);
	return FIoHash::HashBuffer(MakeMemoryView(MirKeyBuilder));
}

// Returns false when the record is missing any of the values BuildMIRTranslationRecord writes.
static bool DecodeMIRTranslationRecord(
	const UE::DerivedData::FCacheRecord& Record,
	const ITargetPlatform* TargetPlatform,
	FMaterialCompilationOutput& OutCompilationOutput,
	TMap<FString, FString>& OutShaderStringParameters,
	FShaderCompilerEnvironment& OutEnvironment)
{
	FSharedBuffer const CompOutputBuf   = Record.GetValue(GMaterialIRCompilationOutputId).GetData().Decompress();
	FSharedBuffer const ShaderParamsBuf = Record.GetValue(GMaterialIRShaderParamsId).GetData().Decompress();
	FSharedBuffer const EnvBuf          = Record.GetValue(GMaterialIREnvironmentId).GetData().Decompress();

	if (CompOutputBuf.IsNull() || ShaderParamsBuf.IsNull() || EnvBuf.IsNull())
	{
		return false;
	}

	// FMaterialCompilationOutput uses memory-image serialization (matches legacy HLSLMaterialTranslator.cpp:15032-15040).
	FShaderMapPointerTable PointerTable;
	FPlatformTypeLayoutParameters LayoutParams;
	LayoutParams.InitializeForPlatform(TargetPlatform);
	FMemoryReaderView CompOutputReader{ TArrayView<uint8 const>{ (uint8 const*)CompOutputBuf.GetData(), (int32)CompOutputBuf.GetSize() } };
	FMemoryImageObject LoadedContent = FMemoryImageResult::LoadFromArchive(CompOutputReader, StaticGetTypeLayoutDesc<FMaterialCompilationOutput>(), &PointerTable, LayoutParams);
	OutCompilationOutput = *(FMaterialCompilationOutput*)LoadedContent.Object;

	FMemoryReaderView ShaderParamsReader{ TArrayView<uint8 const>{ (uint8 const*)ShaderParamsBuf.GetData(), (int32)ShaderParamsBuf.GetSize() } };
	ShaderParamsReader << OutShaderStringParameters;

	FMemoryReaderView EnvReader{ TArrayView<uint8 const>{ (uint8 const*)EnvBuf.GetData(), (int32)EnvBuf.GetSize() } };
	EnvReader << OutEnvironment;

	return true;
}

static UE::DerivedData::FCacheRecord BuildMIRTranslationRecord(
	const UE::DerivedData::FCacheKey& Key,
	FMaterialCompilationOutput& CompilationOutput,
	TMap<FString, FString>& ShaderStringParameters,
	FShaderCompilerEnvironment& Environment)
{
	using namespace UE::DerivedData;

	FCacheRecordBuilder RecordBuilder{ Key };

	// CompilationOutput: memory-image (matches legacy PushResultsToDDC, HLSLMaterialTranslator.cpp:15059-15074).
	FBufferArchive CompOutputArchive;
	{
		FShaderMapPointerTable PointerTable;
		FMemoryImage MemoryImage;
		MemoryImage.PrevPointerTable = &PointerTable;
		MemoryImage.PointerTable = &PointerTable;
		MemoryImage.TargetLayoutParameters.InitializeForArchive(CompOutputArchive);

		FMemoryImageWriter Writer(MemoryImage);
		Writer.WriteRootObject(&CompilationOutput, StaticGetTypeLayoutDesc<FMaterialCompilationOutput>());

		FMemoryImageResult MemoryImageResult;
		MemoryImage.Flatten(MemoryImageResult, true);
		MemoryImageResult.SaveToArchive(CompOutputArchive);
	}
	// AddValue compresses into its own buffer, so the record outlives the archives.
	RecordBuilder.AddValue(GMaterialIRCompilationOutputId, FSharedBuffer::MakeView(CompOutputArchive.GetData(), CompOutputArchive.Num()));

	FBufferArchive ShaderParamsArchive;
	ShaderParamsArchive << ShaderStringParameters;
	RecordBuilder.AddValue(GMaterialIRShaderParamsId, FSharedBuffer::MakeView(ShaderParamsArchive.GetData(), ShaderParamsArchive.Num()));

	FBufferArchive EnvArchive;
	EnvArchive << Environment;
	RecordBuilder.AddValue(GMaterialIREnvironmentId, FSharedBuffer::MakeView(EnvArchive.GetData(), EnvArchive.Num()));

	return RecordBuilder.Build();
}

bool GetMIRTranslationFromDDC(
	const FIoHash& KeyHash,
	const FMaterial& Material,
	const ITargetPlatform* TargetPlatform,
	FMaterialCompilationOutput& OutCompilationOutput,
	TMap<FString, FString>& OutShaderStringParameters,
	FShaderCompilerEnvironment& OutEnvironment,
	double& OutDeserializeSeconds)
{
	using namespace UE::DerivedData;

	OutDeserializeSeconds = 0.0;

	TOptional<FCacheRecord> Record;
	FRequestOwner RequestOwner{ EPriority::Highest };
	FCacheGetRequest Request;
	Request.Name = GetMIRTranslationRequestName(Material);
	Request.Key = { GMaterialIRTranslationDDCBucket, KeyHash };
	Request.Policy = ECachePolicy::Default;

	GetCache().Get(
		{ Request },
		RequestOwner,
		[&Record](FCacheGetResponse&& Response)
		{
			if (Response.Status == EStatus::Ok)
			{
				Record.Emplace(MoveTemp(Response.Record));
			}
		});

	RequestOwner.Wait();

	if (!Record.IsSet())
	{
		return false;
	}

	const double DeserializeStart = FPlatformTime::Seconds();
	const bool bDecoded = DecodeMIRTranslationRecord(Record.GetValue(), TargetPlatform, OutCompilationOutput, OutShaderStringParameters, OutEnvironment);
	OutDeserializeSeconds = FPlatformTime::Seconds() - DeserializeStart;
	return bDecoded;
}

void PutMIRTranslationToDDC(
	const FIoHash& KeyHash,
	const FMaterial& Material,
	FMaterialCompilationOutput& CompilationOutput,
	TMap<FString, FString>& ShaderStringParameters,
	FShaderCompilerEnvironment& Environment)
{
	using namespace UE::DerivedData;

	FRequestOwner PushOwner{ EPriority::Normal };
	FCachePutRequest PutRequest{
		UE::FSharedString(GetMIRTranslationRequestName(Material)),
		BuildMIRTranslationRecord(FCacheKey{ GMaterialIRTranslationDDCBucket, KeyHash }, CompilationOutput, ShaderStringParameters, Environment),
		ECachePolicy::Default };
	GetCache().Put({ PutRequest }, PushOwner);
	PushOwner.KeepAlive();
}

#endif // WITH_EDITOR

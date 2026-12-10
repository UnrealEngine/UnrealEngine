// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ASDCompileJobList.h"
#include "Utils/ASDShaderIndex.h"
#include "Utils/ASDToolUtil.h"

#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace ASDCore
{

//--------------------------------------------------------------------------------------------------
// JSON field-name constants. Single source of truth for producer and consumer.
//--------------------------------------------------------------------------------------------------

namespace JsonFields
{
	// Top level
	static const TCHAR* Version = TEXT("Version");
	static const TCHAR* Common  = TEXT("Common");
	static const TCHAR* Jobs    = TEXT("Jobs");
	static const TCHAR* PSDBDelivery = TEXT("PSDBDelivery");
	static const TCHAR* Libraries = TEXT("Libraries");
	static const TCHAR* LibraryName = TEXT("Name");
	static const TCHAR* LibraryDir  = TEXT("Dir");
	static const TCHAR* LibraryOnDemandInputsId = TEXT("OnDemandInputsId");

	// Common (application identity -- ASDCore::FApplicationDesc)
	static const TCHAR* AppName       = TEXT("AppName");
	static const TCHAR* ExeFilename   = TEXT("ExeFilename");
	static const TCHAR* ExePath       = TEXT("ExePath");
	static const TCHAR* EngineName    = TEXT("EngineName");
	static const TCHAR* AppVersion    = TEXT("AppVersion");
	static const TCHAR* EngineVersion = TEXT("EngineVersion");

	// Per job
	static const TCHAR* AdapterFamily   = TEXT("AdapterFamily");
	static const TCHAR* ABI             = TEXT("ABI");
	static const TCHAR* SODBPath        = TEXT("SODBPath");
	static const TCHAR* SODBName        = TEXT("SODBName");
	static const TCHAR* OutputPath      = TEXT("OutputPath");
	static const TCHAR* PluginDLL       = TEXT("PluginDLL");
	static const TCHAR* IHV             = TEXT("IHV");
	static const TCHAR* CompilerVersion = TEXT("CompilerVersion");
	static const TCHAR* SODBId            = TEXT("SODBId");
	static const TCHAR* AppProfileVersion = TEXT("AppProfileVersion");
	static const TCHAR* PluginDllHash     = TEXT("PluginDllHash");
	static const TCHAR* CompilerDllHash   = TEXT("CompilerDllHash");
	static const TCHAR* CompileInputsId   = TEXT("CompileInputsId");
}

bool ParsePSDBDelivery(const FString& Text, EPSDBDelivery& OutDelivery)
{
	if (Text.Equals(TEXT("File"), ESearchCase::IgnoreCase))
	{
		OutDelivery = EPSDBDelivery::File;
		return true;
	}
	if (Text.Equals(TEXT("BPT"), ESearchCase::IgnoreCase))
	{
		OutDelivery = EPSDBDelivery::Bpt;
		return true;
	}
	return false;
}

const TCHAR* GetPSDBDeliveryName(EPSDBDelivery Delivery)
{
	switch (Delivery)
	{
	case EPSDBDelivery::File:
		return TEXT("File");
	case EPSDBDelivery::Bpt:
		return TEXT("BPT");
	}
	return TEXT("Unknown");
}

//--------------------------------------------------------------------------------------------------
// Write
//--------------------------------------------------------------------------------------------------

bool WriteASDCompileJobList(const FString& FilePath, const FASDCompileJobList& List, FString& OutError)
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(JsonFields::Version, ASDCompileJobListVersion);

	const TSharedRef<FJsonObject> CommonObj = MakeShared<FJsonObject>();
	// uint64 versions are serialized as decimal strings (JSON numbers are doubles -- lossy at 64 bits).
	CommonObj->SetStringField(JsonFields::AppName,       List.AppDesc.AppName);
	CommonObj->SetStringField(JsonFields::ExeFilename,   List.AppDesc.ExeFilename);
	CommonObj->SetStringField(JsonFields::ExePath,       List.AppDesc.ExePath);
	CommonObj->SetStringField(JsonFields::EngineName,    List.AppDesc.EngineName);
	CommonObj->SetStringField(JsonFields::AppVersion,    FString::Printf(TEXT("%llu"), List.AppDesc.AppVersion));
	CommonObj->SetStringField(JsonFields::EngineVersion, FString::Printf(TEXT("%llu"), List.AppDesc.EngineVersion));
	Root->SetObjectField(JsonFields::Common, CommonObj);
	Root->SetStringField(JsonFields::PSDBDelivery, GetPSDBDeliveryName(List.Delivery));
	if (!List.Libraries.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> LibraryValues;
		for (const FASDCompileJobLibrary& Library : List.Libraries)
		{
			const TSharedRef<FJsonObject> LibraryObj = MakeShared<FJsonObject>();
			LibraryObj->SetStringField(JsonFields::LibraryName, Library.Name);
			LibraryObj->SetStringField(JsonFields::LibraryDir, Library.Dir);
			if (!Library.OnDemandInputsId.IsZero())
			{
				LibraryObj->SetStringField(JsonFields::LibraryOnDemandInputsId, LexToString(Library.OnDemandInputsId));
			}
			LibraryValues.Add(MakeShared<FJsonValueObject>(LibraryObj));
		}
		Root->SetArrayField(JsonFields::Libraries, LibraryValues);
	}

	TArray<TSharedPtr<FJsonValue>> JobsArray;
	JobsArray.Reserve(List.Jobs.Num());
	for (const FASDCompileJobItem& Item : List.Jobs)
	{
		const TSharedRef<FJsonObject> ItemObj = MakeShared<FJsonObject>();
		ItemObj->SetStringField(JsonFields::AdapterFamily,   Item.AdapterFamily);
		ItemObj->SetStringField(JsonFields::ABI,             FString::Printf(TEXT("%llu"), Item.ABI));
		ItemObj->SetStringField(JsonFields::SODBPath,        Item.SODBPath);
		ItemObj->SetStringField(JsonFields::SODBName,        Item.SODBName);
		ItemObj->SetStringField(JsonFields::OutputPath,      Item.OutputPath);
		ItemObj->SetStringField(JsonFields::PluginDLL,       Item.PluginDLL);
		ItemObj->SetStringField(JsonFields::IHV,             Item.IHV);
		ItemObj->SetStringField(JsonFields::CompilerVersion, Item.CompilerVersion);
		ItemObj->SetStringField(JsonFields::SODBId,            LexToString(Item.SODBId));
		ItemObj->SetStringField(JsonFields::AppProfileVersion, FString::Printf(TEXT("%llu"), Item.AppProfileVersion));
		ItemObj->SetStringField(JsonFields::PluginDllHash,     LexToString(Item.PluginDllHash));
		ItemObj->SetStringField(JsonFields::CompilerDllHash,   LexToString(Item.CompilerDllHash));
		ItemObj->SetStringField(JsonFields::CompileInputsId,   LexToString(Item.CompileInputsId));
		JobsArray.Add(MakeShared<FJsonValueObject>(ItemObj));
	}
	Root->SetArrayField(JsonFields::Jobs, JobsArray);

	FString OutputString;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
	FJsonSerializer::Serialize(Root, Writer);

	if (!FFileHelper::SaveStringToFile(OutputString, *FilePath))
	{
		OutError = FString::Printf(TEXT("Failed to write compile job list to: %s"), *FilePath);
		return false;
	}

	return true;
}

//--------------------------------------------------------------------------------------------------
// Read
//--------------------------------------------------------------------------------------------------

bool ReadASDCompileJobList(const FString& FilePath, FASDCompileJobList& OutList, FString& OutError)
{
	OutList = FASDCompileJobList();

	FString FileContent;
	if (!FFileHelper::LoadFileToString(FileContent, *FilePath))
	{
		OutError = FString::Printf(TEXT("Failed to read compile job list: %s"), *FilePath);
		return false;
	}

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(FileContent);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = FString::Printf(TEXT("Failed to parse compile job list JSON: %s"), *FilePath);
		return false;
	}

	double VersionField = 0.0;
	if (!Root->TryGetNumberField(JsonFields::Version, VersionField))
	{
		OutError = FString::Printf(TEXT("Compile job list '%s' is missing the '%s' field"),
			*FilePath, JsonFields::Version);
		return false;
	}
	// JSON numbers are doubles; reject fractional/out-of-range so e.g. 1.1 doesn't truncate to 1.
	if (!FMath::IsFinite(VersionField)
		|| FMath::Floor(VersionField) != VersionField
		|| VersionField < 0.0
		|| VersionField > static_cast<double>(MAX_int32))
	{
		OutError = FString::Printf(
			TEXT("Compile job list '%s' has a non-integer or out-of-range schema version (%f)"),
			*FilePath, VersionField);
		return false;
	}
	const int32 Version = static_cast<int32>(VersionField);
	if (Version != ASDCompileJobListVersion)
	{
		OutError = FString::Printf(
			TEXT("Compile job list '%s' schema version %d is not supported (expected %d); rerun setupcompilejobs"),
			*FilePath, Version, ASDCompileJobListVersion);
		return false;
	}

	FString DeliveryText;
	if (!Root->TryGetStringField(JsonFields::PSDBDelivery, DeliveryText) || !ParsePSDBDelivery(DeliveryText, OutList.Delivery))
	{
		OutError = FString::Printf(TEXT("Compile job list '%s' has a missing or unknown '%s' field (expected File or BPT)"),
			*FilePath, JsonFields::PSDBDelivery);
		return false;
	}

	// Dirs become folder names under the output root and the CDN base path
	if (Root->HasField(JsonFields::Libraries))
	{
		const TArray<TSharedPtr<FJsonValue>>* LibraryValues = nullptr;
		if (!Root->TryGetArrayField(JsonFields::Libraries, LibraryValues))
		{
			OutError = FString::Printf(TEXT("Compile job list '%s': '%s' is not an array"), *FilePath, JsonFields::Libraries);
			return false;
		}
		TSet<FString> Names;   // FString keys compare case-insensitively
		for (const TSharedPtr<FJsonValue>& LibraryValue : *LibraryValues)
		{
			const TSharedPtr<FJsonObject>* LibraryObj = nullptr;
			FASDCompileJobLibrary Library;
			if (!LibraryValue.IsValid() || !LibraryValue->TryGetObject(LibraryObj) || !LibraryObj->IsValid()
				|| !(*LibraryObj)->TryGetStringField(JsonFields::LibraryName, Library.Name)
				|| !(*LibraryObj)->TryGetStringField(JsonFields::LibraryDir, Library.Dir))
			{
				OutError = FString::Printf(TEXT("Compile job list '%s': '%s' holds an entry without Name and Dir"), *FilePath, JsonFields::Libraries);
				return false;
			}
			if ((*LibraryObj)->HasField(JsonFields::LibraryOnDemandInputsId)
				&& (!ASDTool::TryReadJsonHash(*LibraryObj, JsonFields::LibraryOnDemandInputsId, Library.OnDemandInputsId) || Library.OnDemandInputsId.IsZero()))
			{
				OutError = FString::Printf(TEXT("Compile job list '%s': library '%s' has a malformed or zero '%s' field"),
					*FilePath, *Library.Name, JsonFields::LibraryOnDemandInputsId);
				return false;
			}
			if (!ASDCore::IsValidPSDBLibraryName(Library.Name) || !Library.Dir.Equals(ASDTool::ShaderIndex::GetLibraryPublishDir(Library.Name), ESearchCase::CaseSensitive))
			{
				OutError = FString::Printf(TEXT("Compile job list '%s': library '%s' has an invalid name or a Dir ('%s') that is not its publish dir"),
					*FilePath, *Library.Name, *Library.Dir);
				return false;
			}
			bool bAlreadyInSet = false;
			Names.Add(Library.Name, &bAlreadyInSet);
			if (bAlreadyInSet)
			{
				OutError = FString::Printf(TEXT("Compile job list '%s': library '%s' is listed twice"), *FilePath, *Library.Name);
				return false;
			}
			OutList.Libraries.Add(MoveTemp(Library));
		}
	}

	const TSharedPtr<FJsonObject>* CommonObj = nullptr;
	if (!Root->TryGetObjectField(JsonFields::Common, CommonObj) || !CommonObj->IsValid())
	{
		OutError = FString::Printf(TEXT("Compile job list '%s' is missing the '%s' object"),
			*FilePath, JsonFields::Common);
		return false;
	}
	(*CommonObj)->TryGetStringField(JsonFields::AppName,     OutList.AppDesc.AppName);
	(*CommonObj)->TryGetStringField(JsonFields::ExeFilename, OutList.AppDesc.ExeFilename);
	(*CommonObj)->TryGetStringField(JsonFields::ExePath,     OutList.AppDesc.ExePath);
	(*CommonObj)->TryGetStringField(JsonFields::EngineName,  OutList.AppDesc.EngineName);

	// Missing optional versions keep their zero defaults; supplied values must be valid.
	if (((*CommonObj)->HasField(JsonFields::AppVersion)
			&& !ASDTool::TryReadJsonUInt64(*CommonObj, JsonFields::AppVersion, OutList.AppDesc.AppVersion))
		|| ((*CommonObj)->HasField(JsonFields::EngineVersion)
			&& !ASDTool::TryReadJsonUInt64(*CommonObj, JsonFields::EngineVersion, OutList.AppDesc.EngineVersion)))
	{
		OutError = FString::Printf(TEXT("Compile job list '%s': Common has an invalid application or engine version"), *FilePath);
		return false;
	}

	// Embedded-quote check on AppDesc fields. These are interpolated into quoted command-line
	// arguments downstream; an embedded '"' would produce a malformed worker invocation.
	struct FCommonField
	{
		const TCHAR* Name;
		const FString& Value;
	};
	const FCommonField CommonFields[] =
	{
		{ JsonFields::AppName,     OutList.AppDesc.AppName     },
		{ JsonFields::ExeFilename, OutList.AppDesc.ExeFilename },
		{ JsonFields::ExePath,     OutList.AppDesc.ExePath     },
		{ JsonFields::EngineName,  OutList.AppDesc.EngineName  },
	};
	for (const FCommonField& F : CommonFields)
	{
		if (F.Value.Contains(TEXT("\"")))
		{
			OutError = FString::Printf(
				TEXT("Compile job list '%s': Common.%s contains an embedded quote"),
				*FilePath, F.Name);
			return false;
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* JobsArray = nullptr;
	if (!Root->TryGetArrayField(JsonFields::Jobs, JobsArray))
	{
		OutError = FString::Printf(TEXT("Compile job list '%s' is missing the '%s' array"),
			*FilePath, JsonFields::Jobs);
		return false;
	}

	OutList.Jobs.Reserve(JobsArray->Num());
	for (int32 JobIndex = 0; JobIndex < JobsArray->Num(); ++JobIndex)
	{
		const TSharedPtr<FJsonValue>& JobVal = (*JobsArray)[JobIndex];
		const TSharedPtr<FJsonObject>* JobObj = nullptr;
		if (!JobVal.IsValid() || !JobVal->TryGetObject(JobObj) || !JobObj->IsValid())
		{
			OutError = FString::Printf(
				TEXT("Compile job list '%s': job entry %d is not an object"),
				*FilePath, JobIndex);
			return false;
		}

		FASDCompileJobItem Item;
		(*JobObj)->TryGetStringField(JsonFields::AdapterFamily,   Item.AdapterFamily);
		(*JobObj)->TryGetStringField(JsonFields::SODBPath,        Item.SODBPath);
		(*JobObj)->TryGetStringField(JsonFields::SODBName,        Item.SODBName);
		(*JobObj)->TryGetStringField(JsonFields::OutputPath,      Item.OutputPath);
		(*JobObj)->TryGetStringField(JsonFields::PluginDLL,       Item.PluginDLL);
		(*JobObj)->TryGetStringField(JsonFields::IHV,             Item.IHV);
		(*JobObj)->TryGetStringField(JsonFields::CompilerVersion, Item.CompilerVersion);

		const bool bABIValid = ASDTool::TryReadJsonUInt64(*JobObj, JsonFields::ABI, Item.ABI);

		// Required-field validation. Reject here with a clear error rather than failing in the
		// worker with a malformed compile invocation.
		struct FRequiredField
		{
			const TCHAR* Name;
			const FString& Value;
		};
		const FRequiredField RequiredFields[] =
		{
			{ JsonFields::AdapterFamily, Item.AdapterFamily },
			{ JsonFields::SODBPath,      Item.SODBPath      },
			{ JsonFields::OutputPath,    Item.OutputPath    },
			{ JsonFields::PluginDLL,     Item.PluginDLL     },
		};
		for (const FRequiredField& Required : RequiredFields)
		{
			if (Required.Value.IsEmpty())
			{
				OutError = FString::Printf(
					TEXT("Compile job list '%s': job entry %d is missing required field '%s'"),
					*FilePath, JobIndex, Required.Name);
				return false;
			}
			if (Required.Value.Contains(TEXT("\"")))
			{
				OutError = FString::Printf(
					TEXT("Compile job list '%s': job entry %d field '%s' contains an embedded quote"),
					*FilePath, JobIndex, Required.Name);
				return false;
			}
		}
		if (!bABIValid || Item.ABI == 0)
		{
			OutError = FString::Printf(
				TEXT("Compile job list '%s': job entry %d has a missing, non-numeric, or zero '%s' field"),
				*FilePath, JobIndex, JsonFields::ABI);
			return false;
		}

		struct FRequiredHash
		{
			const TCHAR* Name;
			FIoHash& Value;
		};
		const FRequiredHash RequiredHashes[] =
		{
			{ JsonFields::SODBId,          Item.SODBId          },
			{ JsonFields::PluginDllHash,   Item.PluginDllHash   },
			{ JsonFields::CompilerDllHash, Item.CompilerDllHash },
			{ JsonFields::CompileInputsId, Item.CompileInputsId },
		};
		for (const FRequiredHash& Required : RequiredHashes)
		{
			if (!ASDTool::TryReadJsonHash(*JobObj, Required.Name, Required.Value) || Required.Value.IsZero())
			{
				OutError = FString::Printf(
					TEXT("Compile job list '%s': job entry %d has a missing, malformed, or zero '%s' field"),
					*FilePath, JobIndex, Required.Name);
				return false;
			}
		}
		if (!ASDTool::TryReadJsonUInt64(*JobObj, JsonFields::AppProfileVersion, Item.AppProfileVersion))
		{
			OutError = FString::Printf(
				TEXT("Compile job list '%s': job entry %d has a missing or non-numeric '%s' field"),
				*FilePath, JobIndex, JsonFields::AppProfileVersion);
			return false;
		}

		OutList.Jobs.Add(MoveTemp(Item));
	}

	return true;
}

} // namespace ASDCore

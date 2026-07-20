// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ManifestBaker.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"
#include "UObject/Class.h"
#include "UObject/FieldIterator.h"

#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ToolAccessMode.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/ToolsetJson.h"

#if WITH_EDITOR
namespace UE::ToolsetRegistry
{
namespace
{
	// Populates the per-tool entry.
	void BakePerToolEntry(UFunction* Function,
		TSharedPtr<FJsonObject>& OutSchemaObject,
		FToolsetToolManifestEntry& OutEntry)
	{
		static const FName WorldContextKey(TEXT("WorldContext"));

		OutSchemaObject = Internal::ToolsetJson::StructToJsonSchema(Function);

		// Access mode (annotations.accessMode) is emitted into the schema so hosts can gate
		// dispatch, and mirrored onto the entry as a typed field. Defaults to Execute.
		OutEntry.AccessMode = UToolsetDefinition::GetFunctionAccessMode(Function);
		if (OutSchemaObject)
		{
			const TSharedPtr<FJsonObject> Annotations = MakeShared<FJsonObject>();
			Annotations->SetStringField(
				TEXT("accessMode"), ToAccessModeString(OutEntry.AccessMode));
			OutSchemaObject->SetObjectField(TEXT("annotations"), Annotations);
		}

		// FName("") doesn't canonicalize to NAME_None in all paths, so an empty value
		// would bypass the consumer's IsNone() fallback in MaybeSetWorldContextProperty.
		// Skip it.
		const FString WorldContextValue = Function->GetMetaData(WorldContextKey);
		if (!WorldContextValue.IsEmpty())
		{
			OutEntry.WorldContextParamName = FName(*WorldContextValue);
		}

		for (TFieldIterator<FProperty> PropIt(Function); PropIt; ++PropIt)
		{
			FProperty* Param = *PropIt;
			if (!Param->HasAnyPropertyFlags(CPF_Parm) ||
				Param->HasAnyPropertyFlags(CPF_ReturnParm))
			{
				continue;
			}
			const FString DefaultKey =
				FString::Printf(TEXT("CPP_Default_%s"), *Param->GetName());
			if (!Function->HasMetaData(*DefaultKey))
			{
				continue;
			}
			const FString Default = Function->GetMetaData(*DefaultKey);
			if (Default.IsEmpty() ||
				Default.Equals(TEXT("None"), ESearchCase::IgnoreCase) ||
				Default.Equals(TEXT("null"), ESearchCase::IgnoreCase))
			{
				OutEntry.NullableParams.Add(Param->GetFName());
			}
		}
	}
}

FToolsetToolManifestEntry BakeEntryForToolFunction(UFunction* Function)
{
	check(Function);

	FToolsetToolManifestEntry Entry;
	TSharedPtr<FJsonObject> SchemaObject;
	BakePerToolEntry(Function, SchemaObject, Entry);
	if (SchemaObject)
	{
		Entry.JsonSchema = Internal::JsonToString(SchemaObject.ToSharedRef());
	}
	return Entry;
}

FToolsetManifestEntry BakeEntryForToolsetClass(UClass* Class)
{
	check(Class);

	FToolsetManifestEntry Entry;
	Entry.ToolsetClass = FSoftClassPath(Class);
	Entry.Description = Class->GetToolTipText().ToString();

	const FString ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(Class);

	struct FPerToolBake
	{
		FName FunctionName;
		TSharedPtr<FJsonObject> SchemaObject;
		FToolsetToolManifestEntry ToolEntry;
	};
	TArray<FPerToolBake> PerToolBakes;

	for (TFieldIterator<UFunction> FuncIt(Class, EFieldIterationFlags::None); FuncIt; ++FuncIt)
	{
		UFunction* Function = *FuncIt;
		const TValueOrError<bool, FString> IsCallable =
			UToolsetDefinition::IsFunctionAICallable(Function);
		if (IsCallable.HasError())
		{
			UE_LOG(LogToolsetRegistry, Error,
				TEXT("UFunction '%ls' %ls and will not be added as a Tool."),
				*Function->GetPathName(), *IsCallable.GetError());
			continue;
		}
		if (!IsCallable.GetValue())
		{
			continue;
		}

		FPerToolBake Bake;
		Bake.FunctionName = Function->GetFName();
		BakePerToolEntry(Function, Bake.SchemaObject, Bake.ToolEntry);
		Bake.ToolEntry.bRuntimeCallable = UToolsetDefinition::IsFunctionAIRuntimeCallable(Function);
		if (Bake.SchemaObject)
		{
			// StructToJsonSchema names the tool "<ClassName>.<FunctionName>"; rebrand to
			// the qualified toolset name so the agent-facing names match the registry key.
			FString OriginalName;
			if (Bake.SchemaObject->TryGetStringField(TEXT("name"), OriginalName))
			{
				int32 LastDot;
				if (OriginalName.FindLastChar(TCHAR('.'), LastDot))
				{
					const FString FunctionShortName = OriginalName.RightChop(LastDot + 1);
					Bake.SchemaObject->SetStringField(TEXT("name"),
						ToolsetName + TEXT(".") + FunctionShortName);
				}
			}
			Bake.ToolEntry.JsonSchema = Internal::JsonToString(Bake.SchemaObject.ToSharedRef());
		}
		PerToolBakes.Add(MoveTemp(Bake));
	}

	if (PerToolBakes.IsEmpty())
	{
		return Entry;
	}

	TSharedPtr<FJsonObject> ToolsetSchema = MakeShared<FJsonObject>();
	ToolsetSchema->SetStringField(TEXT("name"), ToolsetName);
	if (const UToolsetDefinition* CDO = Cast<UToolsetDefinition>(Class->GetDefaultObject()))
	{
		ToolsetSchema->SetStringField(TEXT("version"), CDO->GetToolsetVersion());
	}
	ToolsetSchema->SetStringField(TEXT("description"), Entry.Description);

	TArray<TSharedPtr<FJsonValue>> ToolsArray;
	for (FPerToolBake& Bake : PerToolBakes)
	{
		if (Bake.SchemaObject)
		{
			ToolsArray.Add(MakeShared<FJsonValueObject>(Bake.SchemaObject));
		}
		Entry.Tools.Add(Bake.FunctionName, MoveTemp(Bake.ToolEntry));
	}
	ToolsetSchema->SetArrayField(TEXT("tools"), ToolsArray);
	Entry.JsonSchema = Internal::JsonToString(ToolsetSchema.ToSharedRef());

	return Entry;
}
}
#endif // WITH_EDITOR

// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/FunctionLibraryToolset.h"

#include "Async/Future.h"
#include "Containers/UnrealString.h"
#include "UObject/FieldIterator.h"
#include "UObject/StrongObjectPtrTemplates.h"

#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/JsonValueOrError.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ObjectFunctionToolCall.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ValueOrErrorFuture.h"

namespace UE::ToolsetRegistry
{

	FFunctionLibraryToolset::FFunctionLibraryToolset(FToolsetManifestEntry&& InEntry) :
		Entry(MoveTemp(InEntry))
	{
		UClass* ResolvedClass = Entry.ToolsetClass.TryLoadClass<UToolsetDefinition>();
		checkf(ResolvedClass,
			TEXT("FFunctionLibraryToolset: could not resolve UToolsetDefinition class %ls "
				 "from the baked manifest entry. The manifest does not match the running code; "
				 "re-cook to regenerate."),
			*Entry.ToolsetClass.ToString());
		ToolsetClass = ResolvedClass;
		ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(ResolvedClass);
		GenerateToolCallObjects();
	}

	bool FFunctionLibraryToolset::IsValid() const
	{
		const TStrongObjectPtr<UClass> Toolset = ToolsetClass.Pin();
		return Toolset && !Toolset->HasAnyClassFlags(CLASS_NewerVersionExists);
	}

	FString FFunctionLibraryToolset::GetToolsetVersion() const
	{
		static const FString UnknownVersion(TEXT("Unknown"));
		TStrongObjectPtr<UClass> Toolset = ToolsetClass.Pin();
		if (!Toolset)
		{
			return UnknownVersion;
		}

		const UToolsetDefinition* ToolsetInterface = Cast<UToolsetDefinition>(Toolset.Get()->GetDefaultObject());
		if (!ensure(ToolsetInterface))
		{
			return UnknownVersion;
		}

		return ToolsetInterface->GetToolsetVersion();
	}

	TArray<FName> FFunctionLibraryToolset::GetToolsToHide() const
	{
		const TStrongObjectPtr<UClass> Toolset = ToolsetClass.Pin();
		if (!Toolset)
		{
			return {};
		}

		const UToolsetDefinition* Definition = Cast<UToolsetDefinition>(Toolset.Get()->GetDefaultObject());
		if (!ensure(Definition))
		{
			return {};
		}

		FToolsetRegistry* Registry = FToolsetRegistry::Get();
		if (Registry == nullptr)
		{
			// No registry (cooked / no-editor): nothing registered, so nothing to hide.
			return {};
		}

		TArray<FName> Hidden;
		for (const TScriptInterface<IToolsetPermissionProvider>& Provider : Registry->GetToolsetPermissionProviders())
		{
			if (Definition->IsToolsetHidden(Provider))
			{
				TArray<FName> EveryTool;
				Entry.Tools.GenerateKeyArray(EveryTool);
				return EveryTool;
			}

			for (const FName& ToolName : Definition->GetToolsToHide(Provider))
			{
				Hidden.AddUnique(ToolName);
			}
		}
		return Hidden;
	}

	FToolsetJsonSchema FFunctionLibraryToolset::GetJsonSchemaInternal() const
	{
		const TArray<FName> Hidden = GetToolsToHide();
		if (Hidden.IsEmpty())
		{
			// Nothing withheld: hand back the baked schema untouched. This is the default state, so
			// the rebuild below only ever runs for a host that restricts something.
			return Entry.JsonSchema.Get();
		}

		const TSharedPtr<FJsonObject>& Object = Entry.JsonSchema.Get().GetJsonObject();
		const TArray<TSharedPtr<FJsonValue>>* SchemaTools = nullptr;
		if (!Object.IsValid() || !Object->TryGetArrayField(TEXT("tools"), SchemaTools))
		{
			return Entry.JsonSchema.Get();
		}

		TArray<TSharedPtr<FJsonValue>> VisibleTools;
		for (const TSharedPtr<FJsonValue>& ToolValue : *SchemaTools)
		{
			const TSharedPtr<FJsonObject>* ToolObject = nullptr;
			FString QualifiedName;
			if (ToolValue->TryGetObject(ToolObject) &&
				(*ToolObject)->TryGetStringField(TEXT("name"), QualifiedName))
			{
				// Schema entries are named "Toolset.Tool"; GetToolsToHide reports bare UFunction names,
				// so match on the qualified name ending in ".ToolName" rather than splitting it apart.
				bool bIsHidden = false;
				for (const FName& HiddenName : Hidden)
				{
					if (QualifiedName.EndsWith(TEXT(".") + HiddenName.ToString(), ESearchCase::IgnoreCase))
					{
						bIsHidden = true;
						break;
					}
				}
				if (bIsHidden)
				{
					continue;
				}
			}
			VisibleTools.Add(ToolValue);
		}

		// Copy so the baked schema keeps every tool for the next caller.
		TSharedRef<FJsonObject> VisibleSchema = MakeShared<FJsonObject>(*Object);
		VisibleSchema->SetArrayField(TEXT("tools"), VisibleTools);
		return FToolsetJsonSchema(VisibleSchema);
	}

	void FFunctionLibraryToolset::GenerateToolCallObjects()
	{
		Tools.Empty();

		TStrongObjectPtr<UClass> Toolset = ToolsetClass.Pin();
		if (!Toolset)
		{
			return;
		}

		UObject* CDO = Toolset->GetDefaultObject();
		check(CDO);

		for (const TPair<FName, FToolsetToolManifestEntry>& Pair : Entry.Tools)
		{
			UFunction* Function = Toolset->FindFunctionByName(Pair.Key);
			if (!Function)
			{
				UE_LOGF(LogToolsetRegistry, Warning,
					"Baked manifest references UFunction '%ls' on toolset '%ls' but the class does not have it. Skipping.",
					*Pair.Key.ToString(), *ToolsetName);
				continue;
			}

			Tools.Add(
				Function->GetName(),
				FObjectFunctionToolCall::Create(
					TNotNull<UObject*>(CDO),
					TNotNull<UFunction*>(Function),
					Pair.Value));
		}
	}

	TFuture<TValueOrError<FString, FString>> FFunctionLibraryToolset::ExecuteToolInternal(
		const FString& ToolName, const FString& JsonInput, FToolCallContext Context)
	{
		using namespace UE::ToolsetRegistry::Internal;

		const TStrongObjectPtr<UClass> Toolset = ToolsetClass.Pin();
		if (!Toolset)
		{
			return FStringValueOrErrorFuture::MakeError(TEXT("Invalid Toolset Class"));
		}

		// A tool the definition withholds must be indistinguishable from one that does not exist,
		// so this reports the same error as an unknown name rather than a distinct "hidden" one.
		if (GetToolsToHide().Contains(FName(*ToolName)))
		{
			return FStringValueOrErrorFuture::MakeError(
				FString::Printf(TEXT("Unknown tool %s"), *ToolName));
		}

		const TSharedPtr<FObjectFunctionToolCall>* ToolCallPtr = Tools.Find(ToolName);
		if (!ToolCallPtr)
		{
			return FStringValueOrErrorFuture::MakeError(
				FString::Printf(TEXT("Unknown tool %s"), *ToolName));
		}

		TSharedPtr<FObjectFunctionToolCall> ToolCall = *ToolCallPtr;
		check(ToolCall);

		FObjectFunctionToolCall::FFunctionInputParamsJson JsonParams;
		JsonParams.Set<FString>(JsonInput);

		// Capture script errors raised by the tool during execution. Note: script errors raised by
		// tools running outside of the game thread will not be captured correctly.
		TSharedPtr<FToolCallExceptionHandler> ExceptionHandler = MakeShared<FToolCallExceptionHandler>();
		ensureAlways(IsInGameThread());

		const FString ToolNameCopy = ToolName;
		return ToolCall->Execute(JsonParams, ExceptionHandler, MoveTemp(Context)).Next(
			[
				Toolset,  // Capture to keep alive.
				ToolCall = ToolCall,
				ExceptionHandler = ExceptionHandler,
				ToolNameCopy = ToolNameCopy
			](FJsonValueOrError&& ToolCallResult) -> TValueOrError<FString, FString>
			{
				ensureAlways(IsInGameThread());
				if (ToolCallResult.HasError())
				{
					return MakeError(ToolCallResult.StealError());
				}
				else if (
					FString ScriptException = ExceptionHandler->GetException();
					!ScriptException.IsEmpty())
				{
					// If the tool raised an error, return that.
					return MakeError(MoveTemp(ScriptException));
				}
				check(ToolCallResult.HasValue());
				TSharedPtr<FJsonValue> ResultValue = ToolCallResult.StealValue();
				if (!ResultValue.IsValid())
				{
					return MakeError(
						FString::Printf(
							TEXT("Unable to serialize result from executing tool %s"),
							*ToolNameCopy));
				}
				return MakeValue(
					UE::ToolsetRegistry::Internal::JsonToString(ResultValue.ToSharedRef()));
			});

	}

	TArray<FString> FFunctionLibraryToolset::GetToolNames() const
	{
		TArray<FString> ToolNames;
		Tools.GenerateKeyArray(ToolNames);
		return ToolNames;
	}

	/*static*/ FString FFunctionLibraryToolset::GetToolsetClassName(const UClass* InClass)
	{
		FString Name;
		if (InClass == nullptr)
		{
			return Name;
		}
		const FString ClassName = InClass->GetName();
		Name = ClassName;
		check(InClass->GetOuter());
		const FString PackageName = InClass->GetOuter()->GetName();
		int32 LastSlashIndex;
		FString QualifierName;
		if (ensure(PackageName.FindLastChar('/', LastSlashIndex)))
		{
			// Convert package name like "/Script/ToolsetRegistry" to a shorter qualifier like
			// "ToolsetRegistry".
			QualifierName = PackageName.RightChop(LastSlashIndex + 1);
			if (QualifierName.EndsWith(FString("_PY")))
			{
				// Special handling for Python packages: convert package name like
				// "/ToolsetRegistry/Python/toolset_registry/tests/demo_toolset_PY" as generated by
				// PyUtil::GetGeneratedTypeOuterAndName, to "toolset_registry.tests.demo_toolset".
				TArray<FString> PackageParts;
				PackageName.ParseIntoArray(PackageParts, TEXT("/"));
				int32 PythonPartIndex;
				if (PackageParts.FindLast(TEXT("Python"), PythonPartIndex))
				{
					PackageParts.RemoveAt(0, PythonPartIndex + 1);
				}
				if (int32 ChopIndex = PackageParts.Last().Find(TEXT("_PY")); ChopIndex != INDEX_NONE)
				{
					PackageParts.Last() = PackageParts.Last().Left(ChopIndex);
				}
				QualifierName = FString::Join(PackageParts, TEXT("."));
			}

			Name = QualifierName + TEXT(".") + ClassName;
		}
		return Name;
	}
}

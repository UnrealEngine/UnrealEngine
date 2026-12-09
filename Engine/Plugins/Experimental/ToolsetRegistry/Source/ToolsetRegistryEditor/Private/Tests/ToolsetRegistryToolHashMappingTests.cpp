// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Tests/FakeToolset.h"
#include "Tests/ToolsetRegistryTestFactory.h"
#include "Tests/ToolsetRegistryTestFlags.h"
#include "ToolsetRegistry/ToolHashMapping.h"
#include "ToolsetRegistry/ToolsetRegistryAnalytics.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ToolsetRegistry
{
	BEGIN_DEFINE_SPEC(FToolsetRegistryToolHashMappingTests, "AIAssistant.ToolsetRegistry.ToolHashMapping", ToolsetRegistryTest::Flags)
	END_DEFINE_SPEC(FToolsetRegistryToolHashMappingTests)

	void FToolsetRegistryToolHashMappingTests::Define()
	{
		It("updates a mapping file with registered tools and preserves historical entries", [this]()
		{
			const TSharedPtr<FToolsetRegistry> Registry = FToolsetRegistryTestFactory::CreateForTesting();
			const TSharedRef<FFakeToolset> Toolset = MakeShared<FFakeToolset>(TEXT("Beta.Nested"));
			Toolset->AddFakeToolCall(TEXT("SecondTool"), MakeFulfilledPromise<TValueOrError<FString, FString>>(MakeValue(FString(FFakeToolset::SUCCESSFUL_RESULT))));
			if (!TestTrue(TEXT("registered test toolset"), Registry->RegisterToolset(Toolset))) { return; }

			const FString Filename = FPaths::CreateTempFilename(*FPaths::AutomationTransientDir(), TEXT("ToolHashMapping"), TEXT(".json"));
			ON_SCOPE_EXIT { IFileManager::Get().Delete(*Filename); };
			const FString HistoricalMapping = TEXT(R"({"tools":{"legacy_tool":{"fullName":"Legacy.Tool"}},"toolsets":{"legacy_toolset":{"toolsetName":"Legacy"}}})");
			if (!TestTrue(TEXT("historical mapping file is saved"), FFileHelper::SaveStringToFile(HistoricalMapping, *Filename))) { return; }

			FToolHashMapping Mapping;
			if (!TestTrue(TEXT("mapping file is updated"), Mapping.UpdateFile(Filename, *Registry))) { return; }

			FString UpdatedMapping;
			if (!TestTrue(TEXT("updated mapping file is read"), FFileHelper::LoadFileToString(UpdatedMapping, *Filename))) { return; }

			TSharedPtr<FJsonObject> Root;
			if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(UpdatedMapping), Root) || !Root.IsValid())
			{
				AddError(TEXT("Cannot parse the updated mapping."));
				return;
			}
			const TSharedPtr<FJsonObject>* Tools = nullptr;
			const TSharedPtr<FJsonObject>* Toolsets = nullptr;
			if (!Root->TryGetObjectField(TEXT("tools"), Tools) || !Tools || !Tools->IsValid() || !Root->TryGetObjectField(TEXT("toolsets"), Toolsets) || !Toolsets || !Toolsets->IsValid())
			{
				AddError(TEXT("The updated mapping must contain tools and toolsets."));
				return;
			}
			TestEqual(TEXT("historical tool and two current tools"), (*Tools)->Values.Num(), 3);
			TestEqual(TEXT("one historical toolset and one current toolset"), (*Toolsets)->Values.Num(), 2);
			const auto TestEntry = [this](const FJsonObject& Entries, const FString& Hash, const TCHAR* Field, const FString& Name)
			{
				const TSharedPtr<FJsonObject>* Entry = nullptr;
				if (Entries.TryGetObjectField(Hash, Entry) && Entry && Entry->IsValid())
				{
					TestEqual(Name, (*Entry)->GetStringField(Field), Name);
				}
				else
				{
					AddError(FString::Printf(TEXT("Missing mapping for '%s'."), *Name));
				}
			};
			TestEntry(**Tools, TEXT("legacy_tool"), TEXT("fullName"), TEXT("Legacy.Tool"));
			TestEntry(**Toolsets, TEXT("legacy_toolset"), TEXT("toolsetName"), TEXT("Legacy"));
			const FString ToolsetName = TEXT("Beta.Nested");
			TestEntry(**Toolsets, LexToString(Analytics::HashIdentifier(ToolsetName)), TEXT("toolsetName"), ToolsetName);
			for (const FString& Name : {FString(TEXT("Beta.Nested.SomeTool")), FString(TEXT("Beta.Nested.SecondTool"))})
			{
				TestEntry(**Tools, LexToString(Analytics::HashIdentifier(Name)), TEXT("fullName"), Name);
			}
		});

		It("keeps an empty mapping for an empty registry", [this]()
		{
			FToolHashMapping Mapping;
			TestEqual(TEXT("no registered tools"), Mapping.AddRegistry(*FToolsetRegistryTestFactory::CreateForTesting()), 0);
			TestTrue(TEXT("optional sections may be missing"), Mapping.MergeFromJson(TEXT(R"({"description":"empty"})")));
			TestEqual(TEXT("no tools"), Mapping.GetToolCount(), 0);
			TestEqual(TEXT("no toolsets"), Mapping.GetToolsetCount(), 0);
		});

		It("rejects malformed JSON", [this]()
		{
			FToolHashMapping Mapping;
			TestFalse(TEXT("parse fails"), Mapping.MergeFromJson(TEXT("{not valid json")));
			AddExpectedMessage(TEXT("Malformed toolsets mapping section"), ELogVerbosity::Warning);
			TestFalse(TEXT("malformed toolset section fails"), Mapping.MergeFromJson(TEXT(R"({"tools":{"valid":{"fullName":"New.Tool"}},"toolsets":[]})")));
			AddExpectedMessage(TEXT("Malformed tools entry under key invalid"), ELogVerbosity::Warning);
			TestFalse(TEXT("malformed tool entry fails"), Mapping.MergeFromJson(TEXT(R"({"tools":{"invalid":{"fullName":123}}})")));
			TestEqual(TEXT("failed merges leave tools unchanged"), Mapping.GetToolCount(), 0);
		});
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS

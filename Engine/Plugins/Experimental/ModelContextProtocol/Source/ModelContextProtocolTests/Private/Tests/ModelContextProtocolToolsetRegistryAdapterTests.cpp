// Copyright Epic Games, Inc. All Rights Reserved.

#include "IModelContextProtocolModule.h"
#include "ModelContextProtocolToolResults.h"
#include "ModelContextProtocolToolsetRegistryAdapter.h"

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "JsonUtils/JsonPointer.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ToolsetRegistry/ToolsetRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ModelContextProtocol::Tests
{
	TSharedPtr<FJsonObject> ParseObject(const FString& JsonString)
	{
		TSharedPtr<FJsonObject> Object;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
		FJsonSerializer::Deserialize(Reader, Object);
		return Object;
	}

	FString SerializeValue(const TSharedPtr<FJsonValue>& Value)
	{
		FString Out;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Value.ToSharedRef(), TEXT(""), Writer);
		return Out;
	}

	TSharedRef<FJsonObject> MakeStringSchema()
	{
		TSharedRef<FJsonObject> Schema = MakeShared<FJsonObject>();
		Schema->SetStringField(TEXT("type"), TEXT("string"));
		return Schema;
	}

	TSharedRef<FJsonObject> MakeMediaStructSchema(const TCHAR* Title)
	{
		TSharedRef<FJsonObject> Schema = MakeShared<FJsonObject>();
		Schema->SetStringField(TEXT("type"), TEXT("object"));
		Schema->SetStringField(TEXT("title"), Title);
		TSharedRef<FJsonObject> Properties = MakeShared<FJsonObject>();
		Properties->SetObjectField(TEXT("MimeType"), MakeStringSchema());
		Properties->SetObjectField(TEXT("Data"), MakeStringSchema());
		Schema->SetObjectField(TEXT("properties"), Properties);
		return Schema;
	}

	TSharedRef<FJsonObject> MakeReturnValueOutputSchema(const TSharedRef<FJsonObject>& ReturnValueSchema)
	{
		TSharedRef<FJsonObject> OutputSchema = MakeShared<FJsonObject>();
		OutputSchema->SetStringField(TEXT("type"), TEXT("object"));
		TSharedRef<FJsonObject> Properties = MakeShared<FJsonObject>();
		Properties->SetObjectField(TEXT("returnValue"), ReturnValueSchema);
		OutputSchema->SetObjectField(TEXT("properties"), Properties);
		return OutputSchema;
	}

	TSharedRef<FJsonObject> MakeMediaJson(const FString& MimeType, const FString& Data)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("mimeType"), MimeType);
		Object->SetStringField(TEXT("data"), Data);
		return Object;
	}

	FString SerializeReturnValueObject(const TSharedRef<FJsonObject>& InnerValue)
	{
		TSharedRef<FJsonObject> Wrapper = MakeShared<FJsonObject>();
		Wrapper->SetObjectField(TEXT("returnValue"), InnerValue);
		FString Out;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Wrapper, Writer);
		return Out;
	}

	FString SerializeReturnValue(const TSharedRef<FJsonValue>& InnerValue)
	{
		TSharedRef<FJsonObject> Wrapper = MakeShared<FJsonObject>();
		Wrapper->SetField(TEXT("returnValue"), InnerValue);
		FString Out;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Wrapper, Writer);
		return Out;
	}

	// Resolves a JSON Pointer (RFC 6901) against the parsed envelope. UE's `FJsonPointer` uses the URI-fragment form (`#/foo/bar`) -- normalize a leading `/` to that.
	TSharedPtr<FJsonValue> ResolvePointer(const TSharedPtr<FJsonObject>& Result, FStringView Path)
	{
		FString Normalized = Path.StartsWith(TEXT('/')) ? FString(TEXT("#")) + FString(Path) : FString(Path);
		TSharedPtr<FJsonValue> Out;
		UE::Json::FJsonPointer(Normalized).TryGet(Result, Out);
		return Out;
	}

	TArray<TSharedPtr<FJsonObject>> ContentBlocksOfType(const TSharedPtr<FJsonObject>& Result, FStringView BlockType)
	{
		TArray<TSharedPtr<FJsonObject>> Out;
		const TArray<TSharedPtr<FJsonValue>>* Content = nullptr;
		if (!Result.IsValid() || !Result->TryGetArrayField(TEXT("content"), Content) || !Content)
		{
			return Out;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Content)
		{
			const TSharedPtr<FJsonObject>* Block = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(Block) || !Block || !Block->IsValid())
			{
				continue;
			}
			FString Type;
			(*Block)->TryGetStringField(TEXT("type"), Type);
			if (Type == BlockType)
			{
				Out.Add(*Block);
			}
		}
		return Out;
	}
}

BEGIN_DEFINE_SPEC(FModelContextProtocolToolsetRegistryAdapterTests, "AIAssistant.ModelContextProtocol.ToolsetRegistryAdapter", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)

	FModelContextProtocolToolResult Transform(const FString& JsonString, const TSharedPtr<FJsonObject>& OutputSchema, const FString& ToolName = TEXT("T"))
	{
		return UE::ModelContextProtocol::Private::MakeMcpResultFromToolsetJson(JsonString, ToolName, OutputSchema);
	}

END_DEFINE_SPEC(FModelContextProtocolToolsetRegistryAdapterTests)

void FModelContextProtocolToolsetRegistryAdapterTests::Define()
{
	using namespace UE::ModelContextProtocol::Tests;

	Describe(TEXT("with no media in the output schema"), [this]
	{
		It(TEXT("returns a TextContent envelope byte-identical to MakeTextResult"), [this]
		{
			TSharedRef<FJsonObject> NonMediaSchema = MakeShared<FJsonObject>();
			NonMediaSchema->SetStringField(TEXT("type"), TEXT("object"));
			NonMediaSchema->SetStringField(TEXT("title"), TEXT("PlainResult"));
			TSharedRef<FJsonObject> Properties = MakeShared<FJsonObject>();
			Properties->SetObjectField(TEXT("Status"), MakeStringSchema());
			NonMediaSchema->SetObjectField(TEXT("properties"), Properties);
			TSharedRef<FJsonObject> OutputSchema = MakeReturnValueOutputSchema(NonMediaSchema);

			TSharedRef<FJsonObject> PayloadInner = MakeShared<FJsonObject>();
			PayloadInner->SetStringField(TEXT("Status"), TEXT("ok"));
			const FString JsonString = SerializeReturnValueObject(PayloadInner);

			FModelContextProtocolToolResult Result = Transform(JsonString, OutputSchema);
			FModelContextProtocolToolResult Expected = UE::ModelContextProtocol::MakeTextResult(JsonString);

			FString ResultJson;
			TSharedRef<TJsonWriter<>> ResultWriter = TJsonWriterFactory<>::Create(&ResultJson);
			FJsonSerializer::Serialize(Result.JsonObject.ToSharedRef(), ResultWriter);
			FString ExpectedJson;
			TSharedRef<TJsonWriter<>> ExpectedWriter = TJsonWriterFactory<>::Create(&ExpectedJson);
			FJsonSerializer::Serialize(Expected.JsonObject.ToSharedRef(), ExpectedWriter);
			TestEqual(TEXT("envelope is byte-identical"), ResultJson, ExpectedJson);
		});

		It(TEXT("returns MakeTextResult fallback when the OutputSchema is null"), [this]
		{
			const FString JsonString = TEXT("{\"returnValue\": {\"Status\": \"ok\"}}");
			FModelContextProtocolToolResult Result = Transform(JsonString, nullptr);
			TestTrue(TEXT("result valid"), Result.JsonObject.IsValid());
			TestEqual(TEXT("text-only content"), ContentBlocksOfType(Result.JsonObject, TEXT("text")).Num(), 1);
			TestEqual(TEXT("no extracted media"), ContentBlocksOfType(Result.JsonObject, TEXT("image")).Num(), 0);
		});
	});

	Describe(TEXT("with a top-level FToolsetImage return type"), [this]
	{
		It(TEXT("extracts the bytes into an ImageContent block and replaces returnValue with a URI"), [this]
		{
			TSharedRef<FJsonObject> OutputSchema = MakeReturnValueOutputSchema(MakeMediaStructSchema(TEXT("ToolsetImage")));
			const FString JsonString = SerializeReturnValueObject(MakeMediaJson(TEXT("image/png"), TEXT("abc123")));

			FModelContextProtocolToolResult Result = Transform(JsonString, OutputSchema, TEXT("CaptureViewport"));

			const TArray<TSharedPtr<FJsonObject>> ImageBlocks = ContentBlocksOfType(Result.JsonObject, TEXT("image"));
			TestEqual(TEXT("one ImageContent block"), ImageBlocks.Num(), 1);
			if (ImageBlocks.Num() == 1)
			{
				FString Mime, Data;
				ImageBlocks[0]->TryGetStringField(TEXT("mimeType"), Mime);
				ImageBlocks[0]->TryGetStringField(TEXT("data"), Data);
				TestEqual(TEXT("mimeType preserved"), Mime, TEXT("image/png"));
				TestEqual(TEXT("base64 data preserved"), Data, TEXT("abc123"));
			}

			TSharedPtr<FJsonValue> ReturnValue = ResolvePointer(Result.JsonObject, TEXT("/structuredContent/returnValue"));
			if (TestTrue(TEXT("returnValue present in structuredContent"), ReturnValue.IsValid()))
			{
				FString Uri;
				const bool bIsString = ReturnValue->TryGetString(Uri);
				TestTrue(TEXT("returnValue is a URI string"), bIsString);
				TestTrue(TEXT("URI starts with urn:toolresult:<Tool>"), Uri.StartsWith(TEXT("urn:toolresult:CaptureViewport:")));
				TestTrue(TEXT("URI ends with the JSON Pointer slot path"), Uri.EndsWith(TEXT(":/returnValue")));
			}
		});
	});

	Describe(TEXT("with FToolsetImage nested in a struct"), [this]
	{
		It(TEXT("extracts the nested slot, leaves sibling fields intact, and stamps the JSON Pointer in the URI"), [this]
		{
			TSharedRef<FJsonObject> InnerSchema = MakeShared<FJsonObject>();
			InnerSchema->SetStringField(TEXT("type"), TEXT("object"));
			InnerSchema->SetStringField(TEXT("title"), TEXT("CaptureResult"));
			TSharedRef<FJsonObject> InnerProps = MakeShared<FJsonObject>();
			InnerProps->SetObjectField(TEXT("Caption"), MakeStringSchema());
			InnerProps->SetObjectField(TEXT("Thumbnail"), MakeMediaStructSchema(TEXT("ToolsetImage")));
			InnerSchema->SetObjectField(TEXT("properties"), InnerProps);
			TSharedRef<FJsonObject> OutputSchema = MakeReturnValueOutputSchema(InnerSchema);

			TSharedRef<FJsonObject> InnerValue = MakeShared<FJsonObject>();
			InnerValue->SetStringField(TEXT("Caption"), TEXT("hello"));
			InnerValue->SetObjectField(TEXT("Thumbnail"), MakeMediaJson(TEXT("image/jpeg"), TEXT("ZmFrZQ==")));
			const FString JsonString = SerializeReturnValueObject(InnerValue);

			FModelContextProtocolToolResult Result = Transform(JsonString, OutputSchema, TEXT("CaptureAsset"));

			TestEqual(TEXT("one ImageContent block"), ContentBlocksOfType(Result.JsonObject, TEXT("image")).Num(), 1);

			TSharedPtr<FJsonValue> Caption = ResolvePointer(Result.JsonObject, TEXT("/structuredContent/returnValue/Caption"));
			if (TestTrue(TEXT("Caption preserved"), Caption.IsValid()))
			{
				FString CaptionString;
				Caption->TryGetString(CaptionString);
				TestEqual(TEXT("Caption value"), CaptionString, TEXT("hello"));
			}

			TSharedPtr<FJsonValue> Thumbnail = ResolvePointer(Result.JsonObject, TEXT("/structuredContent/returnValue/Thumbnail"));
			if (TestTrue(TEXT("Thumbnail slot present"), Thumbnail.IsValid()))
			{
				FString Uri;
				const bool bIsString = Thumbnail->TryGetString(Uri);
				TestTrue(TEXT("Thumbnail is URI string"), bIsString);
				TestTrue(TEXT("URI ends with the JSON Pointer nested path"), Uri.EndsWith(TEXT(":/returnValue/Thumbnail")));
			}
		});
	});

	Describe(TEXT("with FToolsetImage deeply nested"), [this]
	{
		It(TEXT("walks struct-in-struct and emits the URI at the deep path"), [this]
		{
			TSharedRef<FJsonObject> ImageNode = MakeMediaStructSchema(TEXT("ToolsetImage"));

			TSharedRef<FJsonObject> InnerStruct = MakeShared<FJsonObject>();
			InnerStruct->SetStringField(TEXT("type"), TEXT("object"));
			TSharedRef<FJsonObject> InnerProps = MakeShared<FJsonObject>();
			InnerProps->SetObjectField(TEXT("Image"), ImageNode);
			InnerStruct->SetObjectField(TEXT("properties"), InnerProps);

			TSharedRef<FJsonObject> OuterStruct = MakeShared<FJsonObject>();
			OuterStruct->SetStringField(TEXT("type"), TEXT("object"));
			TSharedRef<FJsonObject> OuterProps = MakeShared<FJsonObject>();
			OuterProps->SetObjectField(TEXT("Container"), InnerStruct);
			OuterStruct->SetObjectField(TEXT("properties"), OuterProps);

			TSharedRef<FJsonObject> OutputSchema = MakeReturnValueOutputSchema(OuterStruct);

			TSharedRef<FJsonObject> Container = MakeShared<FJsonObject>();
			Container->SetObjectField(TEXT("Image"), MakeMediaJson(TEXT("image/png"), TEXT("AAAA")));
			TSharedRef<FJsonObject> Outer = MakeShared<FJsonObject>();
			Outer->SetObjectField(TEXT("Container"), Container);
			const FString JsonString = SerializeReturnValueObject(Outer);

			FModelContextProtocolToolResult Result = Transform(JsonString, OutputSchema);
			TestEqual(TEXT("one ImageContent block"), ContentBlocksOfType(Result.JsonObject, TEXT("image")).Num(), 1);

			TSharedPtr<FJsonValue> Slot = ResolvePointer(Result.JsonObject, TEXT("/structuredContent/returnValue/Container/Image"));
			if (TestTrue(TEXT("deep slot present"), Slot.IsValid()))
			{
				FString Uri;
				Slot->TryGetString(Uri);
				TestTrue(TEXT("URI ends with the JSON Pointer deep path"), Uri.EndsWith(TEXT(":/returnValue/Container/Image")));
			}
		});
	});

	Describe(TEXT("with an array of FToolsetImage"), [this]
	{
		It(TEXT("extracts every element, indexes paths by position, and produces a block per element"), [this]
		{
			TSharedRef<FJsonObject> ArraySchema = MakeShared<FJsonObject>();
			ArraySchema->SetStringField(TEXT("type"), TEXT("array"));
			ArraySchema->SetObjectField(TEXT("items"), MakeMediaStructSchema(TEXT("ToolsetImage")));
			TSharedRef<FJsonObject> OutputSchema = MakeReturnValueOutputSchema(ArraySchema);

			TArray<TSharedPtr<FJsonValue>> Array;
			Array.Add(MakeShared<FJsonValueObject>(MakeMediaJson(TEXT("image/png"), TEXT("aaaa"))));
			Array.Add(MakeShared<FJsonValueObject>(MakeMediaJson(TEXT("image/jpeg"), TEXT("bbbb"))));
			const FString JsonString = SerializeReturnValue(MakeShared<FJsonValueArray>(Array));

			FModelContextProtocolToolResult Result = Transform(JsonString, OutputSchema);

			const TArray<TSharedPtr<FJsonObject>> ImageBlocks = ContentBlocksOfType(Result.JsonObject, TEXT("image"));
			TestEqual(TEXT("two ImageContent blocks"), ImageBlocks.Num(), 2);
			if (ImageBlocks.Num() == 2)
			{
				FString FirstMime, SecondMime;
				ImageBlocks[0]->TryGetStringField(TEXT("mimeType"), FirstMime);
				ImageBlocks[1]->TryGetStringField(TEXT("mimeType"), SecondMime);
				TestEqual(TEXT("first mime"), FirstMime, TEXT("image/png"));
				TestEqual(TEXT("second mime"), SecondMime, TEXT("image/jpeg"));
			}

			TSharedPtr<FJsonValue> Slot0 = ResolvePointer(Result.JsonObject, TEXT("/structuredContent/returnValue/0"));
			TSharedPtr<FJsonValue> Slot1 = ResolvePointer(Result.JsonObject, TEXT("/structuredContent/returnValue/1"));
			FString Uri0, Uri1;
			if (TestTrue(TEXT("slot 0 present"), Slot0.IsValid())) Slot0->TryGetString(Uri0);
			if (TestTrue(TEXT("slot 1 present"), Slot1.IsValid())) Slot1->TryGetString(Uri1);
			TestTrue(TEXT("slot 0 URI uses JSON Pointer index"), Uri0.EndsWith(TEXT(":/returnValue/0")));
			TestTrue(TEXT("slot 1 URI uses JSON Pointer index"), Uri1.EndsWith(TEXT(":/returnValue/1")));
		});
	});

	Describe(TEXT("with multiple sibling media slots of different mimeTypes"), [this]
	{
		It(TEXT("preserves each slot's mimeType on its corresponding extracted block"), [this]
		{
			TSharedRef<FJsonObject> InnerSchema = MakeShared<FJsonObject>();
			InnerSchema->SetStringField(TEXT("type"), TEXT("object"));
			TSharedRef<FJsonObject> InnerProps = MakeShared<FJsonObject>();
			InnerProps->SetObjectField(TEXT("Png"), MakeMediaStructSchema(TEXT("ToolsetImage")));
			InnerProps->SetObjectField(TEXT("Jpeg"), MakeMediaStructSchema(TEXT("ToolsetImage")));
			InnerSchema->SetObjectField(TEXT("properties"), InnerProps);
			TSharedRef<FJsonObject> OutputSchema = MakeReturnValueOutputSchema(InnerSchema);

			TSharedRef<FJsonObject> InnerValue = MakeShared<FJsonObject>();
			InnerValue->SetObjectField(TEXT("Png"), MakeMediaJson(TEXT("image/png"), TEXT("AA==")));
			InnerValue->SetObjectField(TEXT("Jpeg"), MakeMediaJson(TEXT("image/jpeg"), TEXT("BB==")));
			const FString JsonString = SerializeReturnValueObject(InnerValue);

			FModelContextProtocolToolResult Result = Transform(JsonString, OutputSchema);

			TSet<FString> SeenMimes;
			for (const TSharedPtr<FJsonObject>& Block : ContentBlocksOfType(Result.JsonObject, TEXT("image")))
			{
				FString Mime;
				Block->TryGetStringField(TEXT("mimeType"), Mime);
				SeenMimes.Add(Mime);
			}
			TestTrue(TEXT("PNG block emitted"), SeenMimes.Contains(TEXT("image/png")));
			TestTrue(TEXT("JPEG block emitted"), SeenMimes.Contains(TEXT("image/jpeg")));
		});
	});

	Describe(TEXT("when a marked slot's runtime value is malformed"), [this]
	{
		It(TEXT("fails the whole call via MakeErrorResult; no partial extraction"), [this]
		{
			TSharedRef<FJsonObject> OutputSchema = MakeReturnValueOutputSchema(MakeMediaStructSchema(TEXT("ToolsetImage")));
			TSharedRef<FJsonObject> InnerValue = MakeShared<FJsonObject>();
			InnerValue->SetStringField(TEXT("mimeType"), TEXT("image/png"));
			InnerValue->SetStringField(TEXT("data"), TEXT(""));  // empty
			const FString JsonString = SerializeReturnValueObject(InnerValue);

			FModelContextProtocolToolResult Result = Transform(JsonString, OutputSchema);
			if (TestTrue(TEXT("result valid"), Result.JsonObject.IsValid()))
			{
				bool bIsError = false;
				Result.JsonObject->TryGetBoolField(TEXT("isError"), bIsError);
				TestTrue(TEXT("isError set"), bIsError);
			}
			TestEqual(TEXT("no ImageContent emitted"), ContentBlocksOfType(Result.JsonObject, TEXT("image")).Num(), 0);
		});
	});

	Describe(TEXT("URI uniqueness"), [this]
	{
		It(TEXT("two consecutive calls with identical inputs produce different URIs (per-call correlation id)"), [this]
		{
			TSharedRef<FJsonObject> OutputSchema = MakeReturnValueOutputSchema(MakeMediaStructSchema(TEXT("ToolsetImage")));
			const FString JsonString = SerializeReturnValueObject(MakeMediaJson(TEXT("image/png"), TEXT("XX==")));

			FModelContextProtocolToolResult ResultA = Transform(JsonString, OutputSchema);
			FModelContextProtocolToolResult ResultB = Transform(JsonString, OutputSchema);

			TSharedPtr<FJsonValue> SlotA = ResolvePointer(ResultA.JsonObject, TEXT("/structuredContent/returnValue"));
			TSharedPtr<FJsonValue> SlotB = ResolvePointer(ResultB.JsonObject, TEXT("/structuredContent/returnValue"));
			FString UriA, UriB;
			if (SlotA.IsValid()) SlotA->TryGetString(UriA);
			if (SlotB.IsValid()) SlotB->TryGetString(UriB);
			TestNotEqual(TEXT("URIs differ between calls"), UriA, UriB);
		});
	});

	Describe(TEXT("with a null at the only declared media slot"), [this]
	{
		It(TEXT("skips the slot with a Warning and falls back to MakeTextResult (no extraction error, no ImageContent)"), [this]
		{
			TSharedRef<FJsonObject> InnerSchema = MakeShared<FJsonObject>();
			InnerSchema->SetStringField(TEXT("type"), TEXT("object"));
			TSharedRef<FJsonObject> InnerProps = MakeShared<FJsonObject>();
			InnerProps->SetObjectField(TEXT("Caption"), MakeStringSchema());
			InnerProps->SetObjectField(TEXT("Thumbnail"), MakeMediaStructSchema(TEXT("ToolsetImage")));
			InnerSchema->SetObjectField(TEXT("properties"), InnerProps);
			TSharedRef<FJsonObject> OutputSchema = MakeReturnValueOutputSchema(InnerSchema);

			TSharedRef<FJsonObject> InnerValue = MakeShared<FJsonObject>();
			InnerValue->SetStringField(TEXT("Caption"), TEXT("hello"));
			InnerValue->SetField(TEXT("Thumbnail"), MakeShared<FJsonValueNull>());
			const FString JsonString = SerializeReturnValueObject(InnerValue);

			AddExpectedError(TEXT("emitted null at media slot"), EAutomationExpectedErrorFlags::Contains, 1);
			AddExpectedError(TEXT("declared media slot.*but populated none"), EAutomationExpectedErrorFlags::Contains, 1);

			FModelContextProtocolToolResult Result = Transform(JsonString, OutputSchema);

			TestEqual(TEXT("no ImageContent emitted"), ContentBlocksOfType(Result.JsonObject, TEXT("image")).Num(), 0);
			TestEqual(TEXT("text content fallback"), ContentBlocksOfType(Result.JsonObject, TEXT("text")).Num(), 1);
			bool bIsError = false;
			Result.JsonObject->TryGetBoolField(TEXT("isError"), bIsError);
			TestFalse(TEXT("call is not an error"), bIsError);
		});
	});

	Describe(TEXT("with a null alongside a populated media slot"), [this]
	{
		It(TEXT("skips the null with a Warning, extracts the populated slot, and preserves the null in structuredContent"), [this]
		{
			TSharedRef<FJsonObject> InnerSchema = MakeShared<FJsonObject>();
			InnerSchema->SetStringField(TEXT("type"), TEXT("object"));
			TSharedRef<FJsonObject> InnerProps = MakeShared<FJsonObject>();
			InnerProps->SetObjectField(TEXT("Png"), MakeMediaStructSchema(TEXT("ToolsetImage")));
			InnerProps->SetObjectField(TEXT("Jpeg"), MakeMediaStructSchema(TEXT("ToolsetImage")));
			InnerSchema->SetObjectField(TEXT("properties"), InnerProps);
			TSharedRef<FJsonObject> OutputSchema = MakeReturnValueOutputSchema(InnerSchema);

			TSharedRef<FJsonObject> InnerValue = MakeShared<FJsonObject>();
			InnerValue->SetObjectField(TEXT("Png"), MakeMediaJson(TEXT("image/png"), TEXT("AA==")));
			InnerValue->SetField(TEXT("Jpeg"), MakeShared<FJsonValueNull>());
			const FString JsonString = SerializeReturnValueObject(InnerValue);

			AddExpectedError(TEXT("emitted null at media slot"), EAutomationExpectedErrorFlags::Contains, 1);

			FModelContextProtocolToolResult Result = Transform(JsonString, OutputSchema);

			TestEqual(TEXT("one ImageContent block extracted"), ContentBlocksOfType(Result.JsonObject, TEXT("image")).Num(), 1);

			TSharedPtr<FJsonValue> PngSlot = ResolvePointer(Result.JsonObject, TEXT("/structuredContent/returnValue/Png"));
			if (TestTrue(TEXT("Png slot present"), PngSlot.IsValid()))
			{
				FString Uri;
				TestTrue(TEXT("Png is URI string"), PngSlot->TryGetString(Uri));
				TestTrue(TEXT("Png URI ends with the JSON Pointer path"), Uri.EndsWith(TEXT(":/returnValue/Png")));
			}

			TSharedPtr<FJsonValue> JpegSlot = ResolvePointer(Result.JsonObject, TEXT("/structuredContent/returnValue/Jpeg"));
			if (TestTrue(TEXT("Jpeg slot present"), JpegSlot.IsValid()))
			{
				TestEqual(TEXT("Jpeg slot remains JSON null"), static_cast<int32>(JpegSlot->Type), static_cast<int32>(EJson::Null));
			}
		});
	});

	Describe(TEXT("OnGatherInstructions"), [this]
	{
		It(TEXT("forwards the toolset registry instructions to the MCP module"), [this]
		{
			UE::ToolsetRegistry::FToolsetRegistry* Registry = UE::ToolsetRegistry::FToolsetRegistry::Get();
			const IModelContextProtocolModule* Module = IModelContextProtocolModule::Get();
			if (!TestNotNull(TEXT("Registry"), Registry) || !TestNotNull(TEXT("Module"), Module))
			{
				return;
			}

			const FDelegateHandle Handle = Registry->OnGatherInstructions().AddLambda([](TArray<FString>& OutInstructions)
			{
				OutInstructions.Add(TEXT("Registry instruction"));
			});
			ON_SCOPE_EXIT
			{
				Registry->OnGatherInstructions().Remove(Handle);
			};

			TestTrue(TEXT("MCP instructions contain the registry instruction"), Module->GatherInstructions().Contains(TEXT("Registry instruction")));
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS

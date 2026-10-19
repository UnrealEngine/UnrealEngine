// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolToolUtils.h"
#include "ModelContextProtocolToolResults.h"
#include "ModelContextProtocolMetaData.h"
#include "Mocks/MockToolsetDefinition.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Actor.h"
#include "Sound/SoundWave.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FModelContextProtocolToolUtilsTests, "AIAssistant.ModelContextProtocol.ToolUtils", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolToolUtilsTests)

void FModelContextProtocolToolUtilsTests::Define()
{
	using namespace UE::ModelContextProtocol;

	Describe("GetToolInputJsonSchema", [this]()
	{
		for (const bool bSkipWorldContext : {false, true})
		{
			It(bSkipWorldContext ? "excludes the automatic world context parameter" : "keeps input parameters without return parameters", [this, bSkipWorldContext]()
			{
				UFunction* Function = UMockToolsetDefinition::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UMockToolsetDefinition, Add));
				TestNotNull(TEXT("the reflected function exists"), Function);
				if (Function == nullptr) { return; }
				FModelContextProtocolFunctionMetaData Metadata;
				if (bSkipWorldContext) { Metadata.WorldContext = TEXT("A"); }
				const TSharedPtr<FJsonObject> Schema = GetToolInputJsonSchema(Function, bSkipWorldContext ? &Metadata : nullptr);
				TestTrue(TEXT("input schema exists"), Schema.IsValid());
				if (!Schema.IsValid()) { return; }
				const TSharedPtr<FJsonObject>* Properties = nullptr;
				TestTrue(TEXT("input properties exist"), Schema->TryGetObjectField(TEXT("properties"), Properties));
				if (Properties == nullptr || !Properties->IsValid()) { return; }
				TestEqual(TEXT("world context filtering preserves other inputs"), (*Properties)->Values.Contains(TEXT("A")), !bSkipWorldContext);
				TestTrue(TEXT("the second input remains"), (*Properties)->Values.Contains(TEXT("B")));
				TestFalse(TEXT("return parameters stay excluded"), (*Properties)->Values.Contains(TEXT("ReturnValue")));
				TestFalse(TEXT("the helper returns input schema rather than its envelope"), Schema->HasField(TEXT("outputSchema")));
			});
		}
	});

	Describe("GetToolResultType", [this]()
	{
		It("should return None for nullptr property", [this]()
		{
			TSharedPtr<FJsonObject> OutSchema;
			EModelContextProtocolToolResultType Result = GetToolResultType(nullptr, nullptr, OutSchema);
			TestEqual("Should return None", Result, EModelContextProtocolToolResultType::None);
		});

		It("should return Text for FStrProperty", [this]()
		{
			// Find an FStrProperty from a known UStruct (AActor has many string properties)
			FProperty* StringProperty = nullptr;
			if (TFieldIterator<FStrProperty> It(AActor::StaticClass()); It)
			{
				StringProperty = *It;
			}
			if (!TestNotNull("Should find an FStrProperty on AActor", StringProperty)) { return; }

			TSharedPtr<FJsonObject> OutSchema;
			EModelContextProtocolToolResultType Result = GetToolResultType(StringProperty, nullptr, OutSchema);
			TestEqual("Should return Text for FStrProperty", Result, EModelContextProtocolToolResultType::Text);
		});

		It("should return Image for UTexture2D object property", [this]()
		{
			// Search all loaded classes for an FObjectProperty with PropertyClass == UTexture2D
			FObjectProperty* TextureProperty = nullptr;
			for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
			{
				for (TFieldIterator<FObjectProperty> PropIt(*ClassIt, EFieldIteratorFlags::ExcludeSuper); PropIt; ++PropIt)
				{
					if (PropIt->PropertyClass == UTexture2D::StaticClass())
					{
						TextureProperty = *PropIt;
						break;
					}
				}
				if (TextureProperty) { break; }
			}

			if (!TestNotNull("Should find a UTexture2D object property on any loaded class", TextureProperty)) { return; }

			TSharedPtr<FJsonObject> OutSchema;
			EModelContextProtocolToolResultType Result = GetToolResultType(TextureProperty, nullptr, OutSchema);
			TestEqual("Should return Image for UTexture2D property", Result, EModelContextProtocolToolResultType::Image);
		});

		It("should return StructuredContent for struct properties that are not text/image/audio", [this]()
		{
			// Find a property that is not string, not UTexture2D, not USoundWave
			FProperty* StructProperty = nullptr;
			if (TFieldIterator<FStructProperty> It(AActor::StaticClass()); It)
			{
				StructProperty = *It;
			}
			if (!TestNotNull("Should find a struct property on AActor", StructProperty)) { return; }

			TSharedPtr<FJsonObject> OutSchema;
			EModelContextProtocolToolResultType Result = GetToolResultType(StructProperty, nullptr, OutSchema);
			TestEqual("Should return StructuredContent for struct property", Result, EModelContextProtocolToolResultType::StructuredContent);
		});

		It("should return Text for FSoftObjectProperty", [this]()
		{
			FProperty* SoftObjectProperty = nullptr;
			for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
			{
				if (TFieldIterator<FSoftObjectProperty> PropIt(*ClassIt, EFieldIteratorFlags::ExcludeSuper); PropIt)
				{
					SoftObjectProperty = *PropIt;
				}
				if (SoftObjectProperty) { break; }
			}

			if (!TestNotNull("Should find a FSoftObjectProperty on any loaded class", SoftObjectProperty)) { return; }

			TSharedPtr<FJsonObject> OutSchema;
			EModelContextProtocolToolResultType Result = GetToolResultType(SoftObjectProperty, nullptr, OutSchema);
			TestEqual("Should return Text for FSoftObjectProperty", Result, EModelContextProtocolToolResultType::Text);
		});

		It("should populate OutSchema for StructuredContent results", [this]()
		{
			FProperty* StructProperty = nullptr;
			if (TFieldIterator<FStructProperty> It(AActor::StaticClass()); It)
			{
				StructProperty = *It;
			}
			if (!TestNotNull("Should find a struct property", StructProperty)) { return; }

			TSharedPtr<FJsonObject> OutSchema;
			GetToolResultType(StructProperty, nullptr, OutSchema);
			TestTrue("OutSchema should be populated for StructuredContent", OutSchema.IsValid());
		});

		It("should not populate OutSchema for Text results", [this]()
		{
			FProperty* StringProperty = nullptr;
			if (TFieldIterator<FStrProperty> It(AActor::StaticClass()); It)
			{
				StringProperty = *It;
			}
			if (!TestNotNull("Should find a string property", StringProperty)) { return; }

			TSharedPtr<FJsonObject> OutSchema;
			GetToolResultType(StringProperty, nullptr, OutSchema);
			TestFalse("OutSchema should not be populated for Text", OutSchema.IsValid());
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS

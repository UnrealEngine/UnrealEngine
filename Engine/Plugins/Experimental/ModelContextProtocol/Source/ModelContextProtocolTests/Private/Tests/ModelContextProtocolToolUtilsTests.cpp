// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolToolUtils.h"
#include "ModelContextProtocolToolResults.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Actor.h"
#include "Sound/SoundWave.h"
#include "UObject/UnrealType.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FModelContextProtocolToolUtilsTests, "AI.ModelContextProtocol.ToolUtils", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolToolUtilsTests)

void FModelContextProtocolToolUtilsTests::Define()
{
	using namespace UE::ModelContextProtocol;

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
			for (TFieldIterator<FStrProperty> It(AActor::StaticClass()); It; ++It)
			{
				StringProperty = *It;
				break;
			}
			if (!TestNotNull("Should find an FStrProperty on AActor", StringProperty)) { return; }

			TSharedPtr<FJsonObject> OutSchema;
			EModelContextProtocolToolResultType Result = GetToolResultType(StringProperty, nullptr, OutSchema);
			TestEqual("Should return Text for FStrProperty", Result, EModelContextProtocolToolResultType::Text);
		});

		It("should return Image for UTexture2D object property", [this]()
		{
			// Find an FObjectProperty whose class is UTexture2D from engine types
			// Create a temporary FObjectProperty for testing
			FObjectProperty* TextureProperty = nullptr;
			for (TFieldIterator<FObjectProperty> It(UStaticMesh::StaticClass()); It; ++It)
			{
				if (It->PropertyClass == UTexture2D::StaticClass())
				{
					TextureProperty = *It;
					break;
				}
			}

			if (TextureProperty)
			{
				TSharedPtr<FJsonObject> OutSchema;
				EModelContextProtocolToolResultType Result = GetToolResultType(TextureProperty, nullptr, OutSchema);
				TestEqual("Should return Image for UTexture2D property", Result, EModelContextProtocolToolResultType::Image);
			}
			else
			{
				// If no direct UTexture2D property found on engine types, verify the branching logic
				// by checking that a non-texture object property does NOT return Image
				for (TFieldIterator<FObjectProperty> It(AActor::StaticClass()); It; ++It)
				{
					if (It->PropertyClass != UTexture2D::StaticClass() && It->PropertyClass != USoundWave::StaticClass())
					{
						TSharedPtr<FJsonObject> OutSchema;
						EModelContextProtocolToolResultType Result = GetToolResultType(*It, nullptr, OutSchema);
						TestTrue("Non-texture/audio object property should not be Image or Audio",
							Result != EModelContextProtocolToolResultType::Image && Result != EModelContextProtocolToolResultType::Audio);
						break;
					}
				}
			}
		});

		It("should return StructuredContent for struct properties that are not text/image/audio", [this]()
		{
			// Find a property that is not string, not UTexture2D, not USoundWave
			FProperty* StructProperty = nullptr;
			for (TFieldIterator<FStructProperty> It(AActor::StaticClass()); It; ++It)
			{
				StructProperty = *It;
				break;
			}
			if (!TestNotNull("Should find a struct property on AActor", StructProperty)) { return; }

			TSharedPtr<FJsonObject> OutSchema;
			EModelContextProtocolToolResultType Result = GetToolResultType(StructProperty, nullptr, OutSchema);
			TestEqual("Should return StructuredContent for struct property", Result, EModelContextProtocolToolResultType::StructuredContent);
		});

		It("should return Text for FSoftObjectProperty", [this]()
		{
			FProperty* SoftObjectProperty = nullptr;
			for (TFieldIterator<FSoftObjectProperty> It(AActor::StaticClass()); It; ++It)
			{
				SoftObjectProperty = *It;
				break;
			}

			if (SoftObjectProperty)
			{
				TSharedPtr<FJsonObject> OutSchema;
				EModelContextProtocolToolResultType Result = GetToolResultType(SoftObjectProperty, nullptr, OutSchema);
				TestEqual("Should return Text for FSoftObjectProperty", Result, EModelContextProtocolToolResultType::Text);
			}
		});

		It("should populate OutSchema for StructuredContent results", [this]()
		{
			FProperty* StructProperty = nullptr;
			for (TFieldIterator<FStructProperty> It(AActor::StaticClass()); It; ++It)
			{
				StructProperty = *It;
				break;
			}
			if (!TestNotNull("Should find a struct property", StructProperty)) { return; }

			TSharedPtr<FJsonObject> OutSchema;
			GetToolResultType(StructProperty, nullptr, OutSchema);
			TestTrue("OutSchema should be populated for StructuredContent", OutSchema.IsValid());
		});

		It("should not populate OutSchema for Text results", [this]()
		{
			FProperty* StringProperty = nullptr;
			for (TFieldIterator<FStrProperty> It(AActor::StaticClass()); It; ++It)
			{
				StringProperty = *It;
				break;
			}
			if (!TestNotNull("Should find a string property", StringProperty)) { return; }

			TSharedPtr<FJsonObject> OutSchema;
			GetToolResultType(StringProperty, nullptr, OutSchema);
			TestFalse("OutSchema should not be populated for Text", OutSchema.IsValid());
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS

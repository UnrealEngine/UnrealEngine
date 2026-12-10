// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FJsonObject;
class UCharacterTattooBuilderSurfaceData;
class UTexture2D;
struct FCharacterTattooBuilderState;

/**
 * Test-only reader of the prototype's recipe documents (schema 1 recipe.Recipe, schema 2 mixed_recipe.MixedRecipe, schema 3
 * skin_recipe.SkinRecipe), so prototype fixtures and golden values replay through the native tool.
 * There is no shipped migration: this lives in the tests only.
 *
 * It rejects every document the prototype rejects, each with a message, then maps the layers:
 * UV layers -> Kind UV on the region's surface, stamps -> Kind Stamp with the anchor on the primary region's surface.
 * Known differences: JSON numbers are doubles here, so an integral float ("1.0") passes where Python wants an int; schema-1 names
 * must be JSON scalars (Python takes any value).
 */
namespace UE::CharacterEditTools::Tattoo::Tests
{
	struct FPrototypeRecipeContext
	{
		/** Body surface data used to check schema-1/2 layout_id/reference_revision and schema-3 body profile layout_id/layout_revision. Null skips the check. */
		const UCharacterTattooBuilderSurfaceData* BodySurfaceData = nullptr;
		/** Surface names the regions map to (e.g. body -> "Body", face -> "Face"). */
		FName BodySurface = TEXT("Body");
		FName FaceSurface = TEXT("Face");
		/** Loads "/Game/..." artwork; tests pass an in-memory map (path -> texture). Missing -> error naming the path. Unset: LoadObject. */
		TFunction<UTexture2D*(const FString&)> LoadArtwork;
		/** Prototype anchor/reference revision -> native surface TopologyRevision (filled by the stamp tests; empty = stamps refused). */
		TMap<FString, FString> AnchorRevisionMap;
	};

	class FPrototypeRecipeConverter
	{
	public:
		/** Dispatch on "schema" like document.read (non-int or bool schema rejected). OutState is only written on success. */
		static bool Convert(const FString& InJson, const FPrototypeRecipeContext& InContext, FCharacterTattooBuilderState& OutState, FText& OutError);
		static bool ConvertSchema1(const TSharedRef<FJsonObject>& InObject, const FPrototypeRecipeContext& InContext, FCharacterTattooBuilderState& OutState, FText& OutError);
		static bool ConvertSchema2(const TSharedRef<FJsonObject>& InObject, const FPrototypeRecipeContext& InContext, FCharacterTattooBuilderState& OutState, FText& OutError);
		static bool ConvertSchema3(const TSharedRef<FJsonObject>& InObject, const FPrototypeRecipeContext& InContext, FCharacterTattooBuilderState& OutState, FText& OutError);

		/** skin_recipe.SkinReference.fingerprint(): sha256 hex of the canonical JSON (sorted keys, compact, ensure_ascii) of a reference object. */
		static FString FingerprintReference(const FJsonObject& InReference);
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/SpatialConverter.h"

#include "TransformConverter.generated.h"

/// Represents a 3D transformation with optional location, rotation, and scale.
/// Unset fields mean "identity" when creating objects and "don't change" when modifying existing ones.
USTRUCT(BlueprintType, MinimalAPI)
struct FToolsetTransform
{
	GENERATED_BODY()
public:
	/// The world-space location, always in engine (FRU) space. LUF conversion happens only at the
	/// JSON boundary (see FToolsetTransformConverter::BuildJsonObject/ParseJsonObject).
	UPROPERTY(BlueprintReadWrite, Category = "Transform")
	TOptional<FVector> Location;

	/// The world-space rotation, always in engine (FRU) space, the same as Location.
	UPROPERTY(BlueprintReadWrite, Category = "Transform")
	TOptional<FRotator> Rotation;

	/// The scale, always in engine (FRU) space. Its JSON fields relabel the same as Location's, but
	/// the value is never negated: a scale isn't directional.
	UPROPERTY(BlueprintReadWrite, Category = "Transform")
	TOptional<FVector> Scale;
};

namespace UE::ToolsetRegistry
{
	/// Converts FTransform properties to/from JSON using optional translation, rotation, and scale
	/// fields, matching the semantics of the Python Transform struct's to_ue / from_ue methods.
	class FToolsetTransformConverter : public FSpatialConverter
	{
	public:
		virtual FString GetName() const override;

		virtual bool CanConvertProperty(TNotNull<const FProperty*> Property) override;

		virtual TSharedPtr<FJsonObject> PropertyToJsonSchema(
			TNotNull<const FProperty*> Property) override;

		virtual TSharedPtr<FJsonValue> PropertyToDefault(
			TNotNull<const FProperty*> Property, const FString& DefaultString) override;

		virtual TSharedPtr<FJsonValue> PropertyToJsonData(
			TNotNull<FProperty*> Property, const void* Value) override;

		virtual bool JsonDataToProperty(
			const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
			void* OutValue, const FToolsetJsonImportContext& Context) override;

	private:
		// Equivalent to Python's to_ue: applies set fields on top of Base, leaves unset fields
		// at their Base values.
		static FTransform ToUE(const FToolsetTransform& Transform,
			const FTransform& Base = FTransform::Identity);

		// Equivalent to Python's from_ue: always populates all three fields from the transform.
		static FToolsetTransform FromUE(const FTransform& Transform);

		// Converts a FToolsetTransform to/from its JSON representation: an object with optional
		// "location", "rotation", and "scale" fields.
		static TSharedPtr<FJsonObject> BuildJsonObject(const FToolsetTransform& Transform);
		static bool ParseJsonObject(
			const TSharedPtr<FJsonObject>& JsonObject, FToolsetTransform& OutTransform,
			TArray<FJsonImportDiagnostic>* OutDiagnostics);
	};
}

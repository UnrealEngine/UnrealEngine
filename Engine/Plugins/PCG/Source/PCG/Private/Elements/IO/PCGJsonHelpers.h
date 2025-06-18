// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Metadata/PCGMetadataAttributeTraits.h"

#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace PCG::Json
{
	namespace Constants
	{
		struct FCustomExportVersion
		{
			enum Type
			{
				InitialVersion = 0,

				// New versions can be added above this line
				VersionPlusOne,
				LatestVersion = VersionPlusOne - 1
			};

			static FName GetFriendlyName() { return FName(TEXT("Initial Version")); }
			const static FGuid GUID;
		};
	}

	namespace Helpers
	{
		TSharedPtr<FJsonObject> CreateJsonHeaderObject(const bool bAddCustomDataVersion = false, const int32 CustomDataVersion = 0);
		TSharedPtr<FJsonValueArray> ToJsonArray(const TConstArrayView<double> ArrayView);

		// The order matters here in the JsonObject construction.
		template <typename T>
		TSharedPtr<FJsonValue> ConvertFloatingPointTypeToJson(const T& Value)
		{
			using U = std::remove_cv_t<T>;
			static_assert(PCG::Private::MetadataTraits<U>::IsFloatingPoint, "Helper is only designed to break floating point compound components.");

			if constexpr (std::is_same_v<U, float> || std::is_same_v<U, double>)
			{
				return MakeShared<FJsonValueNumber>(Value);
			}
			else if constexpr (std::is_same_v<U, FVector2D>)
			{
				return ToJsonArray({ Value.X, Value.Y });
			}
			else if constexpr (std::is_same_v<U, FVector>)
			{
				return ToJsonArray({ Value.X, Value.Y, Value.Z });
			}
			else if constexpr (std::is_same_v<U, FVector4> || std::is_same_v<U, FQuat>)
			{
				return ToJsonArray({ Value.X, Value.Y, Value.Z, Value.W });
			}
			else if constexpr (std::is_same_v<U, FTransform>)
			{
				TSharedPtr<FJsonObject> JsonTransformObject = MakeShared<FJsonObject>();
				JsonTransformObject->SetArrayField(
					NSLOCTEXT("PCGJson", "JsonFieldTranslation", "Translation").ToString(),
					ConvertFloatingPointTypeToJson(Value.GetTranslation())->AsArray());
				JsonTransformObject->SetArrayField(
					NSLOCTEXT("PCGJson", "JsonFieldRotation", "Rotation").ToString(),
					ConvertFloatingPointTypeToJson(Value.GetRotation())->AsArray());
				JsonTransformObject->SetArrayField(
					NSLOCTEXT("PCGJson", "JsonFieldScale", "Scale").ToString(),
					ConvertFloatingPointTypeToJson(Value.GetScale3D())->AsArray());

				return MakeShared<FJsonValueObject>(JsonTransformObject);
			}
			else //if constexpr (std::is_same_v<U, FRotator>)
			{
				static_assert(std::is_same_v<U, FRotator>, "Unsupported type");
				return ToJsonArray({ Value.Pitch, Value.Yaw, Value.Roll });
			}
		}
	}
}
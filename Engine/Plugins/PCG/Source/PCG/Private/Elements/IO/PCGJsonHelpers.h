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
		TSharedPtr<FJsonObject> CreateJsonHeaderObject(int32 DataVersion, int32 CustomDataVersion = -1);
		TSharedPtr<FJsonValueArray> ToJsonArray(TConstArrayView<double> ArrayView);

		template <typename T>
		TSharedPtr<FJsonValue> ConvertFloatingPointTypeToJson(const T& Value)
		{
			static_assert(PCG::Private::MetadataTraits<std::remove_cv_t<T>>::IsFloatingPoint, "Helper is only designed to break floating point compound components.");
			if constexpr (std::is_floating_point_v<std::remove_cv_t<T>>)
			{
				return MakeShared<FJsonValueNumber>(static_cast<double>(Value));
			}
			else if constexpr (std::is_same_v<T, FVector2D>)
			{
				return ToJsonArray({Value.X, Value.Y});
			}
			else if constexpr (std::is_same_v<T, FVector>)
			{
				return ToJsonArray({Value.X, Value.Y, Value.Z});
			}
			else if constexpr (std::is_same_v<T, FVector4> || std::is_same_v<T, FQuat>)
			{
				return ToJsonArray({Value.X, Value.Y, Value.Z, Value.W});
			}
			else if constexpr (std::is_same_v<T, FTransform>)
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
			else //if constexpr (std::is_same_v<T, FRotator>)
			{
				static_assert(std::is_same_v<T, FRotator>, "Unsupported type");
				return ToJsonArray({Value.Pitch, Value.Yaw, Value.Roll});
			}
		}

		template <typename T>
		void SetJsonValue(TSharedPtr<FJsonObject>& InOutJsonObject, FString&& ValueName, const T& Value)
		{
			check(InOutJsonObject);
			if constexpr (std::is_same_v<T, bool>)
			{
				InOutJsonObject->SetBoolField(std::forward<FString>(ValueName), Value);
			}
			else if constexpr (std::is_unsigned_v<std::remove_cv_t<T>> || std::is_signed_v<std::remove_cv_t<T>>)
			{
				InOutJsonObject->SetNumberField(std::forward<FString>(ValueName), Value);
			}
			else if constexpr (Private::MetadataTraits<T>::IsFloatingPoint)
			{
				InOutJsonObject->SetField(std::forward<FString>(ValueName), ConvertFloatingPointTypeToJson(Value));
			}
			else if constexpr (std::is_same_v<T, FString>)
			{
				InOutJsonObject->SetStringField(std::forward<FString>(ValueName), Value);
			}
			else
			{
				InOutJsonObject->SetStringField(std::forward<FString>(ValueName), PCG::Private::MetadataTraits<T>::ToString(Value));
			}
		}
	}
}
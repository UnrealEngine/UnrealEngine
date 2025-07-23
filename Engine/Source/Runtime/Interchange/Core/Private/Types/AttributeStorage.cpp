// Copyright Epic Games, Inc. All Rights Reserved.

#include "Types/AttributeStorage.h"
#include "InterchangeLogPrivate.h"

#include "CoreMinimal.h"
#include "HAL/UnrealMemory.h"
#include "Math/Box.h"
#include "Math/Box2D.h"
#include "Math/BoxSphereBounds.h"
#include "Math/Color.h"
#include "Math/Float16.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/IntVector.h"
#include "Math/Matrix.h"
#include "Math/Plane.h"
#include "Math/Quat.h"
#include "Math/RandomStream.h"
#include "Math/Rotator.h"
#include "Math/Sphere.h"
#include "Math/TwoVectors.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector2DHalf.h"
#include "Math/Vector4.h"
#include "Misc/FrameRate.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeLock.h"
#include "Misc/SecureHash.h"

#include <type_traits>

//Interchange namespace
namespace UE
{
	namespace Interchange
	{
		/**
		 * Stub for attribute type traits.
		 *
		 * Actual type traits need to be declared through template specialization for custom
		 * data types that are to be used internally by FAttributeStorage. Traits for the most commonly used built-in
		 * types are declared below.
		 *
		 * Complex types, such as structures and classes, can be serialized into a byte array
		 * and then assigned to an attribute. Note that you will be responsible for ensuring
		 * correct byte ordering when serializing those types.
		 *
		 * @param T The type to be used in FAttributeStorage.
		 */
		template<typename T> 
		struct TAttributeTypeTraitsInternal
		{
		};

		template<> 
		struct TAttributeTypeTraitsInternal<bool>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Bool; }
			static FString ToString(const bool& Value) { return Value ? TEXT("true") : TEXT("false"); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FColor>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Color; }
			static FString ToString(const FColor& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FDateTime>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::DateTime; }
			static FString ToString(const FDateTime& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<double>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Double; }
			static FString ToString(const double& Value) { return LexToString(Value); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<float>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Float; }
			static FString ToString(const float& Value) { return LexToString(Value); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FGuid>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Guid; }
			static FString ToString(const FGuid& Value) { return Value.ToString(EGuidFormats::DigitsLower); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<int8>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Int8; }
			static FString ToString(const int8& Value) { return FString::FromInt(Value); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<int16>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Int16; }
			static FString ToString(const int16& Value) { return FString::FromInt(Value); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<int32>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Int32; }
			static FString ToString(const int32& Value) { return FString::FromInt(Value); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<int64>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Int64; }
			static FString ToString(const int64& Value) { return LexToString(Value); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FIntRect>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::IntRect; }
			static FString ToString(const FIntRect& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FLinearColor>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::LinearColor; }
			static FString ToString(const FLinearColor& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FName>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Name; }
			static FString ToString(const FName& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FRandomStream>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::RandomStream; }
			static FString ToString(const FRandomStream& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FString>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::String; }
			static FString ToString(const FString& Value) { return Value; }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FTimespan>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Timespan; }
			static FString ToString(const FTimespan& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FTwoVectors>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::TwoVectors; }
			static FString ToString(const FTwoVectors& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<uint8>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::UInt8; }
			static FString ToString(const uint8& Value) { return LexToString(Value); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<uint16>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::UInt16; }
			static FString ToString(const uint16& Value) { return LexToString(Value); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<uint32>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::UInt32; }
			static FString ToString(const uint32& Value) { return LexToString(Value); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<uint64>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::UInt64; }
			static FString ToString(const uint64& Value) { return LexToString(Value); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FVector2D>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Vector2d; }
			static FString ToString(const FVector2D& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FIntPoint>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::IntPoint; }
			static FString ToString(const FIntPoint& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FIntVector>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::IntVector; }
			static FString ToString(const FIntVector& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FVector2DHalf>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Vector2DHalf; }
			static FString ToString(const FVector2DHalf& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FFloat16>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Float16; }
			static FString ToString(const FFloat16& Value) { return LexToString(Value.GetFloat()); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FOrientedBox>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::OrientedBox; }
			static FString ToString(const FOrientedBox& Value) { return TEXT("FOrientedBox"); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FFrameNumber>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::FrameNumber; }
			static FString ToString(const FFrameNumber& Value) { return LexToString(Value); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FFrameRate>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::FrameRate; }
			static FString ToString(const FFrameRate& Value) { return Value.ToPrettyText().ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FFrameTime>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::FrameTime; }
			static FString ToString(const FFrameTime& Value) { return LexToString(Value.AsDecimal()); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FSoftObjectPath>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::SoftObjectPath; }
			static FString ToString(const FSoftObjectPath& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FMatrix44f>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Matrix44f; }
			static FString ToString(const FMatrix44f& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FMatrix44d>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Matrix44d; }
			static FString ToString(const FMatrix44d& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FPlane4f>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Plane4f; }
			static FString ToString(const FPlane4f& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FPlane4d>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Plane4d; }
			static FString ToString(const FPlane4d& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FQuat4f>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Quat4f; }
			static FString ToString(const FQuat4f& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FQuat4d>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Quat4d; }
			static FString ToString(const FQuat4d& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FRotator3f>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Rotator3f; }
			static FString ToString(const FRotator3f& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FRotator3d>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Rotator3d; }
			static FString ToString(const FRotator3d& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FTransform3f>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Transform3f; }
			static FString ToString(const FTransform3f& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FTransform3d>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Transform3d; }
			static FString ToString(const FTransform3d& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FVector3f>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Vector3f; }
			static FString ToString(const FVector3f& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FVector3d>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Vector3d; }
			static FString ToString(const FVector3d& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FVector2f>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Vector2f; }
			static FString ToString(const FVector2f& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FVector4f>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Vector4f; }
			static FString ToString(const FVector4f& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FVector4d>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Vector4d; }
			static FString ToString(const FVector4d& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FBox2f>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Box2f; }
			static FString ToString(const FBox2f& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FBox2D>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Box2D; }
			static FString ToString(const FBox2D& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FBox3f>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Box3f; }
			static FString ToString(const FBox3f& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FBox3d>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Box3d; }
			static FString ToString(const FBox3d& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FBoxSphereBounds3f>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::BoxSphereBounds3f; }
			static FString ToString(const FBoxSphereBounds3f& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FBoxSphereBounds3d>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::BoxSphereBounds3d; }
			static FString ToString(const FBoxSphereBounds3d& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FSphere3f>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Sphere3f; }
			static FString ToString(const FSphere3f& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<FSphere3d>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::Sphere3d; }
			static FString ToString(const FSphere3d& Value) { return Value.ToString(); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<TArray<uint8>>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::ByteArray; }
			static FString ToString(const TArray<uint8>& Value) {return TEXT("Array<uint8>"); }
		};

		template<> 
		struct TAttributeTypeTraitsInternal<TArray64<uint8>>
		{
			static constexpr EAttributeTypes GetType() { return EAttributeTypes::ByteArray64; }
			static FString ToString(const TArray64<uint8>& Value) { return TEXT("Array64<uint8>"); }
		};

		FString AttributeTypeToString(EAttributeTypes AttributeType)
		{
			FString AttributeTypeString;
			switch (AttributeType)
			{
				case EAttributeTypes::None: { AttributeTypeString = TEXT("None"); } break;
				case EAttributeTypes::Bool: { AttributeTypeString = TEXT("Bool"); } break;
				case EAttributeTypes::ByteArray: { AttributeTypeString = TEXT("ByteArray"); } break;
				case EAttributeTypes::ByteArray64: { AttributeTypeString = TEXT("ByteArray64"); } break;
				case EAttributeTypes::Color: { AttributeTypeString = TEXT("Color"); } break;
				case EAttributeTypes::DateTime: { AttributeTypeString = TEXT("DateTime"); } break;
				case EAttributeTypes::Double: { AttributeTypeString = TEXT("Double"); } break;
				case EAttributeTypes::Enum: { AttributeTypeString = TEXT("Enum"); } break;
				case EAttributeTypes::Float: { AttributeTypeString = TEXT("Float"); } break;
				case EAttributeTypes::Guid: { AttributeTypeString = TEXT("Guid"); } break;
				case EAttributeTypes::Int8: { AttributeTypeString = TEXT("Int8"); } break;
				case EAttributeTypes::Int16: { AttributeTypeString = TEXT("Int16"); } break;
				case EAttributeTypes::Int32: { AttributeTypeString = TEXT("Int32"); } break;
				case EAttributeTypes::Int64: { AttributeTypeString = TEXT("Int64"); } break;
				case EAttributeTypes::IntRect: { AttributeTypeString = TEXT("IntRect"); } break;
				case EAttributeTypes::LinearColor: { AttributeTypeString = TEXT("LinearColor"); } break;
				case EAttributeTypes::Name: { AttributeTypeString = TEXT("Name"); } break;
				case EAttributeTypes::RandomStream: { AttributeTypeString = TEXT("RandomStream"); } break;
				case EAttributeTypes::String: { AttributeTypeString = TEXT("String"); } break;
				case EAttributeTypes::Timespan: { AttributeTypeString = TEXT("Timespan"); } break;
				case EAttributeTypes::TwoVectors: { AttributeTypeString = TEXT("TwoVectors"); } break;
				case EAttributeTypes::UInt8: { AttributeTypeString = TEXT("UInt8"); } break;
				case EAttributeTypes::UInt16: { AttributeTypeString = TEXT("UInt16"); } break;
				case EAttributeTypes::UInt32: { AttributeTypeString = TEXT("UInt32"); } break;
				case EAttributeTypes::UInt64: { AttributeTypeString = TEXT("UInt64"); } break;
				case EAttributeTypes::Vector2d: { AttributeTypeString = TEXT("Vector2d"); } break;
				case EAttributeTypes::IntPoint: { AttributeTypeString = TEXT("IntPoint"); } break;
				case EAttributeTypes::IntVector: { AttributeTypeString = TEXT("IntVector"); } break;
				case EAttributeTypes::Vector2DHalf: { AttributeTypeString = TEXT("Vector2DHalf"); } break;
				case EAttributeTypes::Float16: { AttributeTypeString = TEXT("Float16"); } break;
				case EAttributeTypes::OrientedBox: { AttributeTypeString = TEXT("OrientedBox"); } break;
				case EAttributeTypes::FrameNumber: { AttributeTypeString = TEXT("FrameNumber"); } break;
				case EAttributeTypes::FrameRate: { AttributeTypeString = TEXT("FrameRate"); } break;
				case EAttributeTypes::FrameTime: { AttributeTypeString = TEXT("FrameTime"); } break;
				case EAttributeTypes::SoftObjectPath: { AttributeTypeString = TEXT("SoftObjectPath"); } break;
				case EAttributeTypes::Matrix44f: { AttributeTypeString = TEXT("Matrix44f"); } break;
				case EAttributeTypes::Matrix44d: { AttributeTypeString = TEXT("Matrix44d"); } break;
				case EAttributeTypes::Plane4f: { AttributeTypeString = TEXT("Plane4f"); } break;
				case EAttributeTypes::Plane4d: { AttributeTypeString = TEXT("Plane4d"); } break;
				case EAttributeTypes::Quat4f: { AttributeTypeString = TEXT("Quat4f"); } break;
				case EAttributeTypes::Quat4d: { AttributeTypeString = TEXT("Quat4d"); } break;
				case EAttributeTypes::Rotator3f: { AttributeTypeString = TEXT("Rotator3f"); } break;
				case EAttributeTypes::Rotator3d: { AttributeTypeString = TEXT("Rotator3d"); } break;
				case EAttributeTypes::Transform3f: { AttributeTypeString = TEXT("Transform3f"); } break;
				case EAttributeTypes::Transform3d: { AttributeTypeString = TEXT("Transform3d"); } break;
				case EAttributeTypes::Vector3f: { AttributeTypeString = TEXT("Vector3f"); } break;
				case EAttributeTypes::Vector3d: { AttributeTypeString = TEXT("Vector3d"); } break;
				case EAttributeTypes::Vector2f: { AttributeTypeString = TEXT("Vector2f"); } break;
				case EAttributeTypes::Vector4f: { AttributeTypeString = TEXT("Vector4f"); } break;
				case EAttributeTypes::Vector4d: { AttributeTypeString = TEXT("Vector4d"); } break;
				case EAttributeTypes::Box2f: { AttributeTypeString = TEXT("Box2f"); } break;
				case EAttributeTypes::Box2D: { AttributeTypeString = TEXT("Box2D"); } break;
				case EAttributeTypes::Box3f: { AttributeTypeString = TEXT("Box3f"); } break;
				case EAttributeTypes::Box3d: { AttributeTypeString = TEXT("Box3d"); } break;
				case EAttributeTypes::BoxSphereBounds3f: { AttributeTypeString = TEXT("BoxSphereBounds3f"); } break;
				case EAttributeTypes::BoxSphereBounds3d: { AttributeTypeString = TEXT("BoxSphereBounds3d"); } break;
				case EAttributeTypes::Sphere3f: { AttributeTypeString = TEXT("Sphere3f"); } break;
				case EAttributeTypes::Sphere3d: { AttributeTypeString = TEXT("Sphere3d"); } break;
				default:
				{
					//Ensure if we ask an unknown type
					const bool bUnknownType = true;
					ensure(!bUnknownType);
				}
				break;
			}
			return AttributeTypeString;
		}

		EAttributeTypes StringToAttributeType(const FString& AttributeTypeString)
		{
			const int32 MaxAttributetypes = static_cast<int32>(EAttributeTypes::Max);
			for (int32 AttributeTypeEnumIndex = 0; AttributeTypeEnumIndex < MaxAttributetypes; ++AttributeTypeEnumIndex)
			{
				const EAttributeTypes Attributetype = static_cast<EAttributeTypes>(AttributeTypeEnumIndex);
				if (AttributeTypeString.Equals(AttributeTypeToString(Attributetype)))
				{
					return Attributetype;
				}
			}
			return EAttributeTypes::None;
		}

		template<typename ValueType>
		FString AttributeValueToString(const ValueType& Value)
		{
			return TAttributeTypeTraitsInternal<ValueType>::ToString(Value);
		}

		FGuid GetValueHash(const uint8* Value, uint64 ValueSize)
		{
			FSHA1 Sha;
			Sha.Update(Value, ValueSize);
			Sha.Final();
			// Retrieve the hash and use it to construct a pseudo-GUID. 
			uint32 Hash[5];
			Sha.GetHash(reinterpret_cast<uint8*>(Hash));
			return FGuid(Hash[0] ^ Hash[4], Hash[1], Hash[2], Hash[3]);
		}

		/** Return the storage size of the value. */
		template<typename T>
		uint64 GetValueSizeInternal(const T& Value)
		{
			const EAttributeTypes ValueType = TAttributeTypeTraitsInternal<T>::GetType();
			if (ValueType == EAttributeTypes::None)
			{
				return 0;
			}
			return sizeof(T);
		}

		template<>
		uint64 GetValueSizeInternal(const FString& Value)
		{
			//We must add the null character '/0' terminate string
			return (Value.Len() + 1) * sizeof(TCHAR);
		}

		template<>
		uint64 GetValueSizeInternal(const FName& Value)
		{
			FString ValueStr = Value.ToString();
			return GetValueSizeInternal(ValueStr);
		}

		template<>
		uint64 GetValueSizeInternal(const FSoftObjectPath& Value)
		{
			FString ValueStr = Value.ToString();
			return GetValueSizeInternal(ValueStr);
		}

		template<>
		uint64 GetValueSizeInternal(const TArray<uint8>& Value)
		{
			return Value.Num();
		}

		template<>
		uint64 GetValueSizeInternal(const TArray64<uint8>& Value)
		{
			return Value.Num();
		}

		void LogAttributeStorageErrors(const EAttributeStorageResult Result, const FString OperationName, const FAttributeKey AttributeKey)
		{
			//////////////////////////////////////////////////////////////////////////
			//Errors
			if (HasAttributeStorageResult(Result, EAttributeStorageResult::Operation_Error_AttributeAllocationCorrupted))
			{
				UE_LOG(LogInterchangeCore, Error, TEXT("Attribute storage operation [%s] Key[%s]: Storage is corrupted."), *OperationName, *(AttributeKey.ToString()));
			}

			//////////////////////////////////////////////////////////////////////////
			//Warning
			if (HasAttributeStorageResult(Result, EAttributeStorageResult::Operation_Error_CannotFoundKey))
			{
				UE_LOG(LogInterchangeCore, Warning, TEXT("Attribute storage operation [%s] Key[%s]: Cannot find attribute key."), *OperationName, *(AttributeKey.ToString()));
			}

			if (HasAttributeStorageResult(Result, EAttributeStorageResult::Operation_Error_CannotOverrideAttribute))
			{
				UE_LOG(LogInterchangeCore, Warning, TEXT("Attribute storage operation [%s] Key[%s]: Cannot override attribute."), *OperationName, *(AttributeKey.ToString()));
			}

			if (HasAttributeStorageResult(Result, EAttributeStorageResult::Operation_Error_CannotRemoveAttribute))
			{
				UE_LOG(LogInterchangeCore, Warning, TEXT("Attribute storage operation [%s] Key[%s]: Cannot remove an attribute."), *OperationName, *(AttributeKey.ToString()));
			}

			if (HasAttributeStorageResult(Result, EAttributeStorageResult::Operation_Error_WrongSize))
			{
				UE_LOG(LogInterchangeCore, Warning, TEXT("Attribute storage operation [%s] Key[%s]: Stored attribute value size does not match parameter value size."), *OperationName, *(AttributeKey.ToString()));
			}

			if (HasAttributeStorageResult(Result, EAttributeStorageResult::Operation_Error_WrongType))
			{
				UE_LOG(LogInterchangeCore, Warning, TEXT("Attribute storage operation [%s] Key[%s]: Stored attribute value type does not match parameter value type."), *OperationName, *(AttributeKey.ToString()));
			}

			if (HasAttributeStorageResult(Result, EAttributeStorageResult::Operation_Error_InvalidStorage))
			{
				UE_LOG(LogInterchangeCore, Warning, TEXT("Attribute storage operation [%s] Key[%s]: The storage is invalid (NULL)."), *OperationName, *(AttributeKey.ToString()));
			}

			if (HasAttributeStorageResult(Result, EAttributeStorageResult::Operation_Error_InvalidMultiSizeValueData))
			{
				UE_LOG(LogInterchangeCore, Warning, TEXT("Attribute storage operation [%s] Key[%s]: Cannot retrieve the multisize value data pointer."), *OperationName, *(AttributeKey.ToString()));
			}
		}

		FAttributeStorage::FAttributeStorage(const FAttributeStorage& Other)
		{
			//Lock both Storage mutex
			FScopeLock ScopeLock(&StorageMutex);
			FScopeLock ScopeLockOther(&Other.StorageMutex);

			//Copy all value
			AttributeAllocationTable = Other.AttributeAllocationTable;
			AttributeStorage = Other.AttributeStorage;
			FragmentedMemoryCost = Other.FragmentedMemoryCost;
			DefragRatio = Other.DefragRatio;
		}

		FAttributeStorage& FAttributeStorage::operator=(const FAttributeStorage& Other)
		{
			//Lock both Storage mutex
			FScopeLock ScopeLock(&StorageMutex);
			FScopeLock ScopeLockOther(&Other.StorageMutex);

			//Copy all value
			AttributeAllocationTable = Other.AttributeAllocationTable;
			AttributeStorage = Other.AttributeStorage;
			FragmentedMemoryCost = Other.FragmentedMemoryCost;
			DefragRatio = Other.DefragRatio;

			return *this;
		}

		template<typename T>
		FAttributeStorage::TAttributeHandle<T, std::enable_if_t<TIsNonEnumType<T>>>::TAttributeHandle()
			: AttributeStorage(nullptr)
			, Key()
		{
			static_assert(TAttributeTypeTraitsInternal<T>::GetType() != EAttributeTypes::None, "Unsupported attribute type");
		}

		template<typename T>
		bool FAttributeStorage::TAttributeHandle<T, std::enable_if_t<TIsNonEnumType<T>>>::IsValid() const
		{
			const EAttributeTypes ValueType = TAttributeTypeTraitsInternal<T>::GetType();
			return (AttributeStorage && AttributeStorage->ContainAttribute(Key) && AttributeStorage->GetAttributeType(Key) == ValueType);
		}

		template<typename T>
		EAttributeStorageResult FAttributeStorage::TAttributeHandle<T, std::enable_if_t<TIsNonEnumType<T>>>::Get(T& Value) const
		{
			if (AttributeStorage)
			{
				return AttributeStorage->GetAttribute<T>(Key, Value);
			}
			return EAttributeStorageResult::Operation_Error_InvalidStorage;
		}

		template<typename T>
		EAttributeStorageResult FAttributeStorage::TAttributeHandle<T, std::enable_if_t<TIsNonEnumType<T>>>::Set(const T& Value)
		{
			if (AttributeStorage)
			{
				return AttributeStorage->SetAttribute<T>(Key, Value);
			}
			return EAttributeStorageResult::Operation_Error_InvalidStorage;
		}
		
		template<typename T>
		const FAttributeKey& FAttributeStorage::TAttributeHandle<T, std::enable_if_t<TIsNonEnumType<T>>>::GetKey() const
		{
			return Key;
		}
		
		template<typename T>
		FAttributeStorage::TAttributeHandle<T, std::enable_if_t<TIsNonEnumType<T>>>::TAttributeHandle(const FAttributeKey& InKey, const FAttributeStorage* InAttributeStorage)
		{
			AttributeStorage = const_cast<FAttributeStorage*>(InAttributeStorage);
			Key = InKey;
		
			//Look for storage validity
			if (AttributeStorage == nullptr)
			{
				//Storage is null
				LogAttributeStorageErrors(EAttributeStorageResult::Operation_Error_InvalidStorage, TEXT("GetAttributeHandle"), Key);
			}
			else
			{

				if (!AttributeStorage->ContainAttribute(Key))
				{
					//Storage do not contain the key
					LogAttributeStorageErrors(EAttributeStorageResult::Operation_Error_CannotFoundKey, TEXT("GetAttributeHandle"), Key);
				}
				if (AttributeStorage->GetAttributeType(Key) != TAttributeTypeTraitsInternal<T>::GetType())
				{
					//Value Type is different from the existing key
					LogAttributeStorageErrors(EAttributeStorageResult::Operation_Error_WrongType, TEXT("GetAttributeHandle"), Key);
				}
			}
		}

		template<typename T, typename>
		EAttributeStorageResult FAttributeStorage::RegisterAttribute(const FAttributeKey& ElementAttributeKey, const T& DefaultValue, EAttributeProperty AttributeProperty)
		{
			static_assert(TAttributeTypeTraitsInternal<T>::GetType() != EAttributeTypes::None, "T is not a supported type for the attributes. Check EAttributeTypes for the supported types");

			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);


			const EAttributeTypes ValueType = TAttributeTypeTraitsInternal<T>::GetType();
			const uint64 ValueSize = GetValueSizeInternal(DefaultValue);

			FAttributeAllocationInfo* AttributeAllocationInfo = AttributeAllocationTable.Find(ElementAttributeKey);
			if (AttributeAllocationInfo)
			{
				if (AttributeAllocationInfo->Type != ValueType)
				{
					return EAttributeStorageResult::Operation_Error_WrongType;
				}
				if (!AttributeStorage.IsValidIndex(AttributeAllocationInfo->Offset))
				{
					return EAttributeStorageResult::Operation_Error_AttributeAllocationCorrupted;
				}
			}
			else
			{
				AttributeAllocationInfo = &AttributeAllocationTable.Add(ElementAttributeKey);
				AttributeAllocationInfo->Type = ValueType;
				AttributeAllocationInfo->Size = ValueSize;
				AttributeAllocationInfo->Offset = AttributeStorage.AddZeroed(ValueSize);
			}

			//Force the specified attribute property
			AttributeAllocationInfo->Property = AttributeProperty;

			//Use template SetAttribute which support all the types
			const EAttributeStorageResult Result = SetAttribute(AttributeAllocationInfo, DefaultValue);
			if (!IsAttributeStorageResultSuccess(Result))
			{
				//An error occured, unregister the key from the storage
				UnregisterAttribute(ElementAttributeKey);
			}
			return Result;
		}

		EAttributeStorageResult FAttributeStorage::UnregisterAttribute(const FAttributeKey& ElementAttributeKey)
		{
			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);

			FAttributeAllocationInfo* AttributeAllocationInfo = AttributeAllocationTable.Find(ElementAttributeKey);
			if (!AttributeAllocationInfo)
			{
				return EAttributeStorageResult::Operation_Error_CannotFoundKey;
			}

			FragmentedMemoryCost += AttributeAllocationInfo->Size;
			if (AttributeAllocationTable.Remove(ElementAttributeKey) == 0)
			{
				return EAttributeStorageResult::Operation_Error_CannotRemoveAttribute;
			}

			DefragInternal();

			return EAttributeStorageResult::Operation_Success;
		}

		template<typename T, typename>
		INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::GetAttribute(const FAttributeKey& ElementAttributeKey, T& OutValue) const
		{
			static_assert(TAttributeTypeTraitsInternal<T>::GetType() != EAttributeTypes::None, "T is not a supported type for the attributes. Check EAttributeTypes for the supported types");

			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);

			const EAttributeTypes ValueType = TAttributeTypeTraitsInternal<T>::GetType();
			const uint64 ValueSize = GetValueSizeInternal(OutValue);

			const FAttributeAllocationInfo* AttributeAllocationInfo = AttributeAllocationTable.Find(ElementAttributeKey);
			if (AttributeAllocationInfo)
			{
				if (AttributeAllocationInfo->Type != ValueType && !((ValueType == EAttributeTypes::UInt8) && (ValueType == EAttributeTypes::Enum)))
				{
					return EAttributeStorageResult::Operation_Error_WrongType;
				}
				if (AttributeAllocationInfo->Size != ValueSize)
				{
					return EAttributeStorageResult::Operation_Error_WrongSize;
				}
				if (!AttributeStorage.IsValidIndex(AttributeAllocationInfo->Offset))
				{
					return EAttributeStorageResult::Operation_Error_AttributeAllocationCorrupted;
				}
			}
			else
			{
				//The key do not exist
				return EAttributeStorageResult::Operation_Error_CannotFoundKey;
			}

			const uint8* StorageData = AttributeStorage.GetData();
			FMemory::Memcpy(&OutValue, &StorageData[AttributeAllocationInfo->Offset], AttributeAllocationInfo->Size);
			return EAttributeStorageResult::Operation_Success;
		}

		template<>
		INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::GetAttribute(const FAttributeKey& ElementAttributeKey, TArray<uint8>& OutValue) const
		{
			return GenericArrayGetAttribute(ElementAttributeKey, OutValue);
		}

		template<>
		INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::GetAttribute(const FAttributeKey& ElementAttributeKey, TArray64<uint8>& OutValue) const
		{
			return GenericArrayGetAttribute(ElementAttributeKey, OutValue);
		}

		template<>
		INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::GetAttribute(const FAttributeKey& ElementAttributeKey, FString& OutValue) const
		{
			static_assert(TAttributeTypeTraitsInternal<FString>::GetType() != EAttributeTypes::None, "Not a supported type for the attributes. Check EAttributeTypes for the supported types.");

			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);

			const EAttributeTypes ValueType = TAttributeTypeTraitsInternal<FString>::GetType();
			const FAttributeAllocationInfo* AttributeAllocationInfo = AttributeAllocationTable.Find(ElementAttributeKey);
			if (AttributeAllocationInfo)
			{
				if (AttributeAllocationInfo->Type != ValueType)
				{
					return EAttributeStorageResult::Operation_Error_WrongType;
				}
				if (!AttributeStorage.IsValidIndex(AttributeAllocationInfo->Offset))
				{
					return EAttributeStorageResult::Operation_Error_AttributeAllocationCorrupted;
				}
			}
			else
			{
				//The key do not exist
				return EAttributeStorageResult::Operation_Error_CannotFoundKey;
			}

			if (AttributeAllocationInfo->Size <= sizeof(TCHAR)) // Account for the null-terminator
			{
				OutValue = TEXT("");
				return EAttributeStorageResult::Operation_Success;
			}

			const FStringView ValueView = GetFStringViewAttributeFromStorage(AttributeStorage.GetData(), AttributeAllocationInfo);
			OutValue = ValueView;

			return EAttributeStorageResult::Operation_Success;
		}

		template<>
		INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::GetAttribute(const FAttributeKey& ElementAttributeKey, FName& OutValue) const
		{
			static_assert(TAttributeTypeTraitsInternal<FName>::GetType() != EAttributeTypes::None, "Not a supported type for the attributes. Check EAttributeTypes for supported types.");

			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);

			const EAttributeTypes ValueType = TAttributeTypeTraitsInternal<FName>::GetType();


			const FAttributeAllocationInfo* AttributeAllocationInfo = AttributeAllocationTable.Find(ElementAttributeKey);
			if (AttributeAllocationInfo)
			{
				if (AttributeAllocationInfo->Type != ValueType)
				{
					return EAttributeStorageResult::Operation_Error_WrongType;
				}
				if (!AttributeStorage.IsValidIndex(AttributeAllocationInfo->Offset))
				{
					return EAttributeStorageResult::Operation_Error_AttributeAllocationCorrupted;
				}
			}
			else
			{
				//The key do not exist
				return EAttributeStorageResult::Operation_Error_CannotFoundKey;
			}


			if (AttributeAllocationInfo->Size == 0)
			{
				OutValue = NAME_None;
				return EAttributeStorageResult::Operation_Success;
			}

			const FStringView ValueStr = GetFStringViewAttributeFromStorage(AttributeStorage.GetData(), AttributeAllocationInfo);
			OutValue = FName(ValueStr);

			return EAttributeStorageResult::Operation_Success;
		}

		template<>
		INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::GetAttribute(const FAttributeKey& ElementAttributeKey, FSoftObjectPath& OutValue) const
		{
			static_assert(TAttributeTypeTraitsInternal<FSoftObjectPath>::GetType() != EAttributeTypes::None, "Not a supported type for the attributes. Check EAttributeTypes for supported types.");

			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);

			const EAttributeTypes ValueType = TAttributeTypeTraitsInternal<FSoftObjectPath>::GetType();


			const FAttributeAllocationInfo* AttributeAllocationInfo = AttributeAllocationTable.Find(ElementAttributeKey);
			if (AttributeAllocationInfo)
			{
				if (AttributeAllocationInfo->Type != ValueType)
				{
					return EAttributeStorageResult::Operation_Error_WrongType;
				}
				if (!AttributeStorage.IsValidIndex(AttributeAllocationInfo->Offset))
				{
					return EAttributeStorageResult::Operation_Error_AttributeAllocationCorrupted;
				}
			}
			else
			{
				//The key do not exist
				return EAttributeStorageResult::Operation_Error_CannotFoundKey;
			}


			if (AttributeAllocationInfo->Size == 0)
			{
				OutValue = TEXT("");
				return EAttributeStorageResult::Operation_Success;
			}

			const FStringView ValueStr = GetFStringViewAttributeFromStorage(AttributeStorage.GetData(), AttributeAllocationInfo);
			OutValue = FSoftObjectPath(ValueStr);

			return EAttributeStorageResult::Operation_Success;
		}


		template<typename T, typename>
		FAttributeStorage::TAttributeHandle<T> FAttributeStorage::GetAttributeHandle(const FAttributeKey& ElementAttributeKey) const
		{
			TAttributeHandle<T> AttributeHandle(ElementAttributeKey, this);
			return AttributeHandle;
		}

		EAttributeTypes FAttributeStorage::GetAttributeType(const FAttributeKey& ElementAttributeKey) const
		{
			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);
			const FAttributeAllocationInfo* AttributeAllocationInfo = AttributeAllocationTable.Find(ElementAttributeKey);
			if (AttributeAllocationInfo)
			{
				return AttributeAllocationInfo->Type;
			}
			return EAttributeTypes::None;
		}

		bool FAttributeStorage::ContainAttribute(const FAttributeKey& ElementAttributeKey) const
		{
			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);

			return AttributeAllocationTable.Contains(ElementAttributeKey);
		}

		void FAttributeStorage::GetAttributeKeys(TArray<FAttributeKey>& AttributeKeys) const
		{
			FScopeLock ScopeLock(&StorageMutex);
			AttributeAllocationTable.GetKeys(AttributeKeys);
		}

		FGuid FAttributeStorage::GetAttributeHash(const FAttributeKey& ElementAttributeKey) const
		{
			FGuid AttributeHash;
			GetAttributeHash(ElementAttributeKey, AttributeHash);
			return AttributeHash;
		}

		bool FAttributeStorage::GetAttributeHash(const FAttributeKey& ElementAttributeKey, FGuid& OutGuid) const
		{
			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);

			const FAttributeAllocationInfo* AttributeAllocationInfo = AttributeAllocationTable.Find(ElementAttributeKey);
			if (AttributeAllocationInfo)
			{
				OutGuid = AttributeAllocationInfo->Hash;
				return true;
			}
			return false;
		}

		FGuid FAttributeStorage::GetStorageHash() const
		{
			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);

			TArray<FAttributeKey> OrderedKeys;
			AttributeAllocationTable.GetKeys(OrderedKeys);
			OrderedKeys.Sort();
			FSHA1 Sha;
			for (FAttributeKey Key : OrderedKeys)
			{
				const FAttributeAllocationInfo& AttributeAllocationInfo = AttributeAllocationTable.FindChecked(Key);
				//Skip Attribute that has the no hash flag
				if (HasAttributeProperty(AttributeAllocationInfo.Property, EAttributeProperty::NoHash))
				{
					continue;
				}
				uint32 GuidData[4];
				GuidData[0] = AttributeAllocationInfo.Hash.A;
				GuidData[1] = AttributeAllocationInfo.Hash.B;
				GuidData[2] = AttributeAllocationInfo.Hash.C;
				GuidData[3] = AttributeAllocationInfo.Hash.D;
				Sha.Update(reinterpret_cast<uint8*>(&GuidData[0]), 16);
			}
			Sha.Final();
			// Retrieve the hash and use it to construct a pseudo-GUID. 
			uint32 Hash[5];
			Sha.GetHash(reinterpret_cast<uint8*>(Hash));
			return FGuid(Hash[0] ^ Hash[4], Hash[1], Hash[2], Hash[3]);
		}

		void FAttributeStorage::CompareStorage(const FAttributeStorage& BaseStorage, const FAttributeStorage& VersionStorage, TArray<FAttributeKey>& RemovedAttributes, TArray<FAttributeKey>& AddedAttributes, TArray<FAttributeKey>& ModifiedAttributes)
		{
			//Lock the storage
			FScopeLock ScopeLockVersion(&VersionStorage.StorageMutex);
			//Lock the storage
			FScopeLock ScopeLockBase(&BaseStorage.StorageMutex);

			for (const auto& KvpBase : BaseStorage.AttributeAllocationTable)
			{
				FAttributeKey KeyBase = KvpBase.Key;
				const FAttributeAllocationInfo* AttributeAllocationInfoVersion = VersionStorage.AttributeAllocationTable.Find(KeyBase);
				if (!AttributeAllocationInfoVersion)
				{
					//Add the attribute to RemovedAttributes
					RemovedAttributes.Add(KeyBase);
				}
				else if (KvpBase.Value.Hash != AttributeAllocationInfoVersion->Hash)
				{
					//Add the attribute to ModifiedAttributes
					ModifiedAttributes.Add(KeyBase);
				}
			}

			for (const auto& KvpVersion : VersionStorage.AttributeAllocationTable)
			{
				FAttributeKey KeyVersion = KvpVersion.Key;
				const FAttributeAllocationInfo* AttributeAllocationInfoBase = BaseStorage.AttributeAllocationTable.Find(KeyVersion);
				if (!AttributeAllocationInfoBase)
				{
					//Add the attribute to RemovedAttributes
					AddedAttributes.Add(KeyVersion);
				}
			}
		}

		template<typename T>
		void CopyStorageAttributesInternal(const FAttributeStorage& SourceStorage, FAttributeStorage& DestinationStorage, const TArray<T>& AttributeKeys)
		{
			//Lock both storages
			FScopeLock SourceScopeLock(&SourceStorage.StorageMutex);
			FScopeLock DestinationScopeLock(&DestinationStorage.StorageMutex);

			constexpr bool bIsPairAttributeKey = std::is_same_v<T, TPair<FAttributeKey, FAttributeKey>>;

			for (const T& AttributeKey : AttributeKeys)
			{
				const FAttributeStorage::FAttributeAllocationInfo* SourceAttributeInfo = nullptr;

				if constexpr (bIsPairAttributeKey)
				{
					SourceAttributeInfo = SourceStorage.AttributeAllocationTable.Find(AttributeKey.Key);
				}
				else
				{
					SourceAttributeInfo = SourceStorage.AttributeAllocationTable.Find(AttributeKey);
				}

				if (SourceAttributeInfo)
				{
					if (!SourceStorage.AttributeStorage.IsValidIndex(SourceAttributeInfo->Offset))
					{
						//EAttributeStorageResult::Operation_Error_AttributeAllocationCorrupted;
						continue;
					}

					const EAttributeTypes SourceValueType = SourceAttributeInfo->Type;
					const uint64 SourceValueSize = SourceAttributeInfo->Size;

					// Search first for the original key
					FAttributeStorage::FAttributeAllocationInfo* DestinationAttributeInfo = nullptr;
					if constexpr (bIsPairAttributeKey)
					{
						DestinationAttributeInfo = DestinationStorage.AttributeAllocationTable.Find(AttributeKey.Key);

						// Search for the new key
						if (!DestinationAttributeInfo)
						{
							DestinationAttributeInfo = DestinationStorage.AttributeAllocationTable.Find(AttributeKey.Value);
						}
					}
					else
					{
						DestinationAttributeInfo = DestinationStorage.AttributeAllocationTable.Find(AttributeKey);
					}

					if (DestinationAttributeInfo)
					{
						if (DestinationAttributeInfo->Type != SourceValueType)
						{
							//EAttributeStorageResult::Operation_Error_WrongType;
							continue;
						}
						if (DestinationAttributeInfo->Size != SourceValueSize)
						{
							//EAttributeStorageResult::Operation_Error_WrongSize;
							continue;
						}
						if (!DestinationStorage.AttributeStorage.IsValidIndex(DestinationAttributeInfo->Offset))
						{
							//EAttributeStorageResult::Operation_Error_AttributeAllocationCorrupted;
							continue;
						}
					}
					else
					{
						if constexpr (bIsPairAttributeKey)
						{
							DestinationAttributeInfo = &DestinationStorage.AttributeAllocationTable.Add(AttributeKey.Value);
						}
						else
						{
							DestinationAttributeInfo = &DestinationStorage.AttributeAllocationTable.Add(AttributeKey);
						}
						DestinationAttributeInfo->Type = SourceValueType;
						DestinationAttributeInfo->Size = SourceValueSize;
						DestinationAttributeInfo->Offset = DestinationStorage.AttributeStorage.AddZeroed(SourceValueSize);
					}

					//Force the specified attribute property
					DestinationAttributeInfo->Property = SourceAttributeInfo->Property;
					//Save the hash no need to compute it
					DestinationAttributeInfo->Hash = SourceAttributeInfo->Hash;

					//Memcpy source to destination storage
					const uint8* SourceStorageData = SourceStorage.AttributeStorage.GetData();
					uint8* DestinationStorageData = DestinationStorage.AttributeStorage.GetData();
					FMemory::Memcpy(&DestinationStorageData[DestinationAttributeInfo->Offset], &SourceStorageData[SourceAttributeInfo->Offset], SourceValueSize);
				}
			}
		}

		void FAttributeStorage::CopyStorageAttributes(const FAttributeStorage& SourceStorage, FAttributeStorage& DestinationStorage, const TArray<TPair<FAttributeKey, FAttributeKey>>& AttributeKeys)
		{
			CopyStorageAttributesInternal(SourceStorage, DestinationStorage, AttributeKeys);
		}

		void FAttributeStorage::CopyStorageAttributes(const FAttributeStorage& SourceStorage, FAttributeStorage& DestinationStorage, const TArray<FAttributeKey>& AttributeKeys)
		{
			CopyStorageAttributesInternal(SourceStorage, DestinationStorage, AttributeKeys);
		}

		void FAttributeStorage::SetDefragRatio(const float InDefragRatio)
		{
			FScopeLock ScopeLock(&StorageMutex);
			DefragRatio = InDefragRatio;
			DefragInternal();
		}

		void FAttributeStorage::Reserve(int64 NewAttributeCount, int64 NewStorageSize)
		{
			if (NewAttributeCount > 0)
			{
				const int64 ReserveCount = AttributeAllocationTable.Num() + NewAttributeCount;
				AttributeAllocationTable.Reserve(ReserveCount);
			}
			if (NewStorageSize > 0)
			{
				const int64 ReserveCount = AttributeStorage.Num() + NewStorageSize;
				AttributeStorage.Reserve(ReserveCount);
			}
		}

		template<typename T>
		EAttributeStorageResult FAttributeStorage::SetAttribute(const FAttributeKey& ElementAttributeKey, const T& Value)
		{
			FAttributeAllocationInfo* AttributeAllocationInfo = AttributeAllocationTable.Find(ElementAttributeKey);
			return SetAttribute(AttributeAllocationInfo, Value);
		}

		void FAttributeStorage::ExtractFStringAttributeFromStorage(const uint8* StorageData, const FAttributeAllocationInfo* AttributeAllocationInfo, FString& OutValue) const
		{
			//Allocate the ByteArray
			const uint64 NumberOfChar = AttributeAllocationInfo->Size / sizeof(TCHAR);
			check(NumberOfChar > 0);

			//Since the null character is always there, a empty String is only one TCHAR
			if (NumberOfChar <= 1)
			{
				OutValue.Empty();
				return;
			}

			//Empty and pre allocate the FString buffer (TArray<TCHAR>) and add the null terminator
			OutValue.Reset(NumberOfChar - 1);
			//SLOW! We have to add the characters 1 x 1, there is no AddZeroed or similar stuff. We do not have a string to use the operator= which do what we need here
			//We go up to NumberOfChar -1 because there is always a null terminating character add at the end of the FString
			for (int32 CharIndex = 0; CharIndex < NumberOfChar - 1; ++CharIndex)
			{
				//Adding spaces, we cannot add null character because the null character are not added
				OutValue.AppendChar(' ');
			}

			//Copy into the buffer
			FMemory::Memcpy((uint8*)(*OutValue), &StorageData[AttributeAllocationInfo->Offset], AttributeAllocationInfo->Size);
		}

		const FStringView FAttributeStorage::GetFStringViewAttributeFromStorage(const uint8* StorageData, const FAttributeAllocationInfo* AttributeAllocationInfo) const
		{
			const uint64 NumberOfChar = AttributeAllocationInfo->Size / sizeof(TCHAR);
			check(NumberOfChar > 0);

			// Null terminator is included in the size
			if (NumberOfChar <= 1)
			{
				return FStringView();
			}

			const TCHAR* StringContents = reinterpret_cast<const TCHAR*>(&StorageData[AttributeAllocationInfo->Offset]);
			return FStringView(StringContents, int32(NumberOfChar - 1));
		}

		/** Set a multisize(TArray<uint8>, FString ...) attribute value into the storage. Return success if the attribute was properly set. */
		template<typename MultiSizeType>
		EAttributeStorageResult FAttributeStorage::MultiSizeSetAttribute(FAttributeAllocationInfo* AttributeAllocationInfo, const MultiSizeType& Value, TFunctionRef<uint8* ()> GetValuePointer)
		{
			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);

			const EAttributeTypes ValueType = TAttributeTypeTraitsInternal<MultiSizeType>::GetType();

			if (!AttributeAllocationInfo)
			{
				return EAttributeStorageResult::Operation_Error_CannotFoundKey;
			}

			if (AttributeAllocationInfo->Type != ValueType)
			{
				return EAttributeStorageResult::Operation_Error_WrongType;
			}

			const uint64 ValueSize = GetValueSizeInternal(Value);

			uint8* DataPtr = GetValuePointer();
			//We must have a valid data pointer if we have something to copy into the storage.
			//This case support empty array or empty string because the ValueSize will be 0.
			if (!DataPtr && ValueSize > 0)
			{
				return EAttributeStorageResult::Operation_Error_InvalidMultiSizeValueData;
			}

			//If the new size is greater then the old size we have to create a new allocation info entry and delete the old one
			if (ValueSize > AttributeAllocationInfo->Size)
			{
				//Find the key to remove it
				const FAttributeKey* ElementAttributeKeyPtr = AttributeAllocationTable.FindKey(*AttributeAllocationInfo);
				if (!ElementAttributeKeyPtr)
				{
					return EAttributeStorageResult::Operation_Error_CannotFoundKey;
				}
				const FAttributeKey OriginalKey = *ElementAttributeKeyPtr;
				const EAttributeProperty AttributePropertyBackup = AttributeAllocationInfo->Property;
				const EAttributeStorageResult RemoveResult = UnregisterAttribute(OriginalKey);
				if (!IsAttributeStorageResultSuccess(RemoveResult))
				{
					return RemoveResult;
				}
				AttributeAllocationInfo = nullptr;
				//Reallocate a new one
				AttributeAllocationInfo = &AttributeAllocationTable.Add(OriginalKey);
				AttributeAllocationInfo->Type = ValueType;
				AttributeAllocationInfo->Offset = AttributeStorage.AddZeroed(ValueSize);
				//Force the specified attribute property
				AttributeAllocationInfo->Property = AttributePropertyBackup;
			}
			else
			{
				//In case we reuse the allocation table, simply adjust the waste memory counter
				FragmentedMemoryCost += AttributeAllocationInfo->Size - ValueSize;
			}

			//We can recycle allocation table if the size is equal or smaller, so we have to always set it
			AttributeAllocationInfo->Size = ValueSize;

			//Set the hash from the value
			AttributeAllocationInfo->Hash = GetValueHash(DataPtr, ValueSize);

			if (ValueSize > 0)
			{
				uint8* StorageData = AttributeStorage.GetData();
				FMemory::Memcpy(&StorageData[AttributeAllocationInfo->Offset], DataPtr, ValueSize);
			}

			return EAttributeStorageResult::Operation_Success;
		}

		template<typename ArrayType>
		EAttributeStorageResult FAttributeStorage::GenericArrayGetAttribute(const FAttributeKey& ElementAttributeKey, ArrayType& OutValue) const
		{
			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);

			static_assert(TIsTArray<ArrayType>::Value);

			const FAttributeAllocationInfo* AttributeAllocationInfo = AttributeAllocationTable.Find(ElementAttributeKey);
			if (AttributeAllocationInfo)
			{
				if (AttributeAllocationInfo->Type != TAttributeTypeTraitsInternal<ArrayType>::GetType())
				{
					return EAttributeStorageResult::Operation_Error_WrongType;
				}
				if (!AttributeStorage.IsValidIndex(AttributeAllocationInfo->Offset))
				{
					return EAttributeStorageResult::Operation_Error_AttributeAllocationCorrupted;
				}
			}
			else
			{
				//The key do not exist
				return EAttributeStorageResult::Operation_Error_CannotFoundKey;
			}

			if (AttributeAllocationInfo->Size == 0)
			{
				OutValue.Empty();
				return EAttributeStorageResult::Operation_Success;
			}

			//Allocate the ByteArray
			OutValue.AddZeroed(static_cast<typename ArrayType::SizeType>(AttributeAllocationInfo->Size));
			//Copy into the buffer
			const uint8* StorageData = AttributeStorage.GetData();
			FMemory::Memcpy(OutValue.GetData(), &StorageData[AttributeAllocationInfo->Offset], AttributeAllocationInfo->Size);
			return EAttributeStorageResult::Operation_Success;
		}

		void FAttributeStorage::DefragInternal()
		{
			//Defrag if the fragmented memory cost is bigger then the DefragRatio.
			if (FragmentedMemoryCost < 11 || FragmentedMemoryCost < AttributeStorage.Num() * DefragRatio)
			{
				return;
			}

			//Sorts the allocation table per offset since we want to defrag using memory block
			//The ValueSort is also calling CompactStable which remove all holes in the TMap
			struct FAttributeAllocationInfoSmaller
			{
				FORCEINLINE bool operator()(const FAttributeAllocationInfo& A, const FAttributeAllocationInfo& B) const
				{
					return A.Offset < B.Offset;
				}
			};
			AttributeAllocationTable.ValueSort(FAttributeAllocationInfoSmaller());

			const uint64 AttributeNumber = AttributeAllocationTable.Num();
			uint8* StorageData = AttributeStorage.GetData();
			//Number of attribute we have done
			uint64 AttributeCount = 0;
			//Current storage offset we want to defrag
			uint64 CurrentOffset = 0;
			//Are we build a defrag block
			bool bBuildBlock = false;
			//Defrag block start
			uint64 MemmoveBlockStart = 0;
			//Replace CurrentOffset when we are moving a block
			uint64 MemmoveBlockCurrentOffset = 0;
			for (auto& Kvp : AttributeAllocationTable)
			{
				AttributeCount++;
				const bool bLast = AttributeCount == AttributeNumber;

				FAttributeAllocationInfo& AttributeAllocationInfo = Kvp.Value;
				if (AttributeAllocationInfo.Offset == CurrentOffset)
				{
					CurrentOffset += AttributeAllocationInfo.Size;
					continue;
				}
				check(CurrentOffset < AttributeAllocationInfo.Offset);
				if (!bBuildBlock)
				{
					bBuildBlock = true;
					MemmoveBlockStart = AttributeAllocationInfo.Offset;
					AttributeAllocationInfo.Offset = CurrentOffset;
					MemmoveBlockCurrentOffset = MemmoveBlockStart + AttributeAllocationInfo.Size;
				}
				else
				{
					if (AttributeAllocationInfo.Offset == MemmoveBlockCurrentOffset)
					{
						AttributeAllocationInfo.Offset -= MemmoveBlockStart - CurrentOffset;
						MemmoveBlockCurrentOffset += AttributeAllocationInfo.Size;
					}
					else
					{
						const uint64 BlockSize = MemmoveBlockCurrentOffset - MemmoveBlockStart;
						//Memmove support overlap
						FMemory::Memmove(&StorageData[CurrentOffset], &StorageData[MemmoveBlockStart], BlockSize);
						CurrentOffset += BlockSize;

						MemmoveBlockStart = AttributeAllocationInfo.Offset;
						AttributeAllocationInfo.Offset = CurrentOffset;
						MemmoveBlockCurrentOffset = MemmoveBlockStart + AttributeAllocationInfo.Size;
					}
				}

				//We have to move the block if we are the last attribute
				if (bLast)
				{
					const uint64 BlockSize = MemmoveBlockCurrentOffset - MemmoveBlockStart;
					//Memmove support overlap
					FMemory::Memmove(&StorageData[CurrentOffset], &StorageData[MemmoveBlockStart], BlockSize);
					const uint64 RemoveStartIndex = CurrentOffset + BlockSize;
					const uint64 RemoveCount = AttributeStorage.Num() - RemoveStartIndex;
					//Remove the Last items, allow shrinking so we are compact
					AttributeStorage.RemoveAt(RemoveStartIndex, RemoveCount);
				}
			}
			//Reset the fragmented cost
			FragmentedMemoryCost = 0;
		}

		template<typename T>
		EAttributeStorageResult FAttributeStorage::SetAttribute(FAttributeAllocationInfo* AttributeAllocationInfo, const T& Value)
		{
			static_assert(TAttributeTypeTraitsInternal<T>::GetType() != EAttributeTypes::None, "T is not a supported type for the attributes. Check EAttributeTypes for the supported types");

			//Lock the storage
			FScopeLock ScopeLock(&StorageMutex);

			if (!AttributeAllocationInfo)
			{
				return EAttributeStorageResult::Operation_Error_CannotFoundKey;
			}
			const EAttributeTypes ValueType = TAttributeTypeTraitsInternal<T>::GetType();
			const uint64 ValueSize = GetValueSizeInternal(Value);

			if (AttributeAllocationInfo->Type != ValueType)
			{
				return EAttributeStorageResult::Operation_Error_WrongType;
			}
			if (AttributeAllocationInfo->Size != ValueSize)
			{
				return EAttributeStorageResult::Operation_Error_WrongSize;
			}
			if (!AttributeStorage.IsValidIndex(AttributeAllocationInfo->Offset))
			{
				return EAttributeStorageResult::Operation_Error_AttributeAllocationCorrupted;
			}

			//Set the hash from the value
			AttributeAllocationInfo->Hash = GetValueHash(reinterpret_cast<const uint8*>(&Value), ValueSize);

			uint8* StorageData = AttributeStorage.GetData();
			FMemory::Memcpy(&StorageData[AttributeAllocationInfo->Offset], &Value, ValueSize);
			return EAttributeStorageResult::Operation_Success;
		}

		template<>
		EAttributeStorageResult FAttributeStorage::SetAttribute(FAttributeAllocationInfo* AttributeAllocationInfo, const TArray<uint8>& Value)
		{
			return MultiSizeSetAttribute(AttributeAllocationInfo, Value, [&Value]()->uint8*
			{
				return const_cast<uint8*>(Value.GetData());
			});
		}

		template<>
		EAttributeStorageResult FAttributeStorage::SetAttribute(FAttributeAllocationInfo* AttributeAllocationInfo, const TArray64<uint8>& Value)
		{
			return MultiSizeSetAttribute(AttributeAllocationInfo, Value, [&Value]()->uint8*
			{
				return const_cast<uint8*>(Value.GetData());
			});
		}

		template<>
		EAttributeStorageResult FAttributeStorage::SetAttribute(FAttributeAllocationInfo* AttributeAllocationInfo, const FString& Value)
		{
			return MultiSizeSetAttribute(AttributeAllocationInfo, Value, [&Value]()->uint8*
			{
				return (uint8*)(*Value);
			});
		}

		template<>
		EAttributeStorageResult FAttributeStorage::SetAttribute(FAttributeAllocationInfo* AttributeAllocationInfo, const FName& Value)
		{
			//FName must be store has a FString for persistence
			FString ValueStr = Value.ToString();
			return MultiSizeSetAttribute(AttributeAllocationInfo, Value, [&ValueStr]()->uint8*
			{
				return (uint8*)(*ValueStr);
			});
		}

		template<>
		EAttributeStorageResult FAttributeStorage::SetAttribute(FAttributeAllocationInfo* AttributeAllocationInfo, const FSoftObjectPath& Value)
		{
			//FSoftObjectPath can be hold has a FString and restore from it
			FString ValueStr = Value.ToString();
			return MultiSizeSetAttribute(AttributeAllocationInfo, Value, [&ValueStr]()->uint8*
			{
				return (uint8*)(*ValueStr);
			});
		}

		#define SPECIALIZE_SINGLE(X) \
			template INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::RegisterAttribute<X>(const FAttributeKey&, const X&, EAttributeProperty);\
			template INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::GetAttribute<X>(const FAttributeKey&, X&) const;\
			template INTERCHANGECORE_API FAttributeStorage::TAttributeHandle<X>::TAttributeHandle();\
			template INTERCHANGECORE_API FAttributeStorage::TAttributeHandle<X>::TAttributeHandle(const FAttributeKey& InKey, const FAttributeStorage* InAttributeStorage);\
			template INTERCHANGECORE_API bool FAttributeStorage::TAttributeHandle<X>::IsValid() const;\
			template INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::TAttributeHandle<X>::Get(X& Value) const;\
			template INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::TAttributeHandle<X>::Set(const X& Value);\
			template INTERCHANGECORE_API const FAttributeKey& FAttributeStorage::TAttributeHandle<X>::GetKey() const;\
			template INTERCHANGECORE_API FAttributeStorage::TAttributeHandle<X> FAttributeStorage::GetAttributeHandle<X>(const FAttributeKey&) const;\
			template INTERCHANGECORE_API FString UE::Interchange::AttributeValueToString(const X&);
		SPECIALIZE_SINGLE(bool);
		SPECIALIZE_SINGLE(FColor);
		SPECIALIZE_SINGLE(FDateTime);
		SPECIALIZE_SINGLE(double);
		SPECIALIZE_SINGLE(float);
		SPECIALIZE_SINGLE(FGuid);
		SPECIALIZE_SINGLE(int8);
		SPECIALIZE_SINGLE(int16);
		SPECIALIZE_SINGLE(int32);
		SPECIALIZE_SINGLE(int64);
		SPECIALIZE_SINGLE(FIntRect);
		SPECIALIZE_SINGLE(FLinearColor);
		SPECIALIZE_SINGLE(FRandomStream);
		SPECIALIZE_SINGLE(FTimespan);
		SPECIALIZE_SINGLE(FTwoVectors);
		SPECIALIZE_SINGLE(uint8);
		SPECIALIZE_SINGLE(uint16);
		SPECIALIZE_SINGLE(uint32);
		SPECIALIZE_SINGLE(uint64);
		SPECIALIZE_SINGLE(FVector2D);
		SPECIALIZE_SINGLE(FIntPoint);
		SPECIALIZE_SINGLE(FIntVector);
		SPECIALIZE_SINGLE(FVector2DHalf);
		SPECIALIZE_SINGLE(FFloat16);
		SPECIALIZE_SINGLE(FOrientedBox);
		SPECIALIZE_SINGLE(FFrameNumber);
		SPECIALIZE_SINGLE(FFrameRate);
		SPECIALIZE_SINGLE(FFrameTime);
		SPECIALIZE_SINGLE(FMatrix44f);
		SPECIALIZE_SINGLE(FMatrix44d);
		SPECIALIZE_SINGLE(FPlane4f);
		SPECIALIZE_SINGLE(FPlane4d);
		SPECIALIZE_SINGLE(FQuat4f);
		SPECIALIZE_SINGLE(FQuat4d);
		SPECIALIZE_SINGLE(FRotator3f);
		SPECIALIZE_SINGLE(FRotator3d);
		SPECIALIZE_SINGLE(FTransform3f);
		SPECIALIZE_SINGLE(FTransform3d);
		SPECIALIZE_SINGLE(FVector3f);
		SPECIALIZE_SINGLE(FVector3d);
		SPECIALIZE_SINGLE(FVector2f);
		SPECIALIZE_SINGLE(FVector4f);
		SPECIALIZE_SINGLE(FVector4d);
		SPECIALIZE_SINGLE(FBox2f);
		SPECIALIZE_SINGLE(FBox2D);
		SPECIALIZE_SINGLE(FBox3f);
		SPECIALIZE_SINGLE(FBox3d);
		SPECIALIZE_SINGLE(FBoxSphereBounds3f);
		SPECIALIZE_SINGLE(FBoxSphereBounds3d);
		SPECIALIZE_SINGLE(FSphere3f);
		SPECIALIZE_SINGLE(FSphere3d);
		#undef SPECIALIZE_SINGLE

		#define SPECIALIZE_NOGETTER(X) \
			template INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::RegisterAttribute<X>(const FAttributeKey&, const X&, EAttributeProperty);\
			template INTERCHANGECORE_API FAttributeStorage::TAttributeHandle<X>::TAttributeHandle();\
			template INTERCHANGECORE_API FAttributeStorage::TAttributeHandle<X>::TAttributeHandle(const FAttributeKey& InKey, const FAttributeStorage* InAttributeStorage);\
			template INTERCHANGECORE_API bool FAttributeStorage::TAttributeHandle<X>::IsValid() const;\
			template INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::TAttributeHandle<X>::Get(X& Value) const;\
			template INTERCHANGECORE_API EAttributeStorageResult FAttributeStorage::TAttributeHandle<X>::Set(const X& Value);\
			template INTERCHANGECORE_API const FAttributeKey& FAttributeStorage::TAttributeHandle<X>::GetKey() const;\
			template INTERCHANGECORE_API FAttributeStorage::TAttributeHandle<X> FAttributeStorage::GetAttributeHandle<X>(const FAttributeKey&) const;\
			template INTERCHANGECORE_API FString UE::Interchange::AttributeValueToString(const X&);
		SPECIALIZE_NOGETTER(FName);
		SPECIALIZE_NOGETTER(FString);
		SPECIALIZE_NOGETTER(FSoftObjectPath);
		SPECIALIZE_NOGETTER(TArray<uint8>);
		SPECIALIZE_NOGETTER(TArray64<uint8>);
		#undef SPECIALIZE_NOGETTER

	} //ns Interchange
} //ns UE
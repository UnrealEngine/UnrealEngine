// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/SameAs.h"
#include "CoreFwd.h"

struct FDoubleInterval;
struct FDoubleRange;
struct FDoubleRangeBound;
struct FFallbackStruct;
struct FFloatInterval;
struct FFloatRange;
struct FFloatRangeBound;
struct FFrameNumber;
struct FFrameRate;
struct FFrameTime;
struct FInt32Interval;
struct FInt32Range;
struct FInt32RangeBound;
struct FInterpCurveFloat;
struct FInterpCurveLinearColor;
struct FInterpCurveQuat;
struct FInterpCurveTwoVectors;
struct FInterpCurveVector2D;
struct FInterpCurveVector;
struct FPackedRemoteObjectHeader;
struct FPackedRemoteObjectPathName;
struct FPolyglotTextData;
struct FRandomStream;
struct FRemoteObjectBytes;
struct FRemoteObjectData;
struct FRemoteObjectId;
struct FRemoteObjectPathName;
struct FRemoteObjectReference;
struct FRemoteObjectTables;
struct FRemoteServerId;
struct FTwoVectors;
class FVariant;
template <class T> class FInterpCurvePoint;

namespace UE::CoreUObject::Private
{
	template <typename T>
	concept CStaticStructProvider = requires
	{
		{ T::StaticStruct() } -> UE::CSameAs<UScriptStruct*>;
	};

	template <typename T>
	struct TBaseStructureBase
	{
	};

	template <CStaticStructProvider T>
	struct TBaseStructureBase<T>
	{
		static UScriptStruct* Get()
		{
			return T::StaticStruct();
		}
	};
}

/**
 * TBaseStructure<T>::Get() returns the UScriptStruct which describes T: the result of T::StaticStruct() for a USTRUCT,
 * or the struct registered for one of the noexport core types specialized below.
 */
template <typename T>
struct TBaseStructure : UE::CoreUObject::Private::TBaseStructureBase<T>
{
};

template <typename T>
struct TBaseStructure<const T> : TBaseStructure<T>
{
};

template<> struct TBaseStructure<FIntPoint>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FIntVector>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInt64Vector2>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FIntVector4>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FLinearColor>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FColor>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FRandomStream>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FGuid>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FFallbackStruct>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInterpCurveFloat>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInterpCurveVector2D>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInterpCurveVector>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInterpCurveQuat>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInterpCurveTwoVectors>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInterpCurveLinearColor>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

// FInterpCurvePoint<T> is spelled out rather than using the FInterpCurvePoint* typedefs from Math/InterpCurvePoint.h, so they don't need to be included
template<> struct TBaseStructure<FInterpCurvePoint<float>>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInterpCurvePoint<FVector2D>>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInterpCurvePoint<FVector>>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInterpCurvePoint<FQuat>>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInterpCurvePoint<FTwoVectors>>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInterpCurvePoint<FLinearColor>>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FFloatRangeBound>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FFloatRange>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FDoubleRangeBound>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FDoubleRange>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInt32RangeBound>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInt32Range>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FFloatInterval>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FDoubleInterval>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FInt32Interval>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FFrameNumber>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FFrameTime>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FFrameRate>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FDateTime>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FVariant>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FPolyglotTextData>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FRemoteObjectId>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FRemoteObjectTables>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FRemoteObjectPathName>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FPackedRemoteObjectPathName>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FRemoteObjectBytes>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FPackedRemoteObjectHeader>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FRemoteObjectData>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FRemoteServerId>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FRemoteObjectReference>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FVector2D>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FVector>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FVector4>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FPlane>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FQuat>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FRotator>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FTransform>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FMatrix>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FBox2D>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FRay>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

template<> struct TBaseStructure<FSphere>
{
	static COREUOBJECT_API UScriptStruct* Get();
};

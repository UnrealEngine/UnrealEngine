// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/ConvertibleTo.h"
#include "Concepts/UEnum.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/IntRect.h"
#include "Math/Plane.h"
#include "Math/Range.h"
#include "Math/RangeBound.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "Templates/Identity.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/ValueOrError.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <type_traits>

class ALandscape;
class FProperty;
class ULandscapeEditLayerBase;
class ULandscapeInfo;
class ULandscapeLayerInfoObject;
struct FLandscapeTargetLayerSettings;

/**
 * Error reporting and argument validation for the script-exposed (Python / Blueprint callable) landscape functions.
 * Shared by the landscape engine modules only, hence the Internal folder.
 *
 * Errors are values. A function that can fail returns its error (FSuccessOrScriptError, TValueOrScriptError) and never raises it : only the
 * script function itself, the one the script called, raises, and returns straight after. It raises the error of a result with
 * RaiseIfError, and an error it finds itself with RaiseScriptError or RaiseScriptArgError:
 *
 *   void UFoo::SetBar_Script(float InBar, FName InBazName)
 *   {
 *       using namespace UE::Landscape;
 *
 *       if (RaiseIfError(ValidateArgInRange(InBar, FFloatRange::Inclusive(0.0f, 1.0f), TEXTVIEW("InBar"))))
 *       {
 *           return;
 *       }
 *
 *       const TValueOrScriptError<FBaz*> Baz = FindBaz(InBazName);
 *       if (RaiseIfError(Baz))
 *       {
 *           return;
 *       }
 *
 *       if (!Baz.GetValue()->SetBar(InBar))
 *       {
 *           RaiseScriptError(FString::Printf(TEXT("'%s' could not be changed."), *InBazName.ToString()));
 *       }
 *   }
 */
namespace UE::Landscape
{

/**
 * An error for the script that called the current function, as a value: the function that finds the problem returns it, and the script
 * function raises it. Nothing is reported until it is raised.
 */
struct FScriptError
{
	/** An error that is not about one argument, e.g. the state of the landscape. */
	explicit FScriptError(FString InMessage)
		: Message(MoveTemp(InMessage))
	{
	}

	/**
	 * An error about one argument of the script function.
	 * @param InArgName The C++ parameter name, reported as written: each scripting environment shows it under a different name.
	 * @param InMessage What is wrong with the argument, without the argument name.
	 */
	[[nodiscard]] static FScriptError ForArg(FStringView InArgName, FString InMessage)
	{
		FScriptError Error(MoveTemp(InMessage));
		Error.ArgName = InArgName;
		return Error;
	}

	[[nodiscard]] bool IsArgError() const
	{
		return !ArgName.IsEmpty();
	}

	/** @return the text the script author sees: Message, behind the argument name for an argument error */
	[[nodiscard]] LANDSCAPE_API FString ToString() const;

	/** The C++ name of the argument at fault, empty when the error is not about one argument. */
	FString ArgName;

	/** What is wrong and, where there is one, what the script author can do about it. */
	FString Message;
};

/**
 * The return type of a function that works for a script function and can fail with a script error. It holds the value or the error
 * and never raises by itself : the script function passes it to RaiseIfError.
 * HasValue() and HasError() tell which one it holds. It has no conversion to bool, which would read as a test of the value itself.
 * Return a value with MakeValue(Value), and an error by returning the FScriptError itself. A function passes on the error of a result
 * it got, of any value type, by returning that result:
 *
 *   TValueOrScriptError<FGuid> FindFooGuid(FName InName)
 *   {
 *       const TValueOrScriptError<FFoo*> Foo = FindFoo(InName);
 *       if (Foo.HasError())
 *       {
 *           return Foo;
 *       }
 *       return MakeValue(Foo.GetValue()->GetGuid());
 *   }
 */
template<typename ValueType>
class [[nodiscard]] TValueOrScriptError : public TValueOrError<ValueType, FScriptError>
{
public:
	using TValueOrError<ValueType, FScriptError>::TValueOrError;

	TValueOrScriptError(FScriptError InError)
		: TValueOrError<ValueType, FScriptError>(MakeError(MoveTemp(InError)))
	{
	}

	/** Takes the error of a result of another value type, to pass it on. Asserts when Other holds a value. */
	template<typename OtherValueType>
	TValueOrScriptError(const TValueOrScriptError<OtherValueType>& Other)
		: TValueOrError<ValueType, FScriptError>(MakeError(Other.GetError()))
	{
	}

private:
	// Would leave a result that holds neither a value nor an error, and that reads as a success for FSuccessOrScriptError
	using TValueOrError<ValueType, FScriptError>::StealError;
};

/**
 * The return type of a function that validates something for a script function: no value, or the error. HasError() tells whether it
 * holds one. Return success with MakeValue().
 */
using FSuccessOrScriptError = TValueOrScriptError<void>;

/**
 * Raises an error in the script that called the current function (a Python RuntimeError, prefixed with the class name). For an error
 * the script function finds itself, which should return straight after : the error of a result is raised with RaiseIfError.
 * The engine reports nothing without a script frame, so a C++ caller gets the text as an error in LogLandscape instead.
 * @param Message What is wrong and, where there is one, what the script author can do about it.
 */
LANDSCAPE_API void RaiseScriptError(const FString& Message);

/**
 * Raises an error about one argument of the script function, as RaiseScriptError does.
 * @param ArgName The C++ parameter name, reported as written: each scripting environment shows it under a different name.
 * @param Message What is wrong with the argument, without the argument name.
 */
LANDSCAPE_API void RaiseScriptArgError(FStringView ArgName, const FString& Message);

/**
 * Raises the error of a result, if it holds one. This is how a script function reports the error of a result, so that an error
 * cannot be found without being raised. Several checks can share one early return:
 *
 *   if (RaiseIfError(ValidateIsEditorWorld(this)) || RaiseIfError(ValidateArgFinite(InRotation, TEXTVIEW("InRotation"))))
 *   {
 *       return;
 *   }
 *
 * @return true when Result held an error, which was raised, in which case the calling function should return
 */
template<typename ValueType>
[[nodiscard]] bool RaiseIfError(const TValueOrScriptError<ValueType>& Result)
{
	if (Result.HasValue())
	{
		return false;
	}

	RaiseScriptError(Result.GetError().ToString());
	return true;
}

#if WITH_EDITOR
/**
 * Tests whether an object is in the editor world, for the script functions that edit a level : Play In Editor and preview worlds are
 * copies whose changes are lost, and editor-only updates (component re-registration, the edit layers merge) don't run in them.
 * @param WorldContextObject The object the script function was called on, or any object that can return its world.
 * @return the error for an object that is null or not in the editor world
 */
LANDSCAPE_API FSuccessOrScriptError ValidateIsEditorWorld(const UObject* WorldContextObject);

/**
 * Tests a landscape a script passed as an argument, before anything else is done with it.
 * @param Landscape The landscape the script passed, which can be null.
 * @param ArgName The C++ parameter name, reported as written: each scripting environment shows it under a different name.
 * @return the error, which names the argument, for a landscape that is null or destroyed, is not in the editor world (see
 * ValidateIsEditorWorld), or has no edit layers, which is the state of a landscape actor that was spawned without landscape data.
 */
LANDSCAPE_API FSuccessOrScriptError ValidateLandscapeArgIsEditable(const ALandscape* Landscape, FStringView ArgName = TEXTVIEW("InLandscape"));

/** @return the landscape info of the landscape, never null, or the error for a landscape that is not registered with its world */
LANDSCAPE_API TValueOrScriptError<ULandscapeInfo*> FindLandscapeInfo(const ALandscape& Landscape);

/**
 * Tests whether every streaming proxy of a landscape is loaded, for the edits that go through the landscape info and would miss the
 * components of an unloaded streaming proxy.
 * @param Action What the script function is about to do, to end the sentence "Load the whole landscape before ...".
 * @return the error for a landscape without a landscape info, or with an unloaded streaming proxy.
 */
LANDSCAPE_API FSuccessOrScriptError ValidateLandscapeIsFullyLoaded(const ALandscape& Landscape, const TCHAR* Action);

/**
 * @return the vertices covered by the whole landscape, including the streaming proxies that are not loaded, or the error for a landscape
 * without components. A landscape without a landscape info has no components either.
 */
LANDSCAPE_API TValueOrScriptError<FIntRect> FindCompleteLandscapeExtent(const ALandscape& Landscape);

/**
 * Tests whether a region of a landscape can be read or written as a whole, for the script functions that take a region: the landscape
 * data interface silently skips the vertices of a component that is not loaded.
 * @param Landscape The landscape the region is on.
 * @param Region The region the script passed, in landscape vertex coordinates. Min and Max are both inside the region.
 * @param ArgName The C++ parameter name, reported as written: each scripting environment shows it under a different name.
 * @return the error unless the landscape has a landscape info, Region lies inside the landscape's complete extent and every streaming
 * proxy it touches is loaded.
 */
LANDSCAPE_API FSuccessOrScriptError ValidateRegionArgIsLoaded(const ALandscape& Landscape, const FIntRect& Region, FStringView ArgName = TEXTVIEW("InRegion"));

/**
 * Tests whether the merged result of the edit layers can be read. It doesn't run the pending merge : a script function that reads the
 * merged result calls ForceUpdateLayersContent itself, as a script doesn't let the landscape tick between a write and a read.
 * @return the error where the edit layers never merge, which is without rendering (commandlet or -NullRHI).
 */
LANDSCAPE_API FSuccessOrScriptError ValidateLandscapeMergedResultIsAvailable(const ALandscape& Landscape);

/**
 * Finds an edit layer of a landscape by name.
 * @param EditLayerName The name the script passed.
 * @param ArgName The C++ parameter name of EditLayerName, reported as written.
 * @return the edit layer, never null, or the error when the landscape has no edit layer of that name.
 */
LANDSCAPE_API TValueOrScriptError<const ULandscapeEditLayerBase*> FindEditLayer(const ALandscape& Landscape, FName EditLayerName,
	FStringView ArgName = TEXTVIEW("InEditLayerName"));

/**
 * Finds an edit layer whose stored height and weight data can be read.
 * @return the edit layer, never null, or the error when the landscape has no edit layer of that name or when the edit layer has no data
 * of its own (a computed one).
 */
LANDSCAPE_API TValueOrScriptError<const ULandscapeEditLayerBase*> FindReadableEditLayer(const ALandscape& Landscape, FName EditLayerName,
	FStringView ArgName = TEXTVIEW("InEditLayerName"));

/**
 * Finds an edit layer whose stored height and weight data can be written. It doesn't test whether the edit layer is locked.
 * @return the edit layer, never null, or the error when the landscape has no edit layer of that name or when the edit layer is not one
 * the editing tools can write (a computed one).
 */
LANDSCAPE_API TValueOrScriptError<const ULandscapeEditLayerBase*> FindWritableEditLayer(const ALandscape& Landscape, FName EditLayerName,
	FStringView ArgName = TEXTVIEW("InEditLayerName"));

/**
 * Finds the position in the edit layer stack of an edit layer a script passed as an argument.
 * @param EditLayer The edit layer the script passed, which can be null or belong to another landscape.
 * @param ArgName The C++ parameter name of EditLayer, reported as written.
 * @return the index of the edit layer in the landscape's edit layers, or the error for a null edit layer or one the landscape doesn't have.
 */
LANDSCAPE_API TValueOrScriptError<int32> FindEditLayerIndex(const ALandscape& Landscape, const ULandscapeEditLayerBase* EditLayer,
	FStringView ArgName = TEXTVIEW("InEditLayer"));

/**
 * Finds a target layer of a landscape by name.
 * @param TargetLayerName The name the script passed.
 * @param ArgName The C++ parameter name of TargetLayerName, reported as written.
 * @return the settings of the target layer, never null and valid until the landscape's target layers change, or the error when the
 * landscape has no target layer of that name.
 */
LANDSCAPE_API TValueOrScriptError<const FLandscapeTargetLayerSettings*> FindTargetLayerSettings(const ALandscape& Landscape, FName TargetLayerName,
	FStringView ArgName = TEXTVIEW("InTargetLayerName"));

/**
 * Finds the layer info of a target layer, which the weight data of the target layer is stored under.
 * @return the layer info, never null, or the error when the landscape has no target layer of that name or when the target layer has no
 * layer info yet.
 */
LANDSCAPE_API TValueOrScriptError<ULandscapeLayerInfoObject*> FindTargetLayerInfo(const ALandscape& Landscape, FName TargetLayerName,
	FStringView ArgName = TEXTVIEW("InTargetLayerName"));

/**
 * Tests whether a layer info can be assigned to a target layer. A layer info carries the name of the one target layer it is for, which
 * also keeps it from being assigned to two target layers of a landscape.
 * @param TargetLayerName The name of the target layer the layer info is for.
 * @param LayerInfo The layer info the script passed.
 * @param ArgName The C++ parameter name of LayerInfo, reported as written.
 * @return the error when the layer info is for a layer of another name.
 */
LANDSCAPE_API FSuccessOrScriptError ValidateLayerInfoArgFitsTargetLayerName(FName TargetLayerName, const ULandscapeLayerInfoObject& LayerInfo,
	FStringView ArgName = TEXTVIEW("InLayerInfo"));

/**
 * Tests whether a target layer name is not the one of the visibility layer, which holds the landscape's holes. The editor doesn't let a
 * user remove it or change its layer info : the landscape recognizes its weight data by the layer info ALandscapeProxy::VisibilityLayer.
 * @param TargetLayerName The name the script passed.
 * @param ArgName The C++ parameter name of TargetLayerName, reported as written.
 * @return the error for the name of the visibility layer.
 */
LANDSCAPE_API FSuccessOrScriptError ValidateTargetLayerArgIsNotVisibilityLayer(FName TargetLayerName, FStringView ArgName = TEXTVIEW("InTargetLayerName"));
#endif // WITH_EDITOR

namespace Private
{
	template<typename T>
	concept CHasContainsNaN = requires(const T& Value)
	{
		{ Value.ContainsNaN() } -> UE::CConvertibleTo<bool>;
	};

	template<typename T>
	concept CHasToString = requires(const T& Value) { { Value.ToString() } -> UE::CConvertibleTo<FString>; };

	// A plane inherits ContainsNaN() from its vector base, which ignores its W component
	template<typename T>
	concept CIsPlane = std::is_same_v<T, FPlane4f> || std::is_same_v<T, FPlane4d>;

	/**
	 * Tests whether a value is free of NaN and infinity.
	 * @tparam T A floating point type, a math type with ContainsNaN() (TVector, TQuat, TRotator, TPlane, ...), FLinearColor, or any other
	 * type, which is always finite.
	 * @param Value The value to test.
	 * @return true when Value is a finite number, or when every component is finite for the math types and FLinearColor. Always true for
	 * integer types.
	 */
	template<typename T>
	bool IsFiniteValue(const T& Value)
	{
		if constexpr (std::is_floating_point_v<T>)
		{
			return FMath::IsFinite(Value);
		}
		else if constexpr (CIsPlane<T>)
		{
			return !Value.ContainsNaN() && FMath::IsFinite(Value.W);
		}
		else if constexpr (CHasContainsNaN<T>)
		{
			// Despite the name, ContainsNaN() on the math types rejects infinities as well
			return !Value.ContainsNaN();
		}
		else if constexpr (std::is_same_v<T, FLinearColor>)
		{
			// FLinearColor has no ContainsNaN()
			return FMath::IsFinite(Value.R) && FMath::IsFinite(Value.G) && FMath::IsFinite(Value.B) && FMath::IsFinite(Value.A);
		}
		else
		{
			return true;
		}
	}

	/** The ClampMin / ClampMax metadata of a property. A side is unset when the property does not declare it. */
	struct FPropertyClampRange
	{
		TOptional<double> Min;
		TOptional<double> Max;
	};

	/** Always empty in a build without property metadata (!WITH_METADATA). */
	LANDSCAPE_API FPropertyClampRange GetPropertyClampRange(const FProperty& Property);

	/** Asserts when OwnerStruct has no property named PropertyName. */
	LANDSCAPE_API const FProperty& FindPropertyChecked(const UStruct* OwnerStruct, FName PropertyName);

	/** Asserts when OwnerStruct has no property stored at Offset, which is the case for a member that is not a UPROPERTY. */
	LANDSCAPE_API const FProperty& FindPropertyByOffsetChecked(const UStruct* OwnerStruct, int32 Offset);

	/**
	 * Finds the reflected property of a UPROPERTY member from a pointer to that member. A member pointer carries no name, so the
	 * property is matched on where the member sits in the class.
	 */
	template<typename ClassType, typename MemberType>
		requires std::is_base_of_v<UObject, ClassType> && std::is_object_v<MemberType>
	const FProperty& FindPropertyChecked(MemberType ClassType::* Member)
	{
		const ClassType* DefaultObject = GetDefault<ClassType>();
		const int32 Offset = static_cast<int32>(
			reinterpret_cast<const uint8*>(&(DefaultObject->*Member)) - reinterpret_cast<const uint8*>(DefaultObject));
		return FindPropertyByOffsetChecked(ClassType::StaticClass(), Offset);
	}

	/** The error of the ValidateArgNotNull overloads, which only differ in how they test their argument. */
	inline FScriptError MakeNullArgumentError(FStringView ArgName)
	{
		return FScriptError::ForArg(ArgName, TEXT("Value: None is not allowed"));
	}
}

/**
 * Formats a script argument for an error message.
 * @tparam T A type with a ToString() member (math types), an enum, or one LexToSanitizedString accepts (scalars).
 * @param Value The argument value to format.
 * @return The result of Value.ToString() when the type has one; the entry name for a UENUM and the underlying integer for any other
 * enum; of LexToSanitizedString(Value) otherwise.
 */
template<typename T>
FString ArgValueToString(const T& Value)
{
	if constexpr (Private::CHasToString<T>)
	{
		return Value.ToString();
	}
	else if constexpr (UE::CUEnum<T>)
	{
		return StaticEnum<T>()->GetNameStringByValue(static_cast<int64>(Value));
	}
	else if constexpr (std::is_enum_v<T>)
	{
		return LexToSanitizedString(static_cast<int64>(Value));
	}
	else
	{
		return LexToSanitizedString(Value);
	}
}

/**
 * Tests whether a script argument is finite.
 * Use this for the math types (TVector, TQuat, TRotator, ...), which ValidateArgInRange does not take.
 * @tparam T Any type IsFiniteValue and ArgValueToString accept.
 * @param Value The argument value the script passed.
 * @param ArgName The C++ parameter name, reported as written: each scripting environment shows it under a different name.
 * @return the error, which names the argument, when Value is not finite; the script function should then raise it and return without
 * using Value:
 *
 *   if (RaiseIfError(ValidateArgFinite(InRotation, TEXTVIEW("InRotation"))))
 *   {
 *       return;
 *   }
 */
template<typename T>
FSuccessOrScriptError ValidateArgFinite(const T& Value, FStringView ArgName)
{
	if (!Private::IsFiniteValue(Value))
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("Value: %s is not finite"), *ArgValueToString(Value)));
	}

	return MakeValue();
}

/**
 * Tests whether a script argument is finite and inside a range. A non-finite value gives the ValidateArgFinite error.
 * The range says which bounds there are and whether each one is inclusive:
 *
 *   ValidateArgInRange(InOpacity, FFloatRange::Inclusive(0.0f, 1.0f), TEXTVIEW("InOpacity"))
 *   ValidateArgInRange(InRadius, FFloatRange::GreaterThan(0.0f), TEXTVIEW("InRadius"))
 *   ValidateArgInRange(InLODCount, FInt32Range::AtMost(7), TEXTVIEW("InLODCount"))
 *
 * @tparam T An arithmetic type. Deduced from Value alone, so Range is a TRange<T>: FFloatRange for a float, FInt32Range for an int32.
 * @param Value The argument value the script passed.
 * @param Range The accepted values.
 * @param ArgName The C++ parameter name, reported as written: each scripting environment shows it under a different name.
 * @return the error, which names the argument, when Value is not finite or outside Range.
 */
template<typename T>
	requires std::is_arithmetic_v<T>
FSuccessOrScriptError ValidateArgInRange(const T& Value, const TRange<TIdentity_T<T>>& Range, FStringView ArgName)
{
	if (FSuccessOrScriptError Finite = ValidateArgFinite(Value, ArgName); Finite.HasError())
	{
		return Finite;
	}

	if (Range.Contains(Value))
	{
		return MakeValue();
	}

	// A range with no bound at all contains every value, so at least one side is closed here
	const TRangeBound<T> Lower = Range.GetLowerBound();
	const TRangeBound<T> Upper = Range.GetUpperBound();
	FString Expected;
	if (Lower.IsClosed() && Upper.IsClosed())
	{
		Expected = FString::Printf(TEXT("valid range: %s%s, %s%s"),
			Lower.IsInclusive() ? TEXT("[") : TEXT("("),
			*ArgValueToString(Lower.GetValue()),
			*ArgValueToString(Upper.GetValue()),
			Upper.IsInclusive() ? TEXT("]") : TEXT(")"));
	}
	else if (Lower.IsClosed())
	{
		Expected = FString::Printf(TEXT("%s %s"), Lower.IsInclusive() ? TEXT("minimum:") : TEXT("must be greater than"), *ArgValueToString(Lower.GetValue()));
	}
	else
	{
		Expected = FString::Printf(TEXT("%s %s"), Upper.IsInclusive() ? TEXT("maximum:") : TEXT("must be less than"), *ArgValueToString(Upper.GetValue()));
	}

	return FScriptError::ForArg(ArgName, FString::Printf(TEXT("Value: %s, %s"), *ArgValueToString(Value), *Expected));
}

/**
 * Tests whether a script argument differs from a value that is not accepted.
 * Use this to reject a sentinel (an enum's Invalid entry, INDEX_NONE, ...).
 * @tparam T Any type with operator== that ArgValueToString accepts. Deduced from Value alone.
 * @param Value The argument value the script passed.
 * @param Other The value that is not accepted, converted to T.
 * @param ArgName The C++ parameter name, reported as written: each scripting environment shows it under a different name.
 * @return the error, which names the argument, when Value equals Other.
 */
template<typename T>
FSuccessOrScriptError ValidateArgNotEqual(const T& Value, const TIdentity_T<T>& Other, FStringView ArgName)
{
	if (Value == Other)
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("Value: %s is not allowed"), *ArgValueToString(Value)));
	}

	return MakeValue();
}

/**
 * Tests whether a script argument equals the one value that is accepted.
 * @tparam T Any type with operator== that ArgValueToString accepts. Deduced from Value alone.
 * @param Value The argument value the script passed.
 * @param Other The only accepted value, converted to T.
 * @param ArgName The C++ parameter name, reported as written: each scripting environment shows it under a different name.
 * @return the error, which names the argument, when Value differs from Other.
 */
template<typename T>
FSuccessOrScriptError ValidateArgEqual(const T& Value, const TIdentity_T<T>& Other, FStringView ArgName)
{
	if (!(Value == Other))
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("Value: %s, expected: %s"),
			*ArgValueToString(Value),
			*ArgValueToString(Other)));
	}

	return MakeValue();
}

/**
 * Tests whether a script argument is a non-null pointer (not None in Python).
 * Only tests for null: an object that was destroyed but not yet garbage collected is still accepted through a raw pointer.
 * @tparam T The type pointed to. Deduced from Value.
 * @param Value The pointer the script passed.
 * @param ArgName The C++ parameter name, reported as written: each scripting environment shows it under a different name.
 * @return the error, which names the argument, when Value is null; the script function should then raise it and return without using
 * Value:
 *
 *   if (RaiseIfError(ValidateArgNotNull(InEditLayer, TEXTVIEW("InEditLayer"))))
 *   {
 *       return;
 *   }
 */
template<typename T>
FSuccessOrScriptError ValidateArgNotNull(const T* Value, FStringView ArgName)
{
	if (Value == nullptr)
	{
		return Private::MakeNullArgumentError(ArgName);
	}

	return MakeValue();
}

/**
 * Overload for a TObjectPtr, which is tested without being resolved.
 * @tparam T The type pointed to. Deduced from Value.
 */
template<typename T>
FSuccessOrScriptError ValidateArgNotNull(const TObjectPtr<T>& Value, FStringView ArgName)
{
	if (!Value)
	{
		return Private::MakeNullArgumentError(ArgName);
	}

	return MakeValue();
}

/**
 * Overload for a TWeakObjectPtr. Also gives the error when the object it pointed to was destroyed, since the pointer then resolves to null.
 * @tparam T The type pointed to. Deduced from Value.
 */
template<typename T>
FSuccessOrScriptError ValidateArgNotNull(const TWeakObjectPtr<T>& Value, FStringView ArgName)
{
	if (!Value.IsValid())
	{
		return Private::MakeNullArgumentError(ArgName);
	}

	return MakeValue();
}

/**
 * Tests whether a script argument is finite and inside the ClampMin / ClampMax metadata of the property it is about to be written to, so
 * a script is held to the limits the details panel enforces. A property with neither metadata accepts any finite value.
 * The metadata only exists in editor builds: elsewhere only the finite check applies.
 * @tparam T An arithmetic type. Deduced from Value.
 * @param Property The property whose ClampMin / ClampMax metadata bounds the value.
 * @param Value The argument value the script passed.
 * @param ArgName The C++ parameter name, reported as written: each scripting environment shows it under a different name.
 * @return the error, which names the argument, when the property does not accept Value.
 */
template<typename T>
	requires std::is_arithmetic_v<T>
FSuccessOrScriptError ValidateArgInPropertyRange(const FProperty& Property, const T& Value, FStringView ArgName)
{
	// Narrowed to T before comparing, as the details panel does: the float 0.01f is below the double 0.01 the metadata parses to
	const Private::FPropertyClampRange ClampRange = Private::GetPropertyClampRange(Property);
	const TRangeBound<T> Lower = ClampRange.Min.IsSet() ? TRangeBound<T>::Inclusive(static_cast<T>(ClampRange.Min.GetValue())) : TRangeBound<T>::Open();
	const TRangeBound<T> Upper = ClampRange.Max.IsSet() ? TRangeBound<T>::Inclusive(static_cast<T>(ClampRange.Max.GetValue())) : TRangeBound<T>::Open();
	return ValidateArgInRange(Value, TRange<T>(Lower, Upper), ArgName);
}

/**
 * Overload that looks the property up by name. Asserts when OwnerStruct has no such property.
 *
 *   if (RaiseIfError(ValidateArgInPropertyRange(StaticClass(), GET_MEMBER_NAME_CHECKED(ThisClass, MyProperty), InMyProperty, TEXTVIEW("InMyProperty"))))
 *   {
 *       return;
 *   }
 *
 * @param OwnerStruct The class or struct that declares the property.
 * @param PropertyName The name of the property whose ClampMin / ClampMax metadata bounds the value.
 */
template<typename T>
	requires std::is_arithmetic_v<T>
FSuccessOrScriptError ValidateArgInPropertyRange(const UStruct* OwnerStruct, FName PropertyName, const T& Value, FStringView ArgName)
{
	return ValidateArgInPropertyRange(Private::FindPropertyChecked(OwnerStruct, PropertyName), Value, ArgName);
}

/**
 * Overload that takes the property as a pointer to the UPROPERTY member of a UObject class, so a renamed or removed member fails to
 * compile. Asserts when the member is not a UPROPERTY. A bitfield member cannot be named this way.
 *
 *   if (RaiseIfError(ValidateArgInPropertyRange<&ThisClass::MyProperty>(InMyProperty, TEXTVIEW("InMyProperty"))))
 *   {
 *       return;
 *   }
 *
 * @tparam Member Pointer to the member whose ClampMin / ClampMax metadata bounds the value.
 */
template<auto Member, typename T>
	requires std::is_member_object_pointer_v<decltype(Member)> && std::is_arithmetic_v<T>
FSuccessOrScriptError ValidateArgInPropertyRange(const T& Value, FStringView ArgName)
{
	return ValidateArgInPropertyRange(Private::FindPropertyChecked(Member), Value, ArgName);
}

} // namespace UE::Landscape

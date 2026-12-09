// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InputTriggers.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Misc/EnumClassFlags.h"
#include "UObject/StructOpsTypeTraits.h"

#include "CadenceInputReplicatedInputEntry.generated.h"

class UInputAction;
class UPackageMap;

/** What the server knows about an input it forwards to the clients that do not control the player. */
enum class EVerseForwardedInputFlags : uint8
{
	None = 0,
	// The owner reports this phase frame after frame: a held input the proxies keep raising while nothing new arrives.
	Streaming = 1 << 0,
	// A release the server made up (a reset, the owner's controller gone); the proxies drop the input without raising it.
	SilentRelease = 1 << 1,
};
ENUM_CLASS_FLAGS(EVerseForwardedInputFlags);

/**
 * Represents a single input event that has occurred and needs to be replicated.
 */
USTRUCT()
struct FVerseReplicatedInputEntry
{
	GENERATED_BODY()

	UPROPERTY()
	FVector InputValue = FVector::ZeroVector;

	UPROPERTY()
	float ElapsedTime = 0.0f;

	UPROPERTY()
	ETriggerEvent TriggerEvent = ETriggerEvent::None;

	// The network server frame the client acted on this input, INDEX_NONE when the client had no network server frame available.
	UPROPERTY()
	int32 ServerFrame = INDEX_NONE;

	// The client send that first carried this input, or 0 if it has not been sent. The server uses it to skip resent copies and to acknowledge the input.
	// On an input the server forwards to simulated proxies, the forward's index instead.
	UPROPERTY()
	uint64 SendIndex = 0;

	// Set by the server on an input it forwards to simulated proxies (EVerseForwardedInputFlags); 0 on a client's own send.
	UPROPERTY()
	uint8 ForwardFlags = 0;

	// Sub-step input: where in ServerFrame's physics step the client frame that took this input began, in 1/256ths; 0 without one.
	UPROPERTY()
	uint8 ServerFrameFraction = 0;

	// Client only, not sent: world time the client queued this input, which bounds how long it is resent.
	double ClientQueueTimeSeconds = 0.0;

	// Started, Canceled and Completed change the server's view of whether the input is active, so losing one leaves it stuck.
	bool IsEdgeEvent() const
	{
		return TriggerEvent == ETriggerEvent::Started || TriggerEvent == ETriggerEvent::Canceled || TriggerEvent == ETriggerEvent::Completed;
	}

	/** A component with a magnitude up to 1 is sent as a whole number of 1/ValueGridScale steps: about a controller stick's own resolution. */
	static constexpr double ValueGridScale = 32768.0;
	/** A hold time up to ElapsedGridMaxSeconds is sent as a whole number of 1/ElapsedGridScale second steps, 0.244 ms. */
	static constexpr double ElapsedGridScale = 4096.0;
	static constexpr float ElapsedGridMaxSeconds = 256.0f;

	/**
	 * A value on the network's grid, as the owning client's input stack hands it to every reader:
	 * a component up to 1 in magnitude rounded to a whole number of 1/StepsPerUnit, and to one step rather than zero, so a held input never
	 * reads as released; a larger one to the nearest float; and a zero of either sign as +0, the one zero the wire carries. A component beyond
	 * a float's range, or not finite, is left as is. StepsPerUnit is a power of two up to ValueGridScale.
	 */
	static FVector RoundToSentPrecision(const FVector& Value, double StepsPerUnit = ValueGridScale)
	{
		FVector Rounded;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double Component = Value[Axis];
			const double Magnitude = FMath::Abs(Component);
			if (Component == 0.0)
			{
				Rounded[Axis] = 0.0;
			}
			else if (Magnitude <= 1.0)
			{
				const double Steps = FMath::Max(FMath::RoundHalfFromZero(Magnitude * StepsPerUnit), 1.0);
				Rounded[Axis] = FMath::Sign(Component) * Steps / StepsPerUnit;
			}
			else
			{
				Rounded[Axis] = Magnitude <= static_cast<double>(TNumericLimits<float>::Max()) ? static_cast<double>(static_cast<float>(Component)) : Component;
			}
		}
		return Rounded;
	}

	/**
	 * A hold time on the network's grid, as the owning client's input stack hands it to every reader:
	 * rounded to a whole number of 1/StepsPerSecond up to ElapsedGridMaxSeconds, a time under half a step kept as is so it never becomes zero,
	 * and a negative or non-finite one as 0, as every receiver takes it. StepsPerSecond is a power of two up to ElapsedGridScale.
	 */
	static float RoundElapsedToSentPrecision(float ElapsedTime, double StepsPerSecond = ElapsedGridScale)
	{
		if (!FMath::IsFinite(ElapsedTime) || ElapsedTime <= 0.0f)
		{
			return 0.0f;
		}
		if (ElapsedTime <= ElapsedGridMaxSeconds)
		{
			const float Rounded = static_cast<float>(FMath::RoundHalfFromZero(static_cast<double>(ElapsedTime) * StepsPerSecond) / StepsPerSecond);
			return Rounded > 0.0f ? Rounded : ElapsedTime;
		}
		return ElapsedTime;
	}

	// ServerFrameFraction as a fraction of the step, and a fraction floored into the byte so a decoded instant never lands after its frame.
	float GetStepFraction() const { return static_cast<float>(ServerFrameFraction) / 256.0f; }
	static uint8 EncodeStepFraction(float Fraction) { return static_cast<uint8>(FMath::Clamp(FMath::FloorToInt32(Fraction * 256.0f), 0, 255)); }

	CADENCEINPUT_API bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);

	// How many bits of ForwardFlags are sent: one per EVerseForwardedInputFlags flag.
	static constexpr uint32 ForwardFlagsBitCount = 2;
	static constexpr uint8 ForwardFlagsMask = (1 << ForwardFlagsBitCount) - 1;
};

template<>
struct TStructOpsTypeTraits<FVerseReplicatedInputEntry>: public TStructOpsTypeTraitsBase2<FVerseReplicatedInputEntry>
{
	enum
	{
		WithNetSerializer = true,
		WithNetSharedSerialization = true,
	};
};

/**
 * The inputs of one input action in a client send.
 */
USTRUCT()
struct FVerseReplicatedActionInputs
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<const UInputAction> InputAction;

	UPROPERTY()
	TArray<FVerseReplicatedInputEntry> Inputs;
};

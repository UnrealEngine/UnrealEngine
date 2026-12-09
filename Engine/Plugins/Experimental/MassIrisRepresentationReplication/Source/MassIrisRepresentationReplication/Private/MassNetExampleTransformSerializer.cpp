// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNetExampleTransformSerializer.h"
#include "MassNetFragmentSerializer.h"
#include "MassNetTypes.h"               // LogMassIrisReplication (core public, MASSIRISREPLICATION_API)
#include "MassIrisRepresentationReplicationSettings.h"
#include "Mass/EntityFragments.h"
#include "Misc/DelayedAutoRegister.h"

namespace
{
	// Smallest-three component range: each non-largest quaternion component lies in
	// [-1/sqrt2, +1/sqrt2].
	constexpr double kQuatComponentRange = 0.7071067811865476;

	// Quantize one position axis to int16 within +/-WorldBoundCm. Out-of-bounds values
	// saturate (clamp before quantize) rather than wrap.
	int16 QuantizePositionAxis(double Value)
	{
		const double Bound = FMassNetExampleTransformSerializer::WorldBoundCm;
		// Map non-finite input to the origin. Without this, FMath::Clamp would fold NaN/Inf to the
		// world bound - a well-defined but wrong position - rather than reject it.
		if (!FMath::IsFinite(Value))
		{
			return 0;
		}
		const double Clamped = FMath::Clamp(Value, -Bound, Bound);
		return static_cast<int16>(FMath::RoundToInt(Clamped / Bound * 32767.0));
	}

	double DequantizePositionAxis(int16 Quantized)
	{
		const double Bound = FMassNetExampleTransformSerializer::WorldBoundCm;
		return static_cast<double>(Quantized) / 32767.0 * Bound;
	}

	// Write an int16 little-endian via explicit per-byte shifts. Cast through uint16 so the
	// shift is on an unsigned value (no implementation-defined signed shift).
	void WriteInt16LE(int16 Value, uint8* Out)
	{
		const uint16 Bits = static_cast<uint16>(Value);
		Out[0] = static_cast<uint8>(Bits & 0xFF);
		Out[1] = static_cast<uint8>((Bits >> 8) & 0xFF);
	}

	int16 ReadInt16LE(const uint8* In)
	{
		const uint16 Bits = static_cast<uint16>(static_cast<uint16>(In[0]) | (static_cast<uint16>(In[1]) << 8));
		return static_cast<int16>(Bits);
	}

	// Encode one non-largest quaternion component to a 10-bit value.
	uint32 EncodeQuatComponent(double Component)
	{
		const double Normalized = (Component / kQuatComponentRange + 1.0) * 0.5 * 1023.0;
		const int32 Rounded = FMath::Clamp(FMath::RoundToInt(Normalized), 0, 1023);
		return static_cast<uint32>(Rounded);
	}

	double DecodeQuatComponent(uint32 Encoded)
	{
		return (static_cast<double>(Encoded) / 1023.0 * 2.0 - 1.0) * kQuatComponentRange;
	}
}

void FMassNetExampleTransformSerializer::Pack(const void* Fragment, void* SlotBytes) const
{
	const FTransformFragment* TransformFragment = static_cast<const FTransformFragment*>(Fragment);
	const FTransform& Transform = TransformFragment->GetTransform();
	uint8* Out = static_cast<uint8*>(SlotBytes);

	// Position: int16-per-axis little-endian, 6 bytes.
	const FVector Translation = Transform.GetTranslation();
	WriteInt16LE(QuantizePositionAxis(Translation.X), Out + 0);
	WriteInt16LE(QuantizePositionAxis(Translation.Y), Out + 2);
	WriteInt16LE(QuantizePositionAxis(Translation.Z), Out + 4);

	// Rotation: smallest-three quaternion, 2-bit largest index + 3x10-bit components.
	FQuat Rotation = Transform.GetRotation();
	Rotation.Normalize();

	double Components[4] = { Rotation.X, Rotation.Y, Rotation.Z, Rotation.W };

	int32 MaxIdx = 0;
	double MaxMagnitude = FMath::Abs(Components[0]);
	for (int32 Index = 1; Index < 4; ++Index)
	{
		const double Magnitude = FMath::Abs(Components[Index]);
		if (Magnitude > MaxMagnitude)
		{
			MaxMagnitude = Magnitude;
			MaxIdx = Index;
		}
	}

	// q and -q are the same rotation. If the largest component is negative, negate the whole
	// quaternion so the dropped (largest) component is non-negative and need not be transmitted.
	if (Components[MaxIdx] < 0.0)
	{
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Components[Index] = -Components[Index];
		}
	}

	// Encode the three non-largest components in ascending original-index order.
	uint32 Encoded[3] = { 0, 0, 0 };
	int32 EncodedCount = 0;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		if (Index == MaxIdx)
		{
			continue;
		}
		Encoded[EncodedCount++] = EncodeQuatComponent(Components[Index]);
	}

	const uint32 Packed = (static_cast<uint32>(MaxIdx) << 30)
		| (Encoded[0] << 20)
		| (Encoded[1] << 10)
		| Encoded[2];

	Out[6] = static_cast<uint8>(Packed & 0xFF);
	Out[7] = static_cast<uint8>((Packed >> 8) & 0xFF);
	Out[8] = static_cast<uint8>((Packed >> 16) & 0xFF);
	Out[9] = static_cast<uint8>((Packed >> 24) & 0xFF);
}

void FMassNetExampleTransformSerializer::Unpack(const void* SlotBytes, void* Fragment) const
{
	const uint8* In = static_cast<const uint8*>(SlotBytes);
	FTransformFragment* TransformFragment = static_cast<FTransformFragment*>(Fragment);
	FTransform& Transform = TransformFragment->GetMutableTransform();

	// Position: int16-per-axis little-endian, 6 bytes.
	const FVector Translation(
		DequantizePositionAxis(ReadInt16LE(In + 0)),
		DequantizePositionAxis(ReadInt16LE(In + 2)),
		DequantizePositionAxis(ReadInt16LE(In + 4)));

	// Rotation: decode the pinned bit layout.
	const uint32 Packed = static_cast<uint32>(In[6])
		| (static_cast<uint32>(In[7]) << 8)
		| (static_cast<uint32>(In[8]) << 16)
		| (static_cast<uint32>(In[9]) << 24);

	const int32 MaxIdx = static_cast<int32>((Packed >> 30) & 0x3);
	const uint32 Encoded[3] = {
		(Packed >> 20) & 0x3FF,
		(Packed >> 10) & 0x3FF,
		Packed & 0x3FF
	};

	double Components[4] = { 0.0, 0.0, 0.0, 0.0 };
	int32 EncodedCount = 0;
	double SumOfSquares = 0.0;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		if (Index == MaxIdx)
		{
			continue;
		}
		const double Component = DecodeQuatComponent(Encoded[EncodedCount++]);
		Components[Index] = Component;
		SumOfSquares += Component * Component;
	}

	// The largest component was non-negative by construction (sign normalized on pack).
	Components[MaxIdx] = FMath::Sqrt(FMath::Max(0.0, 1.0 - SumOfSquares));

	FQuat Rotation(Components[0], Components[1], Components[2], Components[3]);
	Rotation.Normalize();

	Transform.SetTranslation(Translation);
	Transform.SetRotation(Rotation);
	// Scale is not part of the wire format: any scale the source fragment carried is dropped and
	// reconstructed as identity here. Position + rotation only.
	Transform.SetScale3D(FVector::OneVector);
}

FName FMassNetExampleTransformSerializer::GetVersionTag() const
{
	// SlotSize and WorldBoundCm are folded into the tag, so changing either auto-rebuilds the SchemaId
	// on both ends with no manual step. The "v1" literal covers the same-size layout changes the folded
	// values miss - the quaternion bit packing, the position/quaternion quantization mapping, or byte
	// order - which must hand-bump "v1", or the SchemaId stays the same and a mismatched peer silently
	// mis-deserializes. Built once from compile-time constants.
	static const FName VersionTag(*FString::Printf(TEXT("ExampleXform.v1.s%u.b%lld"),
		SlotSize, static_cast<int64>(FMath::RoundToInt(WorldBoundCm))));
	return VersionTag;
}

static FMassNetExampleTransformSerializer GExampleTransformSerializer;
static bool bExampleTransformRegistrationRan = false;
static const IMassNetFragmentSerializer* GExampleTransformRegisteredByThisModule = nullptr;

FMassNetExampleTransformSerializer::ERegistrationState FMassNetExampleTransformSerializer::GetRegistrationState()
{
	if (!bExampleTransformRegistrationRan)
	{
		return ERegistrationState::NotRun;
	}
	return ComputeRegistrationState(FMassNetFragmentSerializerRegistry::Get().Find(FTransformFragment::StaticStruct())
		, GExampleTransformRegisteredByThisModule);
}

FMassNetExampleTransformSerializer::ERegistrationState FMassNetExampleTransformSerializer::ComputeRegistrationState(const IMassNetFragmentSerializer* Registered, const IMassNetFragmentSerializer* RegisteredByThisModule)
{
	if (Registered == nullptr)
	{
		return ERegistrationState::NotRegistered;
	}
	if (Registered == RegisteredByThisModule)
	{
		return ERegistrationState::Registered;
	}
	// Another module's serializer is only an override if ours was there first; if the opt-in was off at
	// startup, a restart registers ours, though a module registering after it would replace it again.
	return RegisteredByThisModule != nullptr ? ERegistrationState::Overridden : ERegistrationState::NotRegistered;
}

void FMassNetExampleTransformSerializer::UnregisterIfActive()
{
	// On module unload, drop our pointer from the process-wide registry so it can't dangle. The Registered
	// check is not crash-safety (Unregister already no-ops for an absent type) - it ensures we remove
	// only this module's serializer, never one another module registered over us (last writer wins).
	// Safe as a plain check-then-act because registry mutation is game-thread-only (module lifecycle
	// and the EndOfEngineInit registration).
	if (GetRegistrationState() == ERegistrationState::Registered)
	{
		FMassNetFragmentSerializerRegistry::Get().Unregister(FTransformFragment::StaticStruct());
	}
}

static FDelayedAutoRegisterHelper GExampleTransformSerializerReg(
	EDelayedRegisterRunPhase::EndOfEngineInit,
	[]
	{
		bExampleTransformRegistrationRan = true;
		if (GetDefault<UMassIrisRepresentationReplicationSettings>()->bRegisterExampleTransformSerializer)
		{
			FMassNetFragmentSerializerRegistry::Get().Register(
				FTransformFragment::StaticStruct(), &GExampleTransformSerializer);
			GExampleTransformRegisteredByThisModule = &GExampleTransformSerializer;
			UE_LOGF(LogMassIrisReplication, Log,
				"[ExampleXform] Registered example transform serializer (opt-in ON, process-wide).");
		}
	},
	/*bRerunOnLiveCodingReload=*/ true);

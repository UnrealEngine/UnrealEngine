// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharacterTransformNetSerializer.h"

#include "Containers/UnrealString.h"
#include "MassCharacterFragments.h"
#include "MassNetFragmentSerializer.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Misc/DelayedAutoRegister.h"

namespace UE::MassCharacters::Private
{
	// Position: signed centimeters. X/Y use 22 bits, Z uses 20 bits (22+22+20 = 64 in one uint64).
	constexpr int32 PosBiasXY = 1 << 21;         // 2097152
	constexpr int32 PosMaxXY  = (1 << 21) - 1;   // +2097151 cm  (+20.97 km)
	constexpr int32 PosMinXY  = -(1 << 21);      // -2097152 cm  (-20.97 km)
	constexpr int32 PosBiasZ  = 1 << 19;         // 524288
	constexpr int32 PosMaxZ   = (1 << 19) - 1;   // +524287 cm   (+5.24 km)
	constexpr int32 PosMinZ   = -(1 << 19);      // -524288 cm   (-5.24 km)
	constexpr uint64 Mask22   = 0x3FFFFF;
	constexpr uint64 Mask20   = 0xFFFFF;

	// Velocity: int16 per axis, 1 LSB = 0.1 cm/s (1 mm/s). Range +/-3276.7 cm/s (+/-32.77 m/s).
	constexpr double VelScale = 10.0;
	constexpr double VelLimit = 32767.0;

	// Slot byte offsets after the 8-byte packed position block.
	constexpr int32 YawByteOffset = 8;
	constexpr int32 VelocityXByteOffset = 9;
	constexpr int32 VelocityYByteOffset = 11;
	constexpr int32 VelocityZByteOffset = 13;

	// Round to whole cm, saturate to the axis range. Non-finite maps to origin, not a valid-looking extreme.
	int32 QuantizePosAxis(double Cm, int32 MinV, int32 MaxV)
	{
		if (!FMath::IsFinite(Cm))
		{
			return 0;
		}
		return static_cast<int32>(FMath::Clamp(FMath::RoundToDouble(Cm), static_cast<double>(MinV), static_cast<double>(MaxV)));
	}

	int16 QuantizeVelAxis(double CmPerSec)
	{
		if (!FMath::IsFinite(CmPerSec))
		{
			return 0;
		}
		return static_cast<int16>(FMath::Clamp(FMath::RoundToDouble(CmPerSec * VelScale), -VelLimit, VelLimit));
	}

	double DequantizeVelAxis(int16 Quantized)
	{
		return static_cast<double>(Quantized) / VelScale;
	}

	void WriteUInt64LE(uint64 Value, uint8* Out)
	{
		for (int32 Index = 0; Index < 8; ++Index)
		{
			Out[Index] = static_cast<uint8>((Value >> (Index * 8)) & 0xFF);
		}
	}

	uint64 ReadUInt64LE(const uint8* In)
	{
		uint64 Value = 0;
		for (int32 Index = 0; Index < 8; ++Index)
		{
			Value |= static_cast<uint64>(In[Index]) << (Index * 8);
		}
		return Value;
	}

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
}

void FMassCharacterTransformNetSerializer::Pack(const void* Fragment, void* SlotBytes) const
{
	using namespace UE::MassCharacters::Private;

	const FMassCharacterReplicatedTransformFragment* Frag = static_cast<const FMassCharacterReplicatedTransformFragment*>(Fragment);
	uint8* Out = static_cast<uint8*>(SlotBytes);

	// Position: 22/22/20 signed cm biased to unsigned and packed into one uint64.
	// Bias in the signed 64-bit domain before the unsigned cast: the quantized axis can be negative, and
	// widening the operands (not just the result) keeps the add out of 32-bit range.
	const uint64 UX = static_cast<uint64>(static_cast<int64>(QuantizePosAxis(Frag->ReplicatedLocation.X, PosMinXY, PosMaxXY)) + PosBiasXY);
	const uint64 UY = static_cast<uint64>(static_cast<int64>(QuantizePosAxis(Frag->ReplicatedLocation.Y, PosMinXY, PosMaxXY)) + PosBiasXY);
	const uint64 UZ = static_cast<uint64>(static_cast<int64>(QuantizePosAxis(Frag->ReplicatedLocation.Z, PosMinZ, PosMaxZ)) + PosBiasZ);
	WriteUInt64LE(UX | (UY << 22) | (UZ << 44), Out);

	// Non-finite yaw maps to 0, matching the position/velocity quantizers.
	const double SafeYaw = FMath::IsFinite(Frag->ReplicatedYaw) ? Frag->ReplicatedYaw : 0.0;
	Out[YawByteOffset] = FRotator::CompressAxisToByte(SafeYaw);

	// Velocity: int16 per axis at 0.1 cm/s.
	WriteInt16LE(QuantizeVelAxis(Frag->ReplicatedVelocity.X), Out + VelocityXByteOffset);
	WriteInt16LE(QuantizeVelAxis(Frag->ReplicatedVelocity.Y), Out + VelocityYByteOffset);
	WriteInt16LE(QuantizeVelAxis(Frag->ReplicatedVelocity.Z), Out + VelocityZByteOffset);
}

void FMassCharacterTransformNetSerializer::Unpack(const void* SlotBytes, void* Fragment) const
{
	using namespace UE::MassCharacters::Private;

	const uint8* In = static_cast<const uint8*>(SlotBytes);
	FMassCharacterReplicatedTransformFragment* Frag = static_cast<FMassCharacterReplicatedTransformFragment*>(Fragment);

	const uint64 Packed = ReadUInt64LE(In);
	const int32 X = static_cast<int32>(Packed & Mask22) - PosBiasXY;
	const int32 Y = static_cast<int32>((Packed >> 22) & Mask22) - PosBiasXY;
	const int32 Z = static_cast<int32>((Packed >> 44) & Mask20) - PosBiasZ;
	Frag->ReplicatedLocation = FVector(static_cast<double>(X), static_cast<double>(Y), static_cast<double>(Z));

	Frag->ReplicatedYaw = FRotator::DecompressAxisFromByte(In[YawByteOffset]);

	Frag->ReplicatedVelocity = FVector(
		DequantizeVelAxis(ReadInt16LE(In + VelocityXByteOffset)),
		DequantizeVelAxis(ReadInt16LE(In + VelocityYByteOffset)),
		DequantizeVelAxis(ReadInt16LE(In + VelocityZByteOffset)));
}

FName FMassCharacterTransformNetSerializer::GetVersionTag() const
{
	// Folds slot size and layout constants into the SchemaId. Bump "v1" for layout changes the folded
	// numbers miss (bit-split or byte order, yaw or velocity mapping).
	static const FName VersionTag(*FString::Printf(TEXT("MassCharXform.v1.s%u.p22_22_20.vel%d"),
		SlotSize, static_cast<int32>(UE::MassCharacters::Private::VelScale)));
	return VersionTag;
}

static FMassCharacterTransformNetSerializer GMassCharacterTransformNetSerializer;

void FMassCharacterTransformNetSerializer::UnregisterIfActive()
{
	// Registry mutation is game-thread-only, so check-then-act is safe. The guard removes only our own entry.
	FMassNetFragmentSerializerRegistry& Registry = FMassNetFragmentSerializerRegistry::Get();
	if (Registry.Find(FMassCharacterReplicatedTransformFragment::StaticStruct()) == &GMassCharacterTransformNetSerializer)
	{
		Registry.Unregister(FMassCharacterReplicatedTransformFragment::StaticStruct());
	}
}

void FMassCharacterTransformNetSerializer::QueueDeferredRegistration()
{
	// EndOfEngineInit runs once reflection and the registry exist, well before the first replicated entity
	// needs a profile. A module loading after that point registers straight away.
	// No live-coding rerun: nothing ever clears that binding, so one would pile up per module startup.
	FDelayedAutoRegisterHelper(
		EDelayedRegisterRunPhase::EndOfEngineInit,
		[]
		{
			FMassNetFragmentSerializerRegistry::Get().Register(
				FMassCharacterReplicatedTransformFragment::StaticStruct(),
				&GMassCharacterTransformNetSerializer);
		},
		/*bRerunOnLiveCodingReload=*/ false);
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "SpatialMath/Rotation.h"

#include "Math/PreciseFP.h"
#include "Math/Quat.h"
#include "Serialization/ArchiveSerializedPropertyChain.h"
#include "SpatialMath/Vector3.h"
#include "UObject/OverriddenPropertySet.h"
#include "VerseVM/VVMNames.h"
#include "VerseTuple.h"

#include "VerseSpatialMath.SpatialMath.gen.h"
#include UE_INLINE_GENERATED_CPP_BY_NAME(Rotation)

namespace verse 
{

namespace SpatialMath
{

void MakeShortestRotationBetween(FVRotation const& InitialRotation, FVRotation const& FinalRotation, FVRotation& Output);

void MakeRotationRadians(FVVector3 const& Axis, double Angle, FVRotation& Output)
{
	FVector3d UnNormalizedAxis = VerseSpatialMath::ToDVector(Axis);

	// No check if the SquareSum is near zero, this should just be math
	const double SquareSum = UnNormalizedAxis.SquaredLength();
	const double Scale = FMath::InvSqrt(SquareSum);
	FVector3d NormalizedAxis(UnNormalizedAxis.X * Scale, UnNormalizedAxis.Y * Scale,  UnNormalizedAxis.Z * Scale);

	// FQuat is left handed, so flip the sign here to go from right handed to left handed
	Output.Quaternion = FQuat4d(NormalizedAxis, -Angle);
}

void MakeRotationFromYawPitchRollDegrees(double YawAngle, double PitchAngle, double RollAngle, FVRotation& Output)
{
	FRotator Rotator(PitchAngle, YawAngle, RollAngle);
	FQuat4d Quaternion(Rotator);
	Output.Quaternion = Quaternion;
}

void MakeRotationFromEulerRadians(double LeftAxisAngle, double UpAxisAngle, double ForwardAxisAngle, FVRotation& Output)
{
	Output.Quaternion = FQuat4d::MakeFromLUFEuler( {LeftAxisAngle, UpAxisAngle, ForwardAxisAngle} );
}

void IdentityRotation(FVRotation& Output)
{
	Output.Quaternion = FQuat4d::Identity;
}

double Distance(FVRotation const& Rotation1, FVRotation const& Rotation2)
{
	return 1 - FMath::Abs(Rotation1.Quaternion | Rotation2.Quaternion);
}

double AngularDistanceRadians(FVRotation const& Rotation1, FVRotation const& Rotation2)
{
	FVRotation Shortest;
	MakeShortestRotationBetween(Rotation1, Rotation2, Shortest);
	return Shortest.Quaternion.GetAngle();
}

void operator_U_2a_U(FVRotation const& InitialRotation, FVRotation const& AdditionalRotation, FVRotation& Output)
{
	/* FQuats are C = A * B which yield a quaternion C that logically first applies B then A to any subsequent transformation (right first, then left)
	 * But in verse it is the opposite, we are doing row vector math so the vector left first, then right and so on
	 * So we need to reverse the multiplication order here */
	Output.Quaternion = AdditionalRotation.Quaternion * InitialRotation.Quaternion;
	Output.Quaternion.Normalize();
}

tuple<double, double, double> operator_U_2eGetYawPitchRollDegrees_U(FVRotation const& Rotation)
{
	FRotator rotator(Rotation.Quaternion);
	return { rotator.Yaw, rotator.Pitch, rotator.Roll };
}

tuple<double, double, double> operator_U_2eGetEulerRadians_U(FVRotation const& Rotation)
{
	TTuple<double, double, double> Eulers = Rotation.Quaternion.ToLUFEuler();
	return {Eulers.Get<0>(), Eulers.Get<1>(), Eulers.Get<2>()};
}

void operator_U_2eGetAxis_U(FVRotation const& Rotation, FVVector3& Output)
{
	// Flip the Axis to make it go from LH to RH or to make the angle positive
	Output = VerseSpatialMath::FromDVector(Rotation.Quaternion.GetRotationAxis() * (Rotation.Quaternion.GetAngle() >= 0.0 ? -1.0 : 1.0) );
}

double operator_U_2eGetAngleRadians_U(FVRotation const& Rotation)
{
	return FMath::Abs(Rotation.Quaternion.GetAngle());
}

void MakeShortestRotationBetween(FVRotation const& InitialRotation, FVRotation const& FinalRotation, FVRotation& Output)
{
	FQuat4d ModifiedFinalRotation = FinalRotation.Quaternion;
	ModifiedFinalRotation.EnforceShortestArcWith(InitialRotation.Quaternion);
			
	FVRotation Result;
	Result.Quaternion = InitialRotation.Quaternion.Inverse() * ModifiedFinalRotation;
	Result.Quaternion.Normalize();
	Output = Result;
}

void MakeShortestRotationBetween(FVVector3 const& InitialVector, FVVector3 const& FinalVector, FVRotation& Output)
{
	FVRotation Result;
	Result.Quaternion = FQuat4d::FindBetween(VerseSpatialMath::ToDVector(InitialVector), VerseSpatialMath::ToDVector(FinalVector));
	Result.Quaternion.Normalize();
	Output = Result;
}

void MakeComponentWiseDeltaRotation(FVRotation const& RotationA, FVRotation const& RotationB, FVRotation& Output)
{
	FRotator Delta = FRotator(RotationA.Quaternion) - FRotator(RotationB.Quaternion);
	Delta.Normalize();
	Output.Quaternion = FQuat4d(Delta);
}

void Slerp(FVRotation const& InitialRotation, FVRotation const& FinalRotation, double Ratio, FVRotation& Output)
{
	Output.Quaternion = FQuat4d::Slerp(InitialRotation.Quaternion, FinalRotation.Quaternion, Ratio);
}

void operator_U_2a_U(FVVector3 const& Vector, FVRotation const& Rotation, FVVector3& Output)
{
	Output = VerseSpatialMath::FromDVector(Rotation.Quaternion.RotateVector(VerseSpatialMath::ToDVector(Vector)));
}

void operator_U_2eInvert_U(FVRotation const& Rotation, FVRotation& Output)
{
	Output.Quaternion = Rotation.Quaternion.Inverse();
}

void operator_U_2eIsFinite_U(FVRotation const& Rotation, TOptional<FVRotation>& Output)
{
	if (FMath::IsFinite(Rotation.Quaternion.X) && FMath::IsFinite(Rotation.Quaternion.Y) && FMath::IsFinite(Rotation.Quaternion.Z) && FMath::IsFinite(Rotation.Quaternion.W))
	{
		Output = Rotation;
	}
}

} // namespace SpatialMath

} // namespace verse

bool FVRotation::operator==(const FVRotation& Other) const
{
	return UE::PreciseFPEqual(Quaternion.X, Other.Quaternion.X)
		&& UE::PreciseFPEqual(Quaternion.Y, Other.Quaternion.Y)
		&& UE::PreciseFPEqual(Quaternion.Z, Other.Quaternion.Z)
		&& UE::PreciseFPEqual(Quaternion.W, Other.Quaternion.W);
}

uint32 GetTypeHash(const FVRotation& R)
{
	uint32 Hash = UE::PreciseFPHash(R.Quaternion.X);
	Hash = HashCombine(Hash, UE::PreciseFPHash(R.Quaternion.Y));
	Hash = HashCombine(Hash, UE::PreciseFPHash(R.Quaternion.Z));
	Hash = HashCombine(Hash, UE::PreciseFPHash(R.Quaternion.W));
	return Hash;
}

bool FVRotation::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	// Note that this name, "VerseRotation_Deprecated", matches the actual old type in the serialized data but we use 
	// the type VerseRotation_Deprecated_Copy so we don't have to include the actual VerseRotation_Deprecated in this plugin.
	static const FName NAME_DeprecatedVerseRotation = "VerseRotation_Deprecated";
	
	if (Tag.GetType().IsStruct(NAME_DeprecatedVerseRotation))
	{
		FArchive& UnderlyingArchive = Slot.GetUnderlyingArchive();
		FProperty* Property = Tag.GetProperty();

		auto SerializeDeprecatedVector = [this, Property, Slot, &UnderlyingArchive]()
		{
			FSerializedPropertyScope SerializedProperty(UnderlyingArchive, Property);
			FVerseRotation_Deprecated_Copy DeprecatedRotation;
			::StaticStruct<FVerseRotation_Deprecated_Copy>()->SerializeItem(Slot, &DeprecatedRotation, nullptr);
			this->Quaternion = DeprecatedRotation.Quaternion;
		};

		if (FOverriddenPropertySet* ToOverriddenProperties = FOverridableSerializationLogic::GetOverriddenPropertiesSlow())
		{
			FOverriddenPropertySet FromOverriddenProperties(ToOverriddenProperties->GetOwner());

			FEnableOverridableSerializationScope ScopedOverrides(true, &FromOverriddenProperties);
			SerializeDeprecatedVector();
			
			const FArchiveSerializedPropertyChain* CurrentPropertyChain = UnderlyingArchive.GetSerializedPropertyChain();

			EOverriddenPropertyOperation Operation = FromOverriddenProperties.GetOverriddenPropertyOperation(CurrentPropertyChain, Property);
			if (Operation == EOverriddenPropertyOperation::Modified)
			{
				FArchiveSerializedPropertyChain NewPropertyChain(CurrentPropertyChain ? *CurrentPropertyChain : FArchiveSerializedPropertyChain());
				NewPropertyChain.PushProperty(Property, Property->IsEditorOnlyProperty());

				// Quaternion
				FProperty* DeprecatedRotationProperty = ::StaticStruct<FVerseRotation_Deprecated_Copy>()->FindPropertyByName(TEXT("Quaternion"));
				checkf(DeprecatedRotationProperty, TEXT("Expecting to have a Quaternion property"));

				FName UEVerseRotationName = ::Verse::Names::VersePropToUEFName(TEXT("Quaternion"));
				FProperty* NewRotationProperty = ::StaticStruct<FVRotation>()->FindPropertyByName(UEVerseRotationName);
				checkf(NewRotationProperty, TEXT("Expecting to have a Quaternion property"));

				if (FromOverriddenProperties.GetOverriddenPropertyOperation(&NewPropertyChain, DeprecatedRotationProperty) == EOverriddenPropertyOperation::Replace)
				{
					ToOverriddenProperties->ConditionallyRestoreOverriddenPropertyOperation(EOverriddenPropertyOperation::Replace, &NewPropertyChain, NewRotationProperty);
				}
			}
		}
		else
		{
			SerializeDeprecatedVector();
		}

		return true;
	}

	return false;
}

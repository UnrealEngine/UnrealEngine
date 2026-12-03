// Copyright Epic Games, Inc. All Rights Reserved.

#include "SpatialMath/Rotation.h"

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Math/PreciseFP.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Quat.h"
#include "Serialization/ArchiveSerializedPropertyChain.h"
#include "SpatialMath/RotationInternal.h"
#include "SpatialMath/Vector3.h"
#include "UObject/Class.h"
#include "UObject/OverriddenPropertySet.h"
#include "VerseVM/VVMNames.h"
#include "VerseTuple.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Rotation)

namespace verse 
{

namespace SpatialMath
{

void MakeShortestRotationBetween(FVRotation const& InitialRotation, FVRotation const& FinalRotation, FVRotation& Output);

VERSESPATIALMATH_API void MakeRotationRadians(FVVector3 const& Axis, double Angle, FVRotation& Output)
{
	FVector3d UnNormalizedAxis = VerseSpatialMath::ToDVector(Axis);

	// No check if the SquareSum is near zero, this should just be math
	const double SquareSum = UnNormalizedAxis.SquaredLength();
	const double Scale = FMath::InvSqrt(SquareSum);
	FVector3d NormalizedAxis(UnNormalizedAxis.X * Scale, UnNormalizedAxis.Y * Scale,  UnNormalizedAxis.Z * Scale);

	// FQuat is left handed, so flip the sign here to go from right handed to left handed
	Output.Quaternion = FQuat4d(NormalizedAxis, -Angle);
}

VERSESPATIALMATH_API void MakeRotationFromYawPitchRollDegrees(double YawAngle, double PitchAngle, double RollAngle, FVRotation& Output)
{
	FRotator Rotator(PitchAngle, YawAngle, RollAngle);
	FQuat4d Quaternion(Rotator);
	Output.Quaternion = Quaternion;
}

VERSESPATIALMATH_API void MakeRotationFromEulerRadians(double LeftAxisAngle, double UpAxisAngle, double ForwardAxisAngle, FVRotation& Output)
{
	Output.Quaternion = FQuat4d::MakeFromLUFEuler( {LeftAxisAngle, UpAxisAngle, ForwardAxisAngle} );
}

VERSESPATIALMATH_API void IdentityRotation(FVRotation& Output)
{
	Output.Quaternion = FQuat4d::Identity;
}

VERSESPATIALMATH_API double Distance(FVRotation const& Rotation1, FVRotation const& Rotation2)
{
	return 1 - FMath::Abs(Rotation1.Quaternion | Rotation2.Quaternion);
}

VERSESPATIALMATH_API double AngularDistanceRadians(FVRotation const& Rotation1, FVRotation const& Rotation2)
{
	FVRotation Shortest;
	MakeShortestRotationBetween(Rotation1, Rotation2, Shortest);
	return Shortest.Quaternion.GetAngle();
}

VERSESPATIALMATH_API void operator_U_2a_U(FVRotation const& InitialRotation, FVRotation const& AdditionalRotation, FVRotation& Output)
{
	/* FQuats are C = A * B which yield a quaternion C that logically first applies B then A to any subsequent transformation (right first, then left)
	 * But in verse it is the opposite, we are doing row vector math so the vector left first, then right and so on
	 * So we need to reverse the multiplication order here */
	Output.Quaternion = AdditionalRotation.Quaternion * InitialRotation.Quaternion;
	Output.Quaternion.Normalize();
}

VERSESPATIALMATH_API tuple<double, double, double> operator_U_2eGetYawPitchRollDegrees_U(FVRotation const& Rotation)
{
	FRotator rotator(Rotation.Quaternion);
	return { rotator.Yaw, rotator.Pitch, rotator.Roll };
}

VERSESPATIALMATH_API tuple<double, double, double> operator_U_2eGetEulerRadians_U(FVRotation const& Rotation)
{
	TTuple<double, double, double> Eulers = Rotation.Quaternion.ToLUFEuler();
	return {Eulers.Get<0>(), Eulers.Get<1>(), Eulers.Get<2>()};
}

VERSESPATIALMATH_API void operator_U_2eGetAxis_U(FVRotation const& Rotation, FVVector3& Output)
{
	// Flip the Axis to make it go from LH to RH or to make the angle positive
	Output = VerseSpatialMath::FromDVector(Rotation.Quaternion.GetRotationAxis() * (Rotation.Quaternion.GetAngle() >= 0.0 ? -1.0 : 1.0) );
}

VERSESPATIALMATH_API double operator_U_2eGetAngleRadians_U(FVRotation const& Rotation)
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

VERSESPATIALMATH_API void MakeShortestRotationBetween(FVVector3 const& InitialVector, FVVector3 const& FinalVector, FVRotation& Output)
{
	FVRotation Result;
	Result.Quaternion = FQuat4d::FindBetween(VerseSpatialMath::ToDVector(InitialVector), VerseSpatialMath::ToDVector(FinalVector));
	Result.Quaternion.Normalize();
	Output = Result;
}

VERSESPATIALMATH_API void Slerp(FVRotation const& InitialRotation, FVRotation const& FinalRotation, double Ratio, FVRotation& Output)
{
	Output.Quaternion = FQuat4d::Slerp(InitialRotation.Quaternion, FinalRotation.Quaternion, Ratio);
}

VERSESPATIALMATH_API void operator_U_2a_U(FVVector3 const& Vector, FVRotation const& Rotation, FVVector3& Output)
{
	Output = VerseSpatialMath::FromDVector(Rotation.Quaternion.RotateVector(VerseSpatialMath::ToDVector(Vector)));
}

VERSESPATIALMATH_API void operator_U_2eInvert_U(FVRotation const& Rotation, FVRotation& Output)
{
	Output.Quaternion = Rotation.Quaternion.Inverse();
}

VERSESPATIALMATH_API void operator_U_2eIsFinite_U(FVRotation const& Rotation, TOptional<FVRotation>& Output)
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

#if WITH_EDITORONLY_DATA
namespace
{
	// Text export prints doubles with "%f" (6 decimals), so each imported quaternion component is off by up to 5e-7, and up to ~1.5e-6 once normalized.
	// A rotation of 0.001 degrees or more moves the largest component by at least ~4.4e-6, so it still counts as an edit.
	constexpr double TextImportMatchTolerance = 2e-6;
}

bool FVRotation::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	// bAllowNativeOverride = false runs the default property import without recursing into this function
	const TCHAR* End = StaticStruct()->ImportText(Buffer, this, Parent, PortFlags, ErrorText, FString(TEXT("FVRotation")), false);
	if (!End)
	{
		return false;
	}

	Buffer = End;
	if (!AuthoredEulerDegrees.IsSet())
	{
		return true;
	}

	const FVVector3& Euler = *AuthoredEulerDegrees;
	// GetNormalized turns a non-finite or degenerate quaternion into identity, which would report a false match
	const bool bInputsUsable = FMath::IsFinite(Euler.Left) && FMath::IsFinite(Euler.Up) && FMath::IsFinite(Euler.Forward)
		&& !Quaternion.ContainsNaN() && Quaternion.SizeSquared() >= UE_SMALL_NUMBER;
	const FQuat FromEuler = bInputsUsable ? VerseSpatialMath::MakeQuatFromLUFEulerDegrees(Euler) : FQuat::Identity;
	if (bInputsUsable && VerseSpatialMath::IsSameRotation(FromEuler, Quaternion.GetNormalized(), TextImportMatchTolerance))
	{
		// Rebuilding from the Euler restores the digits text export rounded off. A setter may have stored the opposite sign,
		// and equality and hashing compare components, so keep the imported sign.
		Quaternion = (FromEuler | Quaternion) < 0.0 ? -FromEuler : FromEuler;
	}
	else
	{
		AuthoredEulerDegrees.Reset();
	}
	return true;
}
#endif // WITH_EDITORONLY_DATA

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

namespace VerseSpatialMath
{
namespace RotationEulerPrivate
{
	// sin(Up) beyond this counts as gimbal lock. The Left/Forward inputs are then ~1e-6 against ~1e-16 noise.
	constexpr double GimbalSinThreshold = 1.0 - 1e-12;
	constexpr double MatchTolerance = 1e-9;

	double ClosestWinding(double Degrees, double ReferenceDegrees)
	{
		const double Difference = Degrees - ReferenceDegrees;
		if (!FMath::IsFinite(Difference))
		{
			return Degrees;
		}
		// FMath::UnwindDegrees steps by 360, which never finishes for huge differences
		double Wrapped = FMath::Fmod(Difference, 360.0);
		if (Wrapped > 180.0)
		{
			Wrapped -= 360.0;
		}
		else if (Wrapped < -180.0)
		{
			Wrapped += 360.0;
		}
		return ReferenceDegrees + Wrapped;
	}

	FVVector3 AlignWindings(const FVVector3& EulerDegrees, const FVVector3& ReferenceDegrees)
	{
		return MakeLUFEulerDegrees(
			ClosestWinding(EulerDegrees.Left, ReferenceDegrees.Left),
			ClosestWinding(EulerDegrees.Up, ReferenceDegrees.Up),
			ClosestWinding(EulerDegrees.Forward, ReferenceDegrees.Forward));
	}

	double DistanceSquared(const FVVector3& A, const FVVector3& B)
	{
		return FMath::Square(A.Left - B.Left) + FMath::Square(A.Up - B.Up) + FMath::Square(A.Forward - B.Forward);
	}

	// The 180 degree flip leaves float residue (e.g. -3e-14) around zero that the display shows as -0.0
	FVVector3 SnapNearZeroToPositiveZero(const FVVector3& EulerDegrees)
	{
		auto Snap = [](double Degrees)
		{
			return FMath::Abs(Degrees) < 1e-9 ? 0.0 : Degrees;
		};
		return MakeLUFEulerDegrees(Snap(EulerDegrees.Left), Snap(EulerDegrees.Up), Snap(EulerDegrees.Forward));
	}
}

FVVector3 MakeLUFEulerDegrees(double Left, double Up, double Forward)
{
	FVVector3 Result;
	Result.Left = Left;
	Result.Up = Up;
	Result.Forward = Forward;
	return Result;
}

FQuat MakeQuatFromLUFEulerDegrees(const FVVector3& EulerDegrees)
{
	return FQuat::MakeFromLUFEuler({
		FMath::DegreesToRadians(EulerDegrees.Left),
		FMath::DegreesToRadians(EulerDegrees.Up),
		FMath::DegreesToRadians(EulerDegrees.Forward) }).GetNormalized();
}

FVVector3 ToStableLUFEulerDegrees(const FQuat& Quat)
{
	using namespace RotationEulerPrivate;

	const FQuat Normalized = Quat.GetNormalized();
	// Same expression FQuat::ToLUFEuler feeds to Asin
	const double SinUp = -2.0 * (Normalized.X * Normalized.Y - Normalized.W * Normalized.Z);
	if (FMath::Abs(SinUp) <= GimbalSinThreshold)
	{
		const TTuple<double, double, double> Radians = Normalized.ToLUFEuler();
		return MakeLUFEulerDegrees(
			FMath::RadiansToDegrees(Radians.Get<0>()),
			FMath::RadiansToDegrees(Radians.Get<1>()),
			FMath::RadiansToDegrees(Radians.Get<2>()));
	}

	// ToLUFEuler negates the Asin result to go from left to right handed
	const double UpDegrees = -FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(SinUp, -1.0, 1.0)));
	const FQuat LeftOnly = MakeQuatFromLUFEulerDegrees(MakeLUFEulerDegrees(0.0, UpDegrees, 0.0)).Inverse() * Normalized;
	// MakeFromLUFEuler rotates by minus Left about LeftVector
	const double AlongLeft = FVector::DotProduct(FVector(LeftOnly.X, LeftOnly.Y, LeftOnly.Z), FVector::LeftVector);
	const double LeftDegrees = FMath::UnwindDegrees(-FMath::RadiansToDegrees(2.0 * FMath::Atan2(AlongLeft, LeftOnly.W)));
	return MakeLUFEulerDegrees(LeftDegrees, UpDegrees, 0.0);
}

FVVector3 ToPreferredLUFEulerDegrees(const FQuat& Quat)
{
	using namespace RotationEulerPrivate;

	const FVVector3 Stable = ToStableLUFEulerDegrees(Quat);
	const FVVector3 Twin = SnapNearZeroToPositiveZero(MakeLUFEulerDegrees(
		FMath::UnwindDegrees(Stable.Left + 180.0),
		FMath::UnwindDegrees(180.0 - Stable.Up),
		FMath::UnwindDegrees(Stable.Forward + 180.0)));
	auto SumOfLeftAndForward = [](const FVVector3& EulerDegrees)
	{
		return FMath::Abs(EulerDegrees.Left) + FMath::Abs(EulerDegrees.Forward);
	};
	return SumOfLeftAndForward(Twin) < SumOfLeftAndForward(Stable) ? Twin : Stable;
}

FVVector3 FindClosestEquivalentLUFEulerDegrees(const FQuat& Quat, const FVVector3& ReferenceDegrees)
{
	using namespace RotationEulerPrivate;

	const FVVector3 Base = ToStableLUFEulerDegrees(Quat);

	TArray<FVVector3, TInlineAllocator<4>> Candidates;
	auto AddIfMatching = [&Candidates, &Quat, &ReferenceDegrees](const FVVector3& EulerDegrees)
	{
		const FVVector3 Aligned = AlignWindings(EulerDegrees, ReferenceDegrees);
		if (DoesLUFEulerMatchQuat(Aligned, Quat))
		{
			Candidates.Add(Aligned);
		}
	};
	AddIfMatching(Base);
	AddIfMatching(MakeLUFEulerDegrees(Base.Left + 180.0, 180.0 - Base.Up, Base.Forward + 180.0));
	if (Base.Forward == 0.0)
	{
		// At gimbal only Left + Forward or Left - Forward is fixed. Hold the reference's Forward rather than splitting the change, so a typed Forward never drifts.
		for (const double Sign : { -1.0, 1.0 })
		{
			AddIfMatching(MakeLUFEulerDegrees(Base.Left + Sign * ReferenceDegrees.Forward, Base.Up, ReferenceDegrees.Forward));
		}
	}

	if (Candidates.IsEmpty())
	{
		return SnapNearZeroToPositiveZero(Base);
	}
	const FVVector3* Best = &Candidates[0];
	for (const FVVector3& Candidate : Candidates)
	{
		if (DistanceSquared(Candidate, ReferenceDegrees) < DistanceSquared(*Best, ReferenceDegrees))
		{
			Best = &Candidate;
		}
	}
	return SnapNearZeroToPositiveZero(*Best);
}

bool IsSameRotation(const FQuat& A, const FQuat& B, double Tolerance)
{
	return A.Equals(B, Tolerance) || A.Equals(-B, Tolerance);
}

bool DoesLUFEulerMatchQuat(const FVVector3& EulerDegrees, const FQuat& Quat)
{
	// GetNormalized turns a non-finite or degenerate quaternion into identity, which would report a false match
	if (!FMath::IsFinite(EulerDegrees.Left)
		|| !FMath::IsFinite(EulerDegrees.Up)
		|| !FMath::IsFinite(EulerDegrees.Forward)
		|| Quat.ContainsNaN()
		|| Quat.SizeSquared() < UE_SMALL_NUMBER)
	{
		return false;
	}
	const FQuat FromEuler = MakeQuatFromLUFEulerDegrees(EulerDegrees);
	const FQuat Normalized = Quat.GetNormalized();
	return IsSameRotation(FromEuler, Normalized, RotationEulerPrivate::MatchTolerance);
}

#if WITH_EDITORONLY_DATA
bool HasValidAuthoredEuler(const FVRotation& Rotation)
{
	return Rotation.AuthoredEulerDegrees.IsSet() && DoesLUFEulerMatchQuat(*Rotation.AuthoredEulerDegrees, Rotation.Quaternion);
}

void ClearAuthoredEulerIfStale(FVRotation& Rotation)
{
	if (!HasValidAuthoredEuler(Rotation))
	{
		Rotation.AuthoredEulerDegrees.Reset();
	}
}

FVVector3 GetDisplayEulerDegrees(const FVRotation& Rotation)
{
	return HasValidAuthoredEuler(Rotation) ? *Rotation.AuthoredEulerDegrees : ToPreferredLUFEulerDegrees(Rotation.Quaternion);
}

void SetAuthoredEuler(FVRotation& Rotation, const FVVector3& EulerDegrees)
{
	Rotation.AuthoredEulerDegrees = EulerDegrees;
	Rotation.Quaternion = MakeQuatFromLUFEulerDegrees(EulerDegrees);
}

void SetAuthoredEulerClosestTo(FVRotation& Rotation, const FVVector3& ReferenceDegrees)
{
	Rotation.AuthoredEulerDegrees = FindClosestEquivalentLUFEulerDegrees(Rotation.Quaternion, ReferenceDegrees);
	ClearAuthoredEulerIfStale(Rotation);
}
#endif // WITH_EDITORONLY_DATA
}

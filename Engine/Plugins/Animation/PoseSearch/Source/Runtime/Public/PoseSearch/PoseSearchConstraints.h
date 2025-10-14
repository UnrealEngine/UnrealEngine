// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PoseSearch/PoseSearchRole.h"

#define UE_API POSESEARCH_API

class UAnimNotifyState_PoseSearchConstraint;
class UMultiAnimAsset;

namespace UE::PoseSearch
{
struct FSearchResult;
struct FInteractionSearchContext;

// Experimental, this feature might be removed without warning, not for production use
struct FConstraint
{
	FConstraint() = default;
	FConstraint(const FConstraint& Other) = default;
	FConstraint(FConstraint&& Other) = default;
	FConstraint& operator=(const FConstraint& Other) = default;
	FConstraint& operator=(FConstraint&& Other) = default;

	FConstraint(const UAnimNotifyState_PoseSearchConstraint* ConstraintNotifyState);
	bool operator==(const FConstraint& Other) const;
	const FTransform* GetSocketTransform(FRole Role, FName SocketName) const;

	FName FromSocketName;
	FName FromSocketRole;
	FName ToSocketName;
	FName ToSocketRole;

	// who should translate to reach full alignment? FromBone or ToBone? If TranslationWeight is 0 FromBone will move 100% and ToBone 0%, if TranslationWeight is 1 FromBone will move 0% and ToBone 100%,
	float TranslationWeight = 0.f;
	
	// who should rotate to reach full alignment? FromBone or ToBone? If RotationWeight is 0 FromBone will move 100% and ToBone 0%, if RotationWeight is 1 FromBone will move 0% and ToBone 100%,
	float RotationWeight = 0.f;

	// ramp up time used to calculate the desired reach for this constraint 
	// (it doesn't start at the beginning of this notify state, BUT when this notify state is first seen, since MM can jump into a random frame of the animation containing the notify state)
	float RampUpTime = 0.2f;

	// cool down time used to calculate the desired reach for this constraint
	// (it doesn't start at the end of this notify state, BUT when this notify state gets out of scope
	// (ultimately getting out of scope when reaching the notify state end time minus CoolDownTime, since MM can jump into a random frame of the animation containing the notify state)
	float CoolDownTime = 0.2f;

	FTransform FromSocketTransform;
	FTransform ToSocketTransform;

	float DesiredReach = 0.f;
};

// Experimental, this feature might be removed without warning, not for production use
struct FConstraints
{
	// @todo: mitigate / budget allocations properly
	enum { NumPreallocatedContraints = 4 };

	void ProcessAll(float DeltaTime, const FSearchResult& SearchResult, const FInteractionSearchContext& SearchContext, const FConstraints* SearchContextPreviousConstraints);
	UE_API void ProcessAll(const UMultiAnimAsset* MultiAnimAsset, float DeltaTime, float AssetTime, bool bIsMirrored, const FVector& BlendParameters,
		const TConstArrayView<TObjectPtr<const UObject>> AnimContexts, const TConstArrayView<FRole> Roles, TConstArrayView<FConstraint> PreviousConstraints = TConstArrayView<FConstraint>());
	bool GetConstraint(FRole Role, FName SocketName, float& OutDesiredReach, FTransform& OutTransform) const;

	const TConstArrayView<FConstraint> GetAll() const { return Constraints; }

private:
	int32 Num() const;
	const FConstraint* Find(const FConstraint& Constraint) const;
	FConstraint* Find(const FConstraint& Constraint);

	typedef TArray<FConstraint, TInlineAllocator<NumPreallocatedContraints>> TConstraints;
	TConstraints Constraints;
};

} // namespace UE::PoseSearch

#undef UE_API

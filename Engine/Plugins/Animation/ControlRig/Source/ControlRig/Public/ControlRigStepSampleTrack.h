// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"
#include "Math/UnrealMath.h"
#include "Math/UnrealMathUtility.h"

class CONTROLRIG_API FStepSampleTrackBase : public TSharedFromThis<FStepSampleTrackBase>
{
public:
	
	enum EMode : uint8
	{
		Invalid,
		Singleton,
		Sampled,
		Complete
	};
	
	FStepSampleTrackBase();
	FStepSampleTrackBase(int32 InTrackIndex);
	virtual ~FStepSampleTrackBase() {}

	bool IsValid() const { return Mode != Invalid; }
	int32 GetTrackIndex() const { return TrackIndex; }
	EMode GetMode() const { return Mode; }
	int32 Num() const;
	int32 NumSamples() const;
	bool GetSampleIndexAt(int32 InIndex, int32& InOutSampleIndex) const;

	virtual void Reserve(int32 InCount)
	{
		Indices.Reserve(InCount);
	}

	virtual void Reset();

	virtual void Shrink()
	{
		Indices.Shrink();
	}

	virtual void Empty()
	{
		Indices.Empty();
	}

	virtual void Serialize(FArchive& InArchive);

protected:

	void AddIndex(bool bOnlyIncreaseUpperBound);

	int32 TrackIndex;
	EMode Mode;
	TArray<int32> Indices;
	int32 ValuesUpperBound;
};

template<typename T>
class FStepSampleTrack : public FStepSampleTrackBase
{
public:

	FStepSampleTrack()
	{
	}
	
	FStepSampleTrack(int32 InTrackIndex)
	: FStepSampleTrackBase(InTrackIndex)
	{
	}

	virtual ~FStepSampleTrack() override {}

	const T& GetValueAt(int32 InIndex, int32& InOutSampleIndex) const
	{
		verify(GetSampleIndexAt(InIndex, InOutSampleIndex));
		return GetValueForSample(InOutSampleIndex);
	}

	const T& GetValueForSample(int32 InSampleIndex) const
	{
		return Values[InSampleIndex];
	}

	void AddSample(const T& InSample, float InTolerance = KINDA_SMALL_NUMBER)
	{
		if(Values.IsEmpty())
		{
			AddIndex(false);
			Values.Add(InSample);
		}
		else if(Equals(Values.Last(), InSample, InTolerance))
		{
			AddIndex(true);
		}
		else
		{
			AddIndex(false);
			Values.Add(InSample);
		}
	}

	static bool Equals(const T& InA, const T& InB, float InTolerance)
	{
		return InA == InB;
	}

	virtual void Reset() override
	{
		FStepSampleTrackBase::Reset();
		Values.Reset();
	}

	virtual void Reserve(int32 InCount) override
	{
		FStepSampleTrackBase::Reserve(InCount);
		Values.Reserve(InCount);
	}

	virtual void Shrink() override
	{
		FStepSampleTrackBase::Shrink();
		Values.Shrink();
	}

	virtual void Empty() override
	{
		FStepSampleTrackBase::Empty();
		Values.Empty();
	}

	virtual void Serialize(FArchive& InArchive) override
	{
		FStepSampleTrackBase::Serialize(InArchive);
		InArchive << Values;
	}

protected:

	TArray<T> Values;
};

template<>
inline bool FStepSampleTrack<float>::Equals(const float& InA, const float& InB, float InTolerance)
{
	return FMath::IsNearlyEqual(InA, InB, InTolerance);
}

template<>
inline bool FStepSampleTrack<double>::Equals(const double& InA, const double& InB, float InTolerance)
{
	return FMath::IsNearlyEqual<double>(InA, InB, InTolerance);
}
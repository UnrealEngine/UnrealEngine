// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigStepSampleTrack.h"

FStepSampleTrackBase::FStepSampleTrackBase()
: TrackIndex(INDEX_NONE)
, Mode(Invalid)
, ValuesUpperBound(0)
{
}

FStepSampleTrackBase::FStepSampleTrackBase(int32 InTrackIndex)
: TrackIndex(InTrackIndex)
, Mode(Invalid)
, ValuesUpperBound(0)
{
}

int32 FStepSampleTrackBase::Num() const
{
	return ValuesUpperBound;
}

int32 FStepSampleTrackBase::NumSamples() const
{
	switch(Mode)
	{
		case Singleton:
		{
			return 1;
		}
		case Sampled:
		{
			return Indices.Num();
		}
		case Complete:
		{
			return Num();
		}
		case Invalid:
		default:
		{
			break;
		}
	}
	return 0;
}

bool FStepSampleTrackBase::GetSampleIndexAt(int32 InIndex, int32& InOutSampleIndex) const
{
	switch(Mode)
	{
		case Singleton:
		{
			InOutSampleIndex = 0;
			return true;
		}
		case Sampled:
		{
			if(Indices.IsEmpty())
			{
				break;
			}
			if(!Indices.IsValidIndex(InOutSampleIndex))
			{
				InOutSampleIndex = 0;
			}
			while(Indices.IsValidIndex(InOutSampleIndex - 1) && Indices[InOutSampleIndex] > InIndex)
			{
				InOutSampleIndex--;
			}
			while(Indices.IsValidIndex(InOutSampleIndex + 1) && Indices[InOutSampleIndex + 1] <= InIndex)
			{
				InOutSampleIndex++;
			}
			return true;
		}
		case Complete:
		{
			InOutSampleIndex = InIndex;
			return true;
		}
		case Invalid:
		default:
		{
			break;
		}
	}
	return false;
}

void FStepSampleTrackBase::Reset()
{
	TrackIndex = INDEX_NONE;
	Mode = Invalid;
	Indices.Reset();
	ValuesUpperBound = 0;
}

void FStepSampleTrackBase::Serialize(FArchive& InArchive)
{
	if(InArchive.IsLoading())
	{
		Reset();
	}
		
	InArchive << TrackIndex;
	InArchive << (uint8&)Mode;
	InArchive << ValuesUpperBound;

	switch(Mode)
	{
		// only sampled tracks require the indices array
		case Sampled:
		{
			InArchive << Indices;
		}
		default:
		{
			break;
		}
	}

	if(InArchive.IsLoading())
	{
		Shrink();
	}
}

void FStepSampleTrackBase::AddIndex(bool bOnlyIncreaseUpperBound)
{
	if(!bOnlyIncreaseUpperBound)
	{
		Indices.Add(ValuesUpperBound);
	}
	ValuesUpperBound++;

	switch(Mode)
	{
		case Singleton:
		case Sampled:
		case Complete:
		{
			if(Indices.Num() == ValuesUpperBound)
			{
				Mode = Complete;
			}
			else
			{
				if(Indices.Num() == 1)
				{
					Mode = Singleton;
				}
				else
				{
					Mode = Sampled;
				}
			}
			break;
		}
		case Invalid:
		default:
		{
			Mode = Singleton;
			break;
		}
	}
}
